#include <freax/audio.h>
#include <freax/pci.h>
#include <freax/printk.h>
#include <freax/string.h>
#include <freax/spinlock.h>
#include <freax/time.h>
#include <freax/sched.h>
#include <asm/io.h>
#include <asm/pgtable.h>

#define AC97_VENDOR 0x8086
#define AC97_DEVICE 0x2415
#define AC97_BUF_SIZE (256 * 1024)
#define AC97_BD_COUNT 8
/* Max 16-bit samples per descriptor is 65535; keep frames 4-byte aligned. */
#define AC97_BD_MAX_BYTES 131064

struct ac97_bd {
    u32 addr;
    u16 len;
    u16 flags;
} __packed;

static u16 ac97_nam;
static u16 ac97_nabm;
static bool ac97_ready;
static bool ac97_busy;
static struct spinlock ac97_lock = { .name = "ac97" };
static u64 ac97_played;
static u8 ac97_buf[AC97_BUF_SIZE] __attribute__((aligned(4096)));
static struct ac97_bd ac97_bd[AC97_BD_COUNT] __attribute__((aligned(16)));

static void ac97_delay(void)
{
    for (volatile u32 i = 0; i < 200000; i++)
        cpu_relax();
}

static void ac97_codec_write(u8 reg, u16 value)
{
    outw(ac97_nam + reg, value);
}

int ac97_init(void)
{
    struct pci_dev dev;
    u32 nam;
    u32 nabm;

    if (ac97_ready)
        return 0;
    if (pci_find(AC97_VENDOR, AC97_DEVICE, &dev) != 0)
        return -1;
    pci_enable(&dev);
    nam = pci_bar_base(&dev, 0);
    nabm = pci_bar_base(&dev, 1);
    if (!nam || !nabm || !pci_bar_is_io(&dev, 0) || !pci_bar_is_io(&dev, 1))
        return -1;
    ac97_nam = (u16)nam;
    ac97_nabm = (u16)nabm;
    outb(ac97_nabm + 0x1b, 0);
    ac97_codec_write(0x00, 0x0000);
    ac97_delay();
    ac97_codec_write(0x02, 0x0808);
    ac97_codec_write(0x18, 0x0808);
    ac97_codec_write(0x2a, 0x0001);
    ac97_codec_write(0x2c, 48000);
    ac97_delay();
    ac97_ready = true;
    pr_info("audio: AC97 nam=%x nabm=%x 48k stereo\n", ac97_nam, ac97_nabm);
    return 0;
}

int ac97_set_volume(int percent)
{
    u16 v;

    if (!ac97_ready)
        return -1;
    if (percent < 0)
        percent = 0;
    if (percent > 100)
        percent = 100;
    v = (u16)(((100 - percent) * 0x1f) / 100);
    ac97_codec_write(0x02, (u16)(v | (v << 8)));
    ac97_codec_write(0x18, (u16)(v | (v << 8)));
    return 0;
}

bool ac97_present(void)
{
    return ac97_ready;
}

static void ac97_gate_take(void)
{
    for (;;) {
        u64 flags = spin_lock_irqsave(&ac97_lock);

        if (!ac97_busy) {
            ac97_busy = true;
            spin_unlock_irqrestore(&ac97_lock, flags);
            return;
        }
        spin_unlock_irqrestore(&ac97_lock, flags);
        sched_sleep_ms(1);
    }
}

static void ac97_gate_release(void)
{
    u64 flags = spin_lock_irqsave(&ac97_lock);

    ac97_busy = false;
    spin_unlock_irqrestore(&ac97_lock, flags);
}

int ac97_play(const void *buf, usize len, u32 rate)
{
    u32 timeout;
    u64 deadline;
    int nbd = 0;
    int off = 0;
    bool timed_out = false;

    if (!ac97_ready || !buf || !len)
        return -1;
    if (len > AC97_BUF_SIZE)
        len = AC97_BUF_SIZE;
    len &= ~(usize)3;
    if (!len)
        return 0;
    if (!rate)
        rate = 48000;
    ac97_gate_take();
    memcpy(ac97_buf, buf, len);
    ac97_codec_write(0x2c, (u16)rate);
    /* Reset the bus-master register set so CIV/PICB return to zero.
     * Without this, the second playback starts at CIV=1 while LVI=0 and the
     * engine never consumes a buffer on real AC'97 and QEMU codecs. */
    outb(ac97_nabm + 0x1b, 0);
    outb(ac97_nabm + 0x1b, 0x02);
    for (timeout = 0; timeout < 10000; timeout++)
        cpu_relax();
    outb(ac97_nabm + 0x1b, 0);
    outb(ac97_nabm + 0x16, 0x1c);
    /* Chain up to eight descriptors so one call plays continuously without
     * stopping at a 64 KiB buffer boundary.  The length field counts 16-bit
     * samples (bytes / 2), and only the final descriptor needs BUP. */
    while (off < (int)len && nbd < AC97_BD_COUNT) {
        int seg = (int)len - off;

        if (seg > AC97_BD_MAX_BYTES)
            seg = AC97_BD_MAX_BYTES;
        seg &= ~3;
        if (seg <= 0)
            break;
        ac97_bd[nbd].addr = (u32)__pa_kernel(ac97_buf + off);
        ac97_bd[nbd].len = (u16)(seg / 2);
        ac97_bd[nbd].flags = (off + seg >= (int)len) ? 0xc000 : 0x8000;
        off += seg;
        nbd++;
    }
    if (!nbd) {
        ac97_gate_release();
        return 0;
    }
    outl(ac97_nabm + 0x10, (u32)__pa_kernel(ac97_bd));
    outb(ac97_nabm + 0x15, (u8)(nbd - 1));
    outb(ac97_nabm + 0x1b, 0x01);
    /* Sleep instead of spinning with IRQs off so playback does not freeze
     * the rest of the system. */
    deadline = time_uptime_ms() + (u64)len * 1000ull / ((u64)rate * 4ull) +
               500ull;
    for (;;) {
        u16 status = inw(ac97_nabm + 0x16);

        if (status & 0x0005)
            break;
        if (time_uptime_ms() >= deadline) {
            timed_out = true;
            break;
        }
        sched_sleep_ms(1);
    }
    outb(ac97_nabm + 0x1b, 0);
    outb(ac97_nabm + 0x16, 0x1c);
    ac97_gate_release();
    if (timed_out)
        return -2;
    ac97_played += len;
    return 0;
}

void ac97_info(struct freax_audio_info *info)
{
    if (!info)
        return;
    info->present = ac97_ready ? 1 : 0;
    info->rate = 48000;
    info->played = ac97_played;
}
