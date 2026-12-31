/* PC speaker beeper adapted from the OpenXJ380 pcspk driver.
 * Copyright (C) 2026 Freax Team / HGSpace Studio. Apache-2.0. */
#include <freax/audio.h>
#include <asm/io.h>

#define PCSPK_PIT_CH2   0x42
#define PCSPK_PIT_CMD   0x43
#define PCSPK_PORT      0x61
#define PCSPK_PIT_HZ    1193180u

static bool pcspk_ready;

int pcspk_init(void)
{
    outb(PCSPK_PORT, (u8)(inb(PCSPK_PORT) & 0xFC));
    pcspk_ready = true;
    return 0;
}

void pcspk_play(u32 frequency)
{
    u32 divisor;

    if (!pcspk_ready || !frequency) {
        pcspk_stop();
        return;
    }
    divisor = PCSPK_PIT_HZ / frequency;
    if (!divisor)
        divisor = 1;
    outb(PCSPK_PIT_CMD, 0xB6);
    outb(PCSPK_PIT_CH2, (u8)(divisor & 0xFF));
    outb(PCSPK_PIT_CH2, (u8)((divisor >> 8) & 0xFF));
    outb(PCSPK_PORT, (u8)(inb(PCSPK_PORT) | 3));
}

void pcspk_stop(void)
{
    if (!pcspk_ready)
        return;
    outb(PCSPK_PORT, (u8)(inb(PCSPK_PORT) & 0xFC));
}
