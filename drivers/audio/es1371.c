/*
Copyright (c) 1998, 1999 The NetBSD Foundation, Inc.
All rights reserved.

This code is derived from software contributed to The NetBSD Foundation
by Lennart Augustsson <augustss@netbsd.org> and Charles M. Hannum.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE NETBSD FOUNDATION, INC. AND CONTRIBUTORS
``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE FOUNDATION OR CONTRIBUTORS
BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
*/
/* ES1371 AC'97 output, adapted for Freax from the OpenBSD eap(4) / Freax
 * register sequence.  Fixed 48 kHz playback uses a cyclic S16 stereo DMA
 * ring and polled period acknowledgements. */
#include <freax/audio.h>
#include <freax/pci.h>
#include <freax/printk.h>
#include <freax/string.h>
#include <freax/spinlock.h>
#include <freax/time.h>
#include <freax/sched.h>
#include <asm/io.h>
#include <asm/pgtable.h>

#define ES1371_VENDOR 0x1274
#define ES1371_DEVICE 0x1371
#define ES1371_RING_FRAMES 16384u
#define ES1371_RING_BYTES (ES1371_RING_FRAMES * 4u)
#define ES1371_PERIOD_FRAMES 1024u

static u16 es1371_io;
static bool es1371_ready;
static u64 es1371_played;
static u8 es1371_buf[ES1371_RING_BYTES] __attribute__((aligned(4096)));

static void es1371_delay_us(u32 us)
{
    volatile u32 n = us * 50u;

    while (n--)
        __asm__ volatile("pause");
}

static bool es1371_wait_bits(u32 reg, u32 mask, u32 value)
{
    for (u32 i = 0; i < 5000; i++) {
        if ((inl((u16)(es1371_io + reg)) & mask) == value)
            return true;
        es1371_delay_us(1);
    }
    return false;
}

static bool es1371_src_write(u32 index, u16 value)
{
    u32 control;

    if (!es1371_wait_bits(0x10, 0x00800000u, 0))
        return false;
    control = inl((u16)(es1371_io + 0x10)) & 0x00780000u;
    outl((u16)(es1371_io + 0x10),
         control | (index << 25) | 0x01000000u | value);
    return es1371_wait_bits(0x10, 0x00800000u, 0);
}

static bool es1371_codec_command(u32 reg, u16 value, bool read)
{
    u32 saved;

    if (!es1371_wait_bits(0x14, 0x40000000u, 0) ||
        !es1371_wait_bits(0x10, 0x00800000u, 0))
        return false;
    saved = inl((u16)(es1371_io + 0x10)) & 0x00780000u;
    outl((u16)(es1371_io + 0x10), saved | 0x00010000u);
    if (!es1371_wait_bits(0x10, 0x00870000u, 0) ||
        !es1371_wait_bits(0x10, 0x00870000u, 0x00010000u)) {
        outl((u16)(es1371_io + 0x10), saved);
        return false;
    }
    outl((u16)(es1371_io + 0x14),
         (reg << 16) | value | (read ? 0x00800000u : 0));
    bool ready = es1371_wait_bits(0x10, 0x00800000u, 0);

    outl((u16)(es1371_io + 0x10), saved);
    return ready && es1371_wait_bits(0x14, 0x40000000u, 0);
}

int es1371_init(void)
{
    struct pci_dev dev;
    u32 bar;
    u16 vendor;

    if (es1371_ready)
        return 0;
    if (pci_find(ES1371_VENDOR, ES1371_DEVICE, &dev) != 0)
        return -1;
    pci_enable(&dev);
    bar = pci_bar_base(&dev, 0);
    if (!bar || !pci_bar_is_io(&dev, 0) || bar > 0xffc0u)
        return -1;
    es1371_io = (u16)bar;
    outl((u16)(es1371_io + 0x20), 0);
    outl(es1371_io, 0);
    outl((u16)(es1371_io + 0x18), 0);
    outl(es1371_io, 0x00004000u);
    es1371_delay_us(20);
    outl(es1371_io, 0);
    es1371_delay_us(20);
    outl((u16)(es1371_io + 0x10), 0x00400000u);
    for (u32 i = 0; i < 128; i++)
        if (!es1371_src_write(i, 0))
            return -1;
    /* Fixed 48 kHz ratio, unity volume. DAC1 and ADC stay disabled. */
    static const u32 engines[] = { 0x70, 0x74, 0x78 };

    for (u32 i = 0; i < 3; i++) {
        if (!es1371_src_write(engines[i], 16u << 4) ||
            !es1371_src_write(engines[i] + 1, 16u << 10))
            return -1;
    }
    for (u32 i = 0x7c; i <= 0x7f; i++)
        if (!es1371_src_write(i, 1u << 12))
            return -1;
    outl((u16)(es1371_io + 0x10), 0);
    if (!es1371_codec_command(0, 0, false) ||
        !es1371_codec_command(0x26, 0, false) ||
        !es1371_codec_command(0x02, 0, false) ||
        !es1371_codec_command(0x04, 0, false) ||
        !es1371_codec_command(0x18, 0, false))
        return -1;
    if (!es1371_codec_command(0x7c, 0, true) ||
        !es1371_wait_bits(0x14, 0x80000000u, 0x80000000u))
        return -1;
    vendor = (u16)inl((u16)(es1371_io + 0x14));
    memset(es1371_buf, 0, sizeof(es1371_buf));
    es1371_ready = true;
    pr_info("audio: ES1371 IO=%x codec vendor=%x 48k stereo\n",
            es1371_io, vendor);
    return 0;
}

int es1371_set_volume(int percent)
{
    u16 v;

    if (!es1371_ready)
        return -1;
    if (percent < 0)
        percent = 0;
    if (percent > 100)
        percent = 100;
    v = (u16)(((100 - percent) * 0x1f) / 100);
    if (!es1371_codec_command(0x02, (u16)(v | (v << 8)), false) ||
        !es1371_codec_command(0x18, (u16)(v | (v << 8)), false))
        return -1;
    return 0;
}

bool es1371_present(void)
{
    return es1371_ready;
}

int es1371_play(const void *buf, usize len, u32 rate)
{
    const u8 *src = (const u8 *)buf;
    u64 deadline;

    if (!es1371_ready || !buf || !len)
        return -1;
    if (!rate)
        rate = 48000;
    if (rate != 48000)
        return -1;
    len &= ~(usize)3;
    if (!len)
        return 0;
    outl(es1371_io, inl(es1371_io) & ~0x20u);
    while (len) {
        usize chunk = len > ES1371_RING_BYTES ? ES1371_RING_BYTES : len;

        memcpy(es1371_buf, src, chunk);
        if (chunk < ES1371_RING_BYTES)
            memset(es1371_buf + chunk, 0, ES1371_RING_BYTES - chunk);
        outl((u16)(es1371_io + 0x10), 0x00010000u);
        outl((u16)(es1371_io + 0x20), 0x0010020cu);
        outl((u16)(es1371_io + 0x0c), 0x0000000cu);
        outl((u16)(es1371_io + 0x38), (u32)__pa_kernel(es1371_buf));
        outl((u16)(es1371_io + 0x3c), ES1371_RING_FRAMES - 1u);
        outl((u16)(es1371_io + 0x28), ES1371_PERIOD_FRAMES - 1u);
        outl(es1371_io, inl(es1371_io) | 0x20u);
        deadline = time_uptime_ms() + (u64)chunk * 1000ull / (48000ull * 4ull) +
                   200ull;
        while (time_uptime_ms() < deadline) {
            u32 status = inl((u16)(es1371_io + 4));

            if (status & 2u) {
                u32 serial = inl((u16)(es1371_io + 0x20));

                outl((u16)(es1371_io + 0x20), serial & ~0x200u);
                outl((u16)(es1371_io + 0x20), serial);
            }
            outl((u16)(es1371_io + 0x0c), 0x0000000cu);
            sched_sleep_ms(1);
        }
        outl(es1371_io, inl(es1371_io) & ~0x20u);
        es1371_played += chunk;
        src += chunk;
        len -= chunk;
    }
    return 0;
}

void es1371_info(struct freax_audio_info *info)
{
    if (!info)
        return;
    info->present = es1371_ready ? 1 : 0;
    info->rate = 48000;
    info->played = es1371_played;
}
