// SPDX-License-Identifier: Apache-2.0
/*
 * Sound Blaster 16 ISA audio driver for Freax.
 *
 * FREAX SB16 driver: Creative SB16 DSP command interface, ISA IRQ and
 * 16-bit DMA channel handling.  Freax integration adds runtime port probing,
 * mixer/IRQ configuration, bounded DSP handshakes, single-buffer 16-bit
 * stereo S16 playback and /proc status.
 */
#include <freax/audio.h>
#include <freax/errno.h>
#include <freax/mm.h>
#include <freax/printk.h>
#include <freax/sched.h>
#include <freax/spinlock.h>
#include <freax/string.h>
#include <freax/time.h>
#include <asm/boot.h>
#include <asm/cpu.h>
#include <asm/idt.h>
#include <asm/io.h>
#include <asm/pgtable.h>

#define SB16_DEFAULT_PORT     0x220
#define SB16_DEFAULT_IRQ      5
#define SB16_DEFAULT_DMA8     1
#define SB16_DEFAULT_DMA16    5
#define SB16_NATIVE_RATE      44100
#define SB16_BUF_BYTES        (48 * 1024)
#define SB16_BUF_ALIGN        65536

/* Register offsets from the configured base port (0x220 etc.). */
#define SB_REG_MIXER          0x04
#define SB_REG_MIXER_DATA     0x05
#define SB_REG_RESET          0x06
#define SB_REG_READ           0x0A
#define SB_REG_WRITE          0x0C
#define SB_REG_STATE          0x0E
#define SB_REG_INTR16         0x0F

#define DSP_CMD_SET_RATE      0x41
#define DSP_CMD_SPEAKER_ON    0xD1
#define DSP_CMD_STOP_16BIT    0xD5
#define DSP_CMD_GET_VERSION   0xE1
#define DSP_CMD_PLAY_16BIT    0xB6
#define DSP_MODE_S16_STEREO   0x30

#define MIXER_MASTER_VOL      0x22
#define MIXER_IRQ_SELECT      0x80
#define MIXER_DMA_SELECT      0x81

static u16 sb16_io;
static u32 sb16_irq = SB16_DEFAULT_IRQ;
static u32 sb16_dma8 = SB16_DEFAULT_DMA8;
static u32 sb16_dma16 = SB16_DEFAULT_DMA16;
static u8 sb16_dsp_major;
static u8 sb16_dsp_minor;
static u8 sb16_volume = 80;
static bool sb16_ready;
static bool sb16_irq_ok;
static bool sb16_busy;
static struct spinlock sb16_lock = SPINLOCK_INITIALIZER("sb16");
static u64 sb16_phys;
static u64 sb16_played;
static u64 sb16_hw_bytes;
static volatile u64 sb16_irq_count;
static volatile u64 sb16_timeouts;
static volatile u32 sb16_irq_seen;

/* 64 KiB aligned so it never crosses a 64 KiB ISA DMA boundary. */
static u8 sb16_dma_buf[SB16_BUF_BYTES] __attribute__((aligned(SB16_BUF_ALIGN)));

static void sb16_delay_us(u32 us)
{
    /* ISA post/pre IO delay; plenty for the DSP reset pulse. */
    for (u32 i = 0; i < us; i++) {
        io_delay();
        cpu_relax();
    }
}

static bool sb16_dsp_write(u8 value)
{
    for (u32 i = 0; i < 10000; i++) {
        if (!(inb(sb16_io + SB_REG_WRITE) & 0x80)) {
            outb(sb16_io + SB_REG_WRITE, value);
            return true;
        }
        sb16_delay_us(1);
    }
    return false;
}

static int sb16_dsp_read(void)
{
    for (u32 i = 0; i < 10000; i++) {
        if (inb(sb16_io + SB_REG_STATE) & 0x80)
            return (int)inb(sb16_io + SB_REG_READ);
        sb16_delay_us(1);
    }
    return -1;
}

static bool sb16_reset(void)
{
    outb(sb16_io + SB_REG_RESET, 1);
    sb16_delay_us(5);
    outb(sb16_io + SB_REG_RESET, 0);
    for (u32 i = 0; i < 1000; i++) {
        if (inb(sb16_io + SB_REG_STATE) & 0x80)
            return inb(sb16_io + SB_REG_READ) == 0xAA;
        sb16_delay_us(10);
    }
    return false;
}

static void sb16_mixer_write(u8 reg, u8 value)
{
    outb(sb16_io + SB_REG_MIXER, reg);
    outb(sb16_io + SB_REG_MIXER_DATA, value);
}

static u8 sb16_mixer_read(u8 reg)
{
    outb(sb16_io + SB_REG_MIXER, reg);
    return inb(sb16_io + SB_REG_MIXER_DATA);
}

static u8 sb16_irq_code(u32 irq)
{
    switch (irq) {
    case 5:
        return 0x02;
    case 7:
        return 0x04;
    case 9:
        return 0x01;
    case 10:
        return 0x08;
    default:
        return 0x02;
    }
}

static u32 sb16_irq_from_code(u8 code)
{
    switch (code) {
    case 0x02:
        return 5;
    case 0x04:
        return 7;
    case 0x01:
        return 9;
    case 0x08:
        return 10;
    default:
        return 0;
    }
}

static u32 sb16_ctz8(u8 value)
{
    for (u32 i = 0; i < 8; i++) {
        if (value & (1u << i))
            return i;
    }
    return 0xFFFFFFFFu;
}

static void sb16_irq_handler(struct pt_regs *regs, void *data)
{
    (void)regs;
    (void)data;
    if (sb16_io)
        (void)inb(sb16_io + SB_REG_INTR16);
    sb16_irq_count++;
    sb16_irq_seen = 1;
}

static u32 sb16_cmd_u32(const char *key, u32 def, u32 base)
{
    const char *cmd = boot_cmdline();
    const char *p;
    u32 value = 0;
    bool any = false;

    if (!cmd)
        return def;
    p = strstr(cmd, key);
    if (!p)
        return def;
    p += strlen(key);
    while (*p) {
        u32 digit;

        if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
            break;
        if (base == 16 && (*p == 'x' || *p == 'X')) {
            any = true;
            p++;
            continue;
        }
        if (*p >= '0' && *p <= '9')
            digit = (u32)(*p - '0');
        else if (base == 16 && *p >= 'a' && *p <= 'f')
            digit = (u32)(*p - 'a') + 10u;
        else if (base == 16 && *p >= 'A' && *p <= 'F')
            digit = (u32)(*p - 'A') + 10u;
        else
            break;
        any = true;
        value = value * base + digit;
        p++;
    }
    return any ? value : def;
}

static void sb16_gate_take(void)
{
    for (;;) {
        u64 flags = spin_lock_irqsave(&sb16_lock);

        if (!sb16_busy) {
            sb16_busy = true;
            spin_unlock_irqrestore(&sb16_lock, flags);
            return;
        }
        spin_unlock_irqrestore(&sb16_lock, flags);
        sched_sleep_ms(1);
    }
}

static void sb16_gate_release(void)
{
    u64 flags = spin_lock_irqsave(&sb16_lock);

    sb16_busy = false;
    spin_unlock_irqrestore(&sb16_lock, flags);
}

static u16 sb16_dma_addr_port(void)
{
    /* 16-bit channels 5, 6, 7 use 0xC4, 0xC8, 0xCC on the slave 8237. */
    return (u16)(0xC4u + (sb16_dma16 - 5u) * 4u);
}

static u16 sb16_dma_page_port(void)
{
    switch (sb16_dma16) {
    case 6:
        return 0x89;
    case 7:
        return 0x8A;
    default:
        return 0x8B;
    }
}

static u8 sb16_dma_local(void)
{
    return (u8)(sb16_dma16 & 3u);
}

static bool sb16_dma_program(u32 phys, u32 bytes)
{
    u32 last = phys + bytes - 1u;
    u32 units = bytes / 2u;
    u16 addr_port = sb16_dma_addr_port();
    u16 page_port = sb16_dma_page_port();
    u8 local = sb16_dma_local();
    u16 offset = (u16)((phys >> 1) & 0xFFFFu);
    u16 count = (u16)(units - 1u);

    if (phys >= 0x01000000u || last >= 0x01000000u)
        return false;
    /* Word channels must not cross a 128 KiB DMA page. */
    if ((phys >> 17) != (last >> 17))
        return false;
    if (!bytes || (bytes & 3u) || units > 0x10000u)
        return false;
    outb(0xD4, (u8)(0x04u | local));      /* mask channel */
    outb(0xD8, 0);                        /* clear byte pointer */
    outb(0xD6, (u8)(0x58u | local));      /* single/auto-init, mem->dev */
    outb(page_port, (u8)(phys >> 16));
    outb(addr_port, (u8)(offset & 0xFF));
    outb(addr_port, (u8)(offset >> 8));
    outb(0xD8, 0);
    outb((u16)(addr_port + 2), (u8)(count & 0xFF));
    outb((u16)(addr_port + 2), (u8)(count >> 8));
    outb(0xD4, local);                    /* unmask channel */
    return true;
}

static void sb16_dma_stop(void)
{
    outb(0xD4, (u8)(0x04u | sb16_dma_local()));
}

static int sb16_play_chunk(const void *data, u32 bytes, u32 rate)
{
    u16 count = (u16)(bytes / 2u - 1u);
    u64 start_ms;
    u64 duration_ms;
    u64 deadline;
    bool acked = false;

    if (!bytes || (bytes & 3u))
        return 0;
    if (data != (const void *)sb16_dma_buf)
        memcpy(sb16_dma_buf, data, bytes);
    sb16_irq_seen = 0;
    if (!sb16_dsp_write(DSP_CMD_SET_RATE) ||
        !sb16_dsp_write((u8)(rate >> 8)) ||
        !sb16_dsp_write((u8)(rate & 0xFF)))
        return -EIO;
    if (!sb16_dma_program((u32)sb16_phys, bytes)) {
        pr_err("[audio] sb16 dma program failed phys=0x%lx bytes=%u\n",
               (unsigned long)sb16_phys, bytes);
        return -EIO;
    }
    if (!sb16_dsp_write(DSP_CMD_PLAY_16BIT) ||
        !sb16_dsp_write(DSP_MODE_S16_STEREO) ||
        !sb16_dsp_write((u8)(count & 0xFF)) ||
        !sb16_dsp_write((u8)(count >> 8))) {
        sb16_dma_stop();
        (void)sb16_dsp_write(DSP_CMD_STOP_16BIT);
        return -EIO;
    }
    duration_ms = ((u64)bytes * 1000ull) / ((u64)rate * 4ull);
    start_ms = time_uptime_ms();
    deadline = start_ms + duration_ms + (sb16_irq_ok ? 250ull : 20ull);
    for (;;) {
        u64 now;

        if (sb16_irq_seen && time_uptime_ms() + 5ull >= start_ms + duration_ms) {
            acked = true;
            break;
        }
        now = time_uptime_ms();
        if (now >= deadline)
            break;
        sched_sleep_ms(1);
    }
    (void)sb16_dsp_write(DSP_CMD_STOP_16BIT);
    sb16_dma_stop();
    (void)inb(sb16_io + SB_REG_INTR16);
    if (!acked)
        sb16_timeouts++;
    sb16_hw_bytes += bytes;
    return 0;
}

/* Linear-interpolating copy from S16 stereo input to the DMA buffer. */
static int sb16_resample_chunk(const s16 *in, u32 in_frames, u64 *pos,
                               u64 step, u32 *out_frames)
{
    s16 *out = (s16 *)sb16_dma_buf;
    u32 frames = 0;

    while (frames * 4u + 4u <= SB16_BUF_BYTES) {
        u32 idx = (u32)(*pos >> 16);
        u32 frac = (u32)(*pos & 0xFFFFu);
        s32 l, r;

        if ((u64)idx + 1ull >= (u64)in_frames)
            break;
        l = (s32)in[idx * 2] +
            (s32)(((s64)in[(idx + 1) * 2] - (s64)in[idx * 2]) *
                  (s32)frac >> 16);
        r = (s32)in[idx * 2 + 1] +
            (s32)(((s64)in[(idx + 1) * 2 + 1] -
                   (s64)in[idx * 2 + 1]) * (s32)frac >> 16);
        out[frames * 2] = (s16)l;
        out[frames * 2 + 1] = (s16)r;
        frames++;
        *pos += step;
    }
    *out_frames = frames;
    return frames ? 0 : -EIO;
}

int sb16_init(void)
{
    static const u16 ports[] = { 0x220, 0x240, 0x260, 0x210 };
    u32 forced_port;
    u32 forced_irq;
    u32 forced_dma8;
    u32 forced_dma16;

    if (sb16_ready)
        return 0;
    forced_port = sb16_cmd_u32("sb16_port=", 0, 16);
    forced_irq = sb16_cmd_u32("sb16_irq=", 0xFFFFFFFFu, 10);
    forced_dma8 = sb16_cmd_u32("sb16_dma=", 0xFFFFFFFFu, 10);
    forced_dma16 = sb16_cmd_u32("sb16_dma16=", 0xFFFFFFFFu, 10);
    if (forced_irq != 5 && forced_irq != 7 && forced_irq != 9 &&
        forced_irq != 10)
        forced_irq = 0xFFFFFFFFu;
    if (forced_dma16 < 5 || forced_dma16 > 7)
        forced_dma16 = 0xFFFFFFFFu;
    if (forced_dma8 != 0 && forced_dma8 != 1 && forced_dma8 != 3)
        forced_dma8 = 0xFFFFFFFFu;
    sb16_phys = __pa_kernel(sb16_dma_buf);
    if (sb16_phys >= 0x01000000ull ||
        (sb16_phys >> 17) != ((sb16_phys + SB16_BUF_BYTES - 1ull) >> 17)) {
        pr_err("[audio] sb16 dma buffer unusable phys=0x%lx\n",
               (unsigned long)sb16_phys);
        return -EIO;
    }

    for (u32 i = 0; i < sizeof(ports) / sizeof(ports[0]); i++) {
        int major;
        int minor;
        u8 mix_irq;
        u8 mix_dma;
        u32 irq;
        u32 dma8;
        u32 dma16;

        if (forced_port && ports[i] != forced_port)
            continue;
        sb16_io = ports[i];
        if (!sb16_reset())
            continue;
        if (!sb16_dsp_write(DSP_CMD_GET_VERSION))
            continue;
        major = sb16_dsp_read();
        minor = sb16_dsp_read();
        if (major < 4 || minor < 0) {
            sb16_io = 0;
            continue;
        }
        sb16_dsp_major = (u8)major;
        sb16_dsp_minor = (u8)minor;
        /* Mixer 0x80/0x81 expose the configured IRQ and DMA channels on
         * SB16 (and QEMU), so non-default jumper settings are discovered. */
        mix_irq = sb16_mixer_read(MIXER_IRQ_SELECT);
        mix_dma = sb16_mixer_read(MIXER_DMA_SELECT);
        irq = forced_irq != 0xFFFFFFFFu ? forced_irq
                                        : sb16_irq_from_code(mix_irq);
        if (!irq)
            irq = SB16_DEFAULT_IRQ;
        dma16 = forced_dma16 != 0xFFFFFFFFu ? forced_dma16
                                            : sb16_ctz8(mix_dma & 0xF0);
        if (dma16 < 5 || dma16 > 7)
            dma16 = SB16_DEFAULT_DMA16;
        dma8 = forced_dma8 != 0xFFFFFFFFu ? forced_dma8
                                          : sb16_ctz8(mix_dma & 0x0F);
        if (dma8 != 0 && dma8 != 1 && dma8 != 3)
            dma8 = SB16_DEFAULT_DMA8;
        sb16_irq = irq;
        sb16_dma8 = dma8;
        sb16_dma16 = dma16;
        if (irq_request(sb16_irq, sb16_irq_handler, NULL, "sb16") == 0)
            sb16_irq_ok = true;
        else
            pr_warn("[audio] sb16 irq=%u unavailable, using timer pacing\n",
                    sb16_irq);
        sb16_mixer_write(MIXER_IRQ_SELECT, sb16_irq_code(sb16_irq));
        sb16_mixer_write(MIXER_DMA_SELECT,
                         (u8)((1u << sb16_dma8) | (1u << sb16_dma16)));
        (void)sb16_dsp_write(DSP_CMD_SPEAKER_ON);
        sb16_mixer_write(MIXER_MASTER_VOL, 0xCC);
        sb16_volume = 80;
        sb16_ready = true;
        pr_info("[audio] sb16 ready port=0x%x irq=%u dma8=%u dma16=%u dsp=%u.%u rate=%u buf=0x%lx irq_ok=%u\n",
                sb16_io, sb16_irq, sb16_dma8, sb16_dma16,
                sb16_dsp_major, sb16_dsp_minor, SB16_NATIVE_RATE,
                (unsigned long)sb16_phys, sb16_irq_ok ? 1u : 0u);
        return 0;
    }
    sb16_io = 0;
    pr_info("[audio] sb16 not found\n");
    return -ENODEV;
}

bool sb16_present(void)
{
    return sb16_ready;
}

int sb16_set_volume(int percent)
{
    u8 nibble;

    if (!sb16_ready)
        return -1;
    if (percent < 0)
        percent = 0;
    if (percent > 100)
        percent = 100;
    nibble = (u8)((percent * 15) / 100);
    sb16_mixer_write(MIXER_MASTER_VOL, (u8)((nibble << 4) | nibble));
    sb16_volume = (u8)percent;
    return 0;
}

int sb16_play(const void *buf, usize len, u32 rate)
{
    const s16 *in;
    u32 hw_rate;
    int ret = 0;

    if (!sb16_ready)
        return -ENODEV;
    if (!buf || !len)
        return -EINVAL;
    if (!rate)
        rate = SB16_NATIVE_RATE;
    if (rate > SB16_NATIVE_RATE)
        hw_rate = SB16_NATIVE_RATE;
    else if (rate < 5000)
        hw_rate = 5000;
    else
        hw_rate = rate;
    len &= ~(usize)3;
    if (!len)
        return 0;
    in = (const s16 *)buf;
    sb16_gate_take();
    (void)sb16_dsp_write(DSP_CMD_SPEAKER_ON);
    if (hw_rate == rate) {
        usize off = 0;

        while (off < len) {
            u32 chunk = (u32)(len - off);

            if (chunk > SB16_BUF_BYTES)
                chunk = SB16_BUF_BYTES;
            chunk &= ~3u;
            if (!chunk)
                break;
            ret = sb16_play_chunk((const u8 *)buf + off, chunk, hw_rate);
            if (ret)
                break;
            off += chunk;
        }
    } else {
        u32 in_frames = (u32)(len / 4u);
        u64 step = ((u64)rate << 16) / (u64)hw_rate;
        u64 pos = 0;

        while ((pos >> 16) + 1ull < (u64)in_frames) {
            u32 out_frames = 0;

            if (sb16_resample_chunk(in, in_frames, &pos, step,
                                    &out_frames) != 0)
                break;
            ret = sb16_play_chunk(sb16_dma_buf, out_frames * 4u, hw_rate);
            if (ret)
                break;
        }
    }
    if (ret == 0)
        sb16_played += len;
    sb16_gate_release();
    return ret ? ret : 0;
}

void sb16_info(struct freax_audio_info *info)
{
    if (!info)
        return;
    info->present = sb16_ready ? 1 : 0;
    info->rate = SB16_NATIVE_RATE;
    info->played = sb16_played;
}

usize sb16_proc_dump(char *buf, usize cap)
{
    int n;

    n = snprintf(buf, cap,
                 "present=%u port=0x%x irq=%u dma8=%u dma16=%u dsp=%u.%u "
                 "rate=%u format=s16le-stereo buffer=0x%lx bytes=%u "
                 "played=%lu hw_bytes=%lu irqs=%lu timeouts=%lu volume=%u "
                 "irq_ok=%u\n",
                 sb16_ready ? 1u : 0u, sb16_io, sb16_irq, sb16_dma8,
                 sb16_dma16, sb16_dsp_major, sb16_dsp_minor,
                 SB16_NATIVE_RATE, (unsigned long)sb16_phys,
                 SB16_BUF_BYTES, (unsigned long)sb16_played,
                 (unsigned long)sb16_hw_bytes,
                 (unsigned long)sb16_irq_count,
                 (unsigned long)sb16_timeouts, sb16_volume,
                 sb16_irq_ok ? 1u : 0u);
    return n > 0 ? (usize)n : 0;
}
