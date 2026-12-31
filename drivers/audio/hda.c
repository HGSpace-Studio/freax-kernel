/* Intel High Definition Audio output driver.
 *
 * Supports any HDA controller (PCI class 04/03), CORB/RIRB command rings,
 * codec discovery, one playback stream and 16-bit stereo PCM.  Input rates
 * other than 48 kHz are linearly resampled so the stream always runs at the
 * controller's native 48 kHz frame clock.
 */
#include <freax/audio.h>
#include <freax/pci.h>
#include <freax/errno.h>
#include <freax/printk.h>
#include <freax/string.h>
#include <freax/spinlock.h>
#include <freax/time.h>
#include <freax/sched.h>
#include <freax/mm.h>
#include <freax/net.h>
#include <asm/io.h>
#include <asm/pgtable.h>

#define HDA_GCAP        0x00
#define HDA_GCTL        0x08
#define HDA_STATESTS    0x0E
#define HDA_INTCTL      0x20
#define HDA_INTSTS      0x24
#define HDA_CORBLBASE   0x40
#define HDA_CORBUBASE   0x44
#define HDA_CORBWP      0x48
#define HDA_CORBRP      0x4A
#define HDA_CORBCTL     0x4C
#define HDA_CORBSIZE    0x4E
#define HDA_RIRBLBASE   0x50
#define HDA_RIRBUBASE   0x54
#define HDA_RIRBWP      0x58
#define HDA_RINTCNT     0x5A
#define HDA_RIRBCTL     0x5C
#define HDA_RIRBSIZE    0x5E
#define HDA_ICW         0x60
#define HDA_IRR         0x64
#define HDA_IRS         0x68
#define HDA_SD_BASE     0x100
#define HDA_SD_STRIDE   0x20

#define HDA_SDCTL       0x00
#define HDA_SDSTS       0x03
#define HDA_SDLPIB      0x04
#define HDA_SDCBL       0x08
#define HDA_SDLVI       0x0C
#define HDA_SDFMT       0x12
#define HDA_SDBDPL      0x18
#define HDA_SDBDPU      0x1C

#define HDA_VERB_GET_PARAM      0xF00
#define HDA_VERB_SET_STREAM     0x706
#define HDA_VERB_SET_FORMAT     0x200
#define HDA_VERB_SET_AMP        0x300
#define HDA_VERB_SET_PIN        0x707
#define HDA_VERB_SET_EAPD       0x70C
#define HDA_VERB_SET_POWER      0x705

#define HDA_PARAM_NODE_COUNT    0x04
#define HDA_PARAM_FG_TYPE       0x05
#define HDA_PARAM_WIDGET_CAPS   0x09
#define HDA_PARAM_PIN_CAPS      0x0C
#define HDA_PARAM_INPUT_AMP     0x0D
#define HDA_PARAM_CONN_LEN      0x0E
#define HDA_PARAM_POWER_STATE   0x0F

#define HDA_WIDGET_DAC          0x0
#define HDA_WIDGET_PIN          0x4

#define HDA_FMT_48K_16BIT_STEREO 0x0011
#define HDA_STREAM_TAG          1
#define HDA_RING_COUNT          256
#define HDA_PCM_MAX             (512 * 1024)
#define HDA_BDL_COUNT           4
#define HDA_BDL_CHUNK           (HDA_PCM_MAX / HDA_BDL_COUNT)

struct hda_bdl {
    u32 addr_lo;
    u32 addr_hi;
    u32 len;
    u32 flags;
} __packed;

struct hda {
    struct pci_dev pci;
    u64 mmio;
    u16 codec;
    int afg;              /* audio function group node */
    int dac;              /* output converter node */
    int pin;              /* output pin node */
    int stream_index;
    bool ready;
    u32 corb_wp;
    u32 rirb_rp;
    u32 *corb;
    u64 *rirb;
    u64 corb_phys;
    u64 rirb_phys;
    struct hda_bdl *bdl;
    u64 bdl_phys;
    u8 *pcm;
    u64 pcm_phys;
    struct spinlock lock;
    bool busy;
    u64 played;
};

static struct hda hda;

static u16 hda_read16(u32 off) { return mmio_read16(hda.mmio + off); }
static u32 hda_read32(u32 off) { return mmio_read32(hda.mmio + off); }
static void hda_write16(u32 off, u16 v) { mmio_write16(hda.mmio + off, v); }
static void hda_write32(u32 off, u32 v) { mmio_write32(hda.mmio + off, v); }
static void hda_write8(u32 off, u8 v) { mmio_write8(hda.mmio + off, v); }
static u8 hda_read8(u32 off) { return mmio_read8(hda.mmio + off); }

static void hda_delay(void)
{
    for (volatile u32 i = 0; i < 20000; i++)
        cpu_relax();
}

static u32 hda_verb(int nid, u32 verb4, u16 payload)
{
    return ((u32)hda.codec << 28) | ((u32)nid << 20) |
           ((verb4 & 0xF) << 16) | payload;
}

static u32 hda_cmd8(int nid, u32 verb12, u8 payload)
{
    return ((u32)hda.codec << 28) | ((u32)nid << 20) |
           ((verb12 & 0xFFF) << 8) | payload;
}

static int hda_send(u32 cmd, u32 *resp)
{
    u16 ics;

    if (!hda.ready)
        return -1;
    /* Immediate command interface: write ICW, pulse ICS.BUSY, poll VALID.
     * This avoids depending on CORB/RIRB DMA ordering during early boot. */
    for (u32 spin = 0; spin < 100000; spin++) {
        if (!(hda_read16(HDA_IRS) & 0x01))
            break;
        cpu_relax();
    }
    hda_write32(HDA_ICW, cmd);
    hda_write16(HDA_IRS, 0x01);
    for (u32 spin = 0; spin < 200000; spin++) {
        ics = hda_read16(HDA_IRS);
        if (ics & 0x02) {
            u32 value = hda_read32(HDA_IRR);

            hda_write16(HDA_IRS, 0x02);
            if (resp)
                *resp = value;
            return 0;
        }
        cpu_relax();
    }
    pr_info("audio: HDA IC timeout cmd=%08x ics=%04x\n", cmd,
            hda_read16(HDA_IRS));
    if (resp)
        *resp = 0;
    return -1;
}

static u32 hda_get_param(int nid, u8 param)
{
    u32 resp = 0;

    hda_send(hda_cmd8(nid, HDA_VERB_GET_PARAM, param), &resp);
    return resp;
}

static void hda_set_amp(int nid, int output, int gain)
{
    u16 payload = (u16)(output ? (0x8000 | (gain & 0xFF)) : (gain & 0xFF));

    hda_send(hda_verb(nid, 0x3, payload), NULL);
}

static int hda_controller_init(void)
{
    struct page *corb_page;
    struct page *rirb_page;
    struct page *bdl_page;
    u32 statests;

    pci_enable(&hda.pci);
    hda_write8(HDA_GCTL, 0);
    for (int i = 0; i < 1000; i++)
        io_wait();
    hda_write8(HDA_GCTL, 1); /* CRST */
    statests = 0;
    for (int i = 0; i < 2000; i++) {
        statests = hda_read16(HDA_STATESTS);
        if (statests)
            break;
        io_wait();
    }
    if (!statests) {
        statests = 0xFFFF;
        for (int i = 0; i < 2000; i++) {
            statests = hda_read16(HDA_STATESTS);
            if (statests)
                break;
            io_wait();
        }
    }
    if (!statests)
        return -ENODEV;
    hda.codec = (u16)__builtin_ctz((unsigned)statests);

    corb_page = alloc_zeroed_page(MIGRATE_UNMOVABLE);
    rirb_page = alloc_zeroed_page(MIGRATE_UNMOVABLE);
    bdl_page = alloc_zeroed_page(MIGRATE_UNMOVABLE);
    if (!corb_page || !rirb_page || !bdl_page)
        return -ENOMEM;
    hda.corb = page_address(corb_page);
    hda.rirb = page_address(rirb_page);
    hda.bdl = page_address(bdl_page);
    hda.pcm = kmalloc_aligned(HDA_PCM_MAX, 128);
    if (!hda.pcm)
        return -ENOMEM;
    hda.corb_phys = __pa(hda.corb);
    hda.rirb_phys = __pa(hda.rirb);
    hda.bdl_phys = __pa(hda.bdl);
    hda.pcm_phys = __pa(hda.pcm);

    hda_write8(HDA_CORBSIZE, 0x02); /* 256 entries */
    hda_write8(HDA_RIRBSIZE, 0x02);
    hda_write32(HDA_CORBLBASE, (u32)hda.corb_phys);
    hda_write32(HDA_CORBUBASE, (u32)(hda.corb_phys >> 32));
    hda_write32(HDA_RIRBLBASE, (u32)hda.rirb_phys);
    hda_write32(HDA_RIRBUBASE, (u32)(hda.rirb_phys >> 32));
    hda_write16(HDA_CORBRP, 0x8000);
    for (int i = 0; i < 1000; i++) {
        if (!(hda_read16(HDA_CORBRP) & 0x8000))
            break;
        io_wait();
    }
    hda_write16(HDA_CORBRP, 0);
    hda_write16(HDA_RIRBWP, 0x8000);
    hda_write16(HDA_RIRBWP, 0);
    hda.corb_wp = 0;
    hda.rirb_rp = 0;
    hda_write8(HDA_CORBCTL, 0x02);
    hda_write8(HDA_RIRBCTL, 0x02);
    hda_write32(HDA_INTCTL, 0);
    hda.ready = true;
    pr_info("audio: HDA rings corb=%llx rirb=%llx rp=%04x wp=%04x ctl=%02x/%02x sts=%04x\n",
            (unsigned long long)hda.corb_phys,
            (unsigned long long)hda.rirb_phys,
            hda_read16(HDA_CORBRP), hda_read16(HDA_CORBWP),
            hda_read8(HDA_CORBCTL), hda_read8(HDA_RIRBCTL),
            hda_read16(HDA_STATESTS));
    return 0;
}

static int hda_codec_init(void)
{
    u32 resp = hda_get_param(0, HDA_PARAM_NODE_COUNT);
    int start = (int)((resp >> 16) & 0xFF);
    int count = (int)(resp & 0xFF);

    pr_info("audio: HDA root nodes resp=%08x start=%d count=%d\n",
            resp, start, count);
    hda.afg = -1;
    for (int i = 0; i < count; i++) {
        int nid = start + i;
        u32 type = hda_get_param(nid, HDA_PARAM_FG_TYPE);

        if ((type & 0xFF) == 1) {
            hda.afg = nid;
            break;
        }
    }
    if (hda.afg < 0) {
        pr_info("audio: HDA no audio function group\n");
        return -ENODEV;
    }
    pr_info("audio: HDA afg nid=%d\n", hda.afg);

    resp = hda_get_param(hda.afg, HDA_PARAM_NODE_COUNT);
    start = (int)((resp >> 16) & 0xFF);
    count = (int)(resp & 0xFF);
    pr_info("audio: HDA widgets resp=%08x start=%d count=%d\n",
            resp, start, count);
    hda.dac = -1;
    hda.pin = -1;
    for (int i = 0; i < count; i++) {
        int nid = start + i;
        u32 caps = hda_get_param(nid, HDA_PARAM_WIDGET_CAPS);
        u32 type = (caps >> 20) & 0xF;

        if (type == HDA_WIDGET_DAC && hda.dac < 0)
            hda.dac = nid;
        if (type == HDA_WIDGET_PIN && hda.pin < 0) {
            u32 pcaps = hda_get_param(nid, HDA_PARAM_PIN_CAPS);

            if (pcaps & 0x10)
                hda.pin = nid;
        }
        pr_info("audio: HDA widget nid=%d type=%u caps=%08x\n", nid,
                (unsigned)type, (unsigned)caps);
    }
    if (hda.dac < 0 || hda.pin < 0) {
        pr_info("audio: HDA no dac/pin dac=%d pin=%d\n", hda.dac, hda.pin);
        return -ENODEV;
    }
    pr_info("audio: HDA codec=%u afg=%d dac=%d pin=%d\n",
            (unsigned)hda.codec, hda.afg, hda.dac, hda.pin);
    return 0;
}

static void hda_configure_codec(void)
{
    /* Bring the function group and converter/pin out of reset. */
    hda_send(hda_cmd8(hda.afg, HDA_VERB_SET_POWER, 0x00), NULL);
    hda_send(hda_cmd8(hda.pin, HDA_VERB_SET_POWER, 0x00), NULL);
    hda_send(hda_cmd8(hda.dac, HDA_VERB_SET_POWER, 0x00), NULL);
    hda_delay();
    hda_send(hda_cmd8(hda.dac, HDA_VERB_SET_STREAM,
                      (u8)((HDA_STREAM_TAG << 4) | 0)), NULL);
    hda_send(hda_verb(hda.dac, 0x2, HDA_FMT_48K_16BIT_STEREO), NULL);
    hda_set_amp(hda.dac, 1, 0x40);
    hda_set_amp(hda.pin, 1, 0x40);
    hda_send(hda_cmd8(hda.pin, HDA_VERB_SET_PIN, 0x40), NULL);
    hda_send(hda_cmd8(hda.pin, HDA_VERB_SET_EAPD, 0x02), NULL);
    hda_delay();
    {
        u32 conv = 0;
        u32 fmt = 0;

        hda_send(hda_cmd8(hda.dac, 0xF06, 0), &conv);
        hda_send(hda_cmd8(hda.dac, 0xA00, 0), &fmt);
        pr_info("audio: HDA conv=%02x fmt=%04x\n", conv, fmt);
    }
}

int hda_init(void)
{
    struct pci_dev pci;
    u64 bar;
    u32 size;
    u32 gcap;

    if (hda.ready)
        return 0;
    if (pci_find_class(0x04, 0x03, &pci) != 0)
        return -ENODEV;
    bar = pci_bar_base64(&pci, 0);
    size = pci_bar_size(&pci, 0);
    if (!bar || pci_bar_is_io(&pci, 0) || size < 0x1000)
        return -ENODEV;
    hda.pci = pci;
    paging_map_mmio(bar, size);
    hda.mmio = DIRECT_MAP_BASE + bar;
    gcap = hda_read16(HDA_GCAP);
    pr_info("audio: HDA gcap=%04x gctl=%02x statests=%04x\n", gcap,
            hda_read8(HDA_GCTL), hda_read16(HDA_STATESTS));
    spin_init(&hda.lock, "hda");
    if (hda_controller_init() != 0) {
        pr_err("audio: HDA controller init failed\n");
        return -ENODEV;
    }
    if (hda_codec_init() != 0) {
        pr_err("audio: HDA codec not usable\n");
        return -ENODEV;
    }
    hda_configure_codec();

    hda_write32(HDA_SD_BASE + HDA_SDCTL, 0);
    hda_write32(HDA_SD_BASE + HDA_SDCBL, 0);
    hda_write16(HDA_SD_BASE + HDA_SDFMT, HDA_FMT_48K_16BIT_STEREO);
    hda_write32(HDA_SD_BASE + HDA_SDBDPL, (u32)hda.bdl_phys);
    hda_write32(HDA_SD_BASE + HDA_SDBDPU, (u32)(hda.bdl_phys >> 32));
    pr_info("audio: HDA %04x:%04x bar=%llx gcap=%04x 48k stereo\n",
            pci.vendor, pci.device, (unsigned long long)bar, gcap);
    return 0;
}

bool hda_present(void)
{
    return hda.ready;
}

int hda_set_volume(int percent)
{
    u16 gain;

    if (!hda.ready)
        return -1;
    if (percent < 0)
        percent = 0;
    if (percent > 100)
        percent = 100;
    gain = (u16)((percent * 0x7F) / 100);
    hda_set_amp(hda.dac, 1, percent == 0 ? 0x80 : (int)gain);
    hda_set_amp(hda.pin, 1, percent == 0 ? 0x80 : (int)gain);
    return 0;
}

/* Mix 16-bit stereo frames from rate to 48 kHz. Returns output bytes. */
static int hda_resample(const s16 *in, int in_bytes, u32 rate, s16 *out, int cap)
{
    int in_frames = in_bytes / 4;
    u64 step = ((u64)rate << 16) / 48000ull;
    int out_frames = 0;
    u64 pos = 0;

    if (rate == 48000) {
        int copy = in_bytes;

        if (copy > cap)
            copy = cap;
        memcpy(out, in, (usize)copy);
        return copy;
    }
    if (!rate || in_frames < 2)
        return 0;
    while (out_frames * 4 + 4 <= cap) {
        u32 idx = (u32)(pos >> 16);
        u32 frac = (u32)(pos & 0xFFFF);
        s32 l, r;

        if (idx + 1 >= (u32)in_frames)
            break;
        l = (s32)in[idx * 2] + (s32)(((s64)in[(idx + 1) * 2] -
                                     (s64)in[idx * 2]) * (s32)frac >> 16);
        r = (s32)in[idx * 2 + 1] + (s32)(((s64)in[(idx + 1) * 2 + 1] -
                                         (s64)in[idx * 2 + 1]) * (s32)frac >> 16);
        out[out_frames * 2] = (s16)l;
        out[out_frames * 2 + 1] = (s16)r;
        out_frames++;
        pos += step;
    }
    return out_frames * 4;
}

static void hda_gate_take(void)
{
    for (;;) {
        u64 flags = spin_lock_irqsave(&hda.lock);

        if (!hda.busy) {
            hda.busy = true;
            spin_unlock_irqrestore(&hda.lock, flags);
            return;
        }
        spin_unlock_irqrestore(&hda.lock, flags);
        sched_sleep_ms(1);
    }
}

static void hda_gate_release(void)
{
    u64 flags = spin_lock_irqsave(&hda.lock);

    hda.busy = false;
    spin_unlock_irqrestore(&hda.lock, flags);
}

int hda_play(const void *buf, usize len, u32 rate)
{
    int bytes;
    int chunk;
    u32 total;
    u64 deadline;

    if (!hda.ready || !buf || !len)
        return -1;
    if (!rate)
        rate = 48000;
    hda_gate_take();
    bytes = hda_resample((const s16 *)buf, (int)len, rate,
                         (s16 *)hda.pcm, HDA_PCM_MAX);
    if (bytes <= 0) {
        hda_gate_release();
        return 0;
    }
    {
        int real = bytes;

        bytes = (bytes + 127) & ~127;
        if (bytes > HDA_PCM_MAX)
            bytes = HDA_PCM_MAX;
        memset(hda.pcm + real, 0, (usize)(bytes - real));
    }
    chunk = bytes / HDA_BDL_COUNT;
    if (chunk < 128)
        chunk = 128;
    chunk &= ~0x7f;
    total = 0;
    for (int i = 0; i < HDA_BDL_COUNT; i++) {
        u32 n = (u32)chunk;
        u32 off = total;

        if (i == HDA_BDL_COUNT - 1 || off + n > (u32)bytes)
            n = (u32)bytes - off;
        hda.bdl[i].addr_lo = (u32)(hda.pcm_phys + off);
        hda.bdl[i].addr_hi = (u32)((hda.pcm_phys + off) >> 32);
        hda.bdl[i].len = n;
        hda.bdl[i].flags = (i == HDA_BDL_COUNT - 1) ? 0x00000001 : 0;
        total = off + n;
    }
    hda_write32(HDA_SD_BASE + HDA_SDCTL, 0);
    hda_write32(HDA_SD_BASE + HDA_SDCBL, total);
    hda_write32(HDA_SD_BASE + HDA_SDLVI, HDA_BDL_COUNT - 1);
    hda_write16(HDA_SD_BASE + HDA_SDFMT, HDA_FMT_48K_16BIT_STEREO);
    hda_write32(HDA_SD_BASE + HDA_SDBDPL, (u32)hda.bdl_phys);
    hda_write32(HDA_SD_BASE + HDA_SDBDPU, (u32)(hda.bdl_phys >> 32));
    hda_write32(HDA_SD_BASE + HDA_SDCTL,
                ((u32)HDA_STREAM_TAG << 20) | 0x06);
    /* Sleep while the controller drains the buffer.  Busy-waiting here with
     * interrupts disabled stalled the whole machine during playback. */
    deadline = time_uptime_ms() + (u64)bytes * 1000ull / (48000ull * 4ull) +
               600ull;
    for (;;) {
        if (hda_read8(HDA_SD_BASE + HDA_SDSTS) & 0x04)
            break;
        if (time_uptime_ms() >= deadline)
            break;
        sched_sleep_ms(1);
    }
    hda_write32(HDA_SD_BASE + HDA_SDCTL, 0);
    hda_write8(HDA_SD_BASE + HDA_SDSTS, 0x1C);
    {
        u64 flags = spin_lock_irqsave(&hda.lock);

        hda.played += (u64)bytes;
        spin_unlock_irqrestore(&hda.lock, flags);
    }
    hda_gate_release();
    return 0;
}

void hda_info(struct freax_audio_info *info)
{
    if (!info)
        return;
    info->present = hda.ready ? 1 : 0;
    info->rate = 48000;
    info->played = hda.played;
}
