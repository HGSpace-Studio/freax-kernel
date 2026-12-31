/* SPDX-License-Identifier: Apache-2.0 */
/*
 * VirtIO RNG PCI driver for Freax.
 *
 * FREAX VirtIO RNG driver.
 * Implements the bounded modern PCI capability walk, VIRTIO_F_VERSION_1 negotiation,
 * single device-writable request descriptor and pinned DMA lifetime.
 *
 * Supports the modern/transitional PCI id 0x1044 through common/notify
 * capabilities and the legacy I/O transport id 0x1005. Interrupts are
 * disabled; completions are polled with a bounded timeout.
 */
#include <freax/types.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/pci.h>
#include <freax/printk.h>
#include <freax/mm.h>
#include <freax/time.h>
#include <freax/spinlock.h>
#include <asm/io.h>
#include <asm/pgtable.h>

#define VRNG_VENDOR              0x1af4
#define VRNG_DEVICE_MODERN       0x1044
#define VRNG_DEVICE_LEGACY       0x1005

#define VRNG_PCI_CAP_VENDOR      0x09
#define VRNG_PCI_CAP_COMMON      1
#define VRNG_PCI_CAP_NOTIFY      2
#define VRNG_PCI_CMD_INTX_DISABLE 0x0400u

/* virtio_pci_common_cfg offsets (VirtIO 1.2). */
#define VRNG_COMMON_DEV_FEAT_SEL 0x00
#define VRNG_COMMON_DEV_FEAT     0x04
#define VRNG_COMMON_DRV_FEAT_SEL 0x08
#define VRNG_COMMON_DRV_FEAT     0x0c
#define VRNG_COMMON_MSIX_CFG     0x10
#define VRNG_COMMON_NUM_QUEUES   0x12
#define VRNG_COMMON_STATUS       0x14
#define VRNG_COMMON_Q_SELECT     0x16
#define VRNG_COMMON_Q_SIZE       0x18
#define VRNG_COMMON_Q_MSIX       0x1a
#define VRNG_COMMON_Q_ENABLE     0x1c
#define VRNG_COMMON_Q_NOTIFY_OFF 0x1e
#define VRNG_COMMON_Q_DESC       0x20
#define VRNG_COMMON_Q_AVAIL      0x28
#define VRNG_COMMON_Q_USED       0x30

/* Legacy virtio PCI I/O register offsets relative to BAR0. */
#define VRNG_LEGACY_GUEST_FEAT   0x04
#define VRNG_LEGACY_QUEUE_PFN    0x08
#define VRNG_LEGACY_QUEUE_SIZE   0x0c
#define VRNG_LEGACY_QUEUE_SELECT 0x0e
#define VRNG_LEGACY_QUEUE_NOTIFY 0x10
#define VRNG_LEGACY_STATUS       0x12

#define VRNG_STATUS_ACKNOWLEDGE  0x01
#define VRNG_STATUS_DRIVER       0x02
#define VRNG_STATUS_DRIVER_OK    0x04
#define VRNG_STATUS_FEATURES_OK  0x08
#define VRNG_STATUS_NEEDS_RESET  0x40
#define VRNG_STATUS_FAILED       0x80

#define VRNG_DESC_F_WRITE        0x02
#define VRNG_AVAIL_F_NO_INTERRUPT 0x01

#define VRNG_BUF_SIZE            512
#define VRNG_TIMEOUT_MS          1000
#define VRNG_MAX_QUEUE_SIZE      1024
#define VRNG_MODERN_QUEUE_SIZE   8

enum vrng_transport {
    VRNG_TRANSPORT_NONE = 0,
    VRNG_TRANSPORT_MODERN = 1,
    VRNG_TRANSPORT_LEGACY = 2,
};

struct vring_desc {
    u64 addr;
    u32 len;
    u16 flags;
    u16 next;
} __attribute__((packed));

struct vring_avail {
    u16 flags;
    u16 idx;
    u16 ring[];
} __attribute__((packed));

struct vring_used_elem {
    u32 id;
    u32 len;
} __attribute__((packed));

struct vring_used {
    u16 flags;
    u16 idx;
    struct vring_used_elem ring[];
} __attribute__((packed));

_Static_assert(sizeof(struct vring_desc) == 16, "vring descriptor layout");
_Static_assert(sizeof(struct vring_used_elem) == 8, "vring used layout");

struct vrng_caps {
    bool have_common;
    bool have_notify;
    u8 common_bar;
    u8 notify_bar;
    u32 common_off;
    u32 common_len;
    u32 notify_off;
    u32 notify_len;
    u32 notify_mult;
};

struct vrng_device {
    bool present;
    bool ready;
    u8 transport;
    u8 pci_bus;
    u8 pci_slot;
    u8 pci_func;
    u16 pci_device;
    volatile u8 *common;
    volatile u8 *notify;
    u32 notify_len;
    u32 notify_mult;
    u32 notify_off;
    u16 ioport;
    u16 queue_size;
    u16 used_seen;
    struct vring_desc *desc;
    volatile struct vring_avail *avail;
    volatile struct vring_used *used;
    struct page *ring_pg;
    u32 ring_order;
    struct page *buf_pg;
    u8 *buf;
    u64 buf_phys;
    u16 buf_pos;
    u16 buf_len;
    bool pending;
    u32 bytes;
    u32 requests;
    u32 errors;
};

static struct vrng_device vrng;
static struct spinlock vrng_lock = SPINLOCK_INITIALIZER("virtio-rng");

static u8 vrng_r8(volatile u8 *base, u32 off)
{
    return base[off];
}

static u16 vrng_r16(volatile u8 *base, u32 off)
{
    return *(volatile u16 *)(base + off);
}

static u32 vrng_r32(volatile u8 *base, u32 off)
{
    return *(volatile u32 *)(base + off);
}

static void vrng_w8(volatile u8 *base, u32 off, u8 value)
{
    base[off] = value;
}

static void vrng_w16(volatile u8 *base, u32 off, u16 value)
{
    *(volatile u16 *)(base + off) = value;
}

static void vrng_w32(volatile u8 *base, u32 off, u32 value)
{
    *(volatile u32 *)(base + off) = value;
}

static void vrng_w64(volatile u8 *base, u32 off, u64 value)
{
    vrng_w32(base, off, (u32)value);
    vrng_w32(base, off + 4, (u32)(value >> 32));
}

static const char *vrng_transport_name(void)
{
    if (vrng.transport == VRNG_TRANSPORT_MODERN)
        return "modern";
    if (vrng.transport == VRNG_TRANSPORT_LEGACY)
        return "legacy";
    return "none";
}

/* Walk the PCI capability list for VirtIO modern common/notify caps. */
static int vrng_discover_modern(const struct pci_dev *pci,
                                struct vrng_caps *caps)
{
    u32 cap = pci_config_read8(pci->bus, pci->slot, pci->func, 0x34) & 0xfc;
    u64 visited = 0;

    memset(caps, 0, sizeof(*caps));
    for (u32 n = 0; cap && n < 48; n++) {
        u8 id;
        u8 next;
        u8 len;
        u8 type;
        u8 bar;
        u32 off;
        u32 bytes;

        if (cap < 0x40 || cap > 0xfc || (cap & 3u))
            return -EINVAL;
        if (visited & (1ull << (cap / 4)))
            return -EINVAL;
        visited |= 1ull << (cap / 4);
        id = pci_config_read8(pci->bus, pci->slot, pci->func, (u16)cap);
        next = pci_config_read8(pci->bus, pci->slot, pci->func,
                                (u16)(cap + 1));
        if (id == VRNG_PCI_CAP_VENDOR) {
            len = pci_config_read8(pci->bus, pci->slot, pci->func,
                                   (u16)(cap + 2));
            if (len < 16 || cap + len > 256)
                return -EINVAL;
            type = pci_config_read8(pci->bus, pci->slot, pci->func,
                                    (u16)(cap + 3));
            bar = pci_config_read8(pci->bus, pci->slot, pci->func,
                                   (u16)(cap + 4));
            off = pci_config_read32(pci->bus, pci->slot, pci->func,
                                    (u16)(cap + 8));
            bytes = pci_config_read32(pci->bus, pci->slot, pci->func,
                                      (u16)(cap + 12));
            if (type == VRNG_PCI_CAP_COMMON) {
                if (bytes < 56 || (off & 3u) || bytes > 0x1000000u ||
                    caps->have_common)
                    return -EINVAL;
                caps->have_common = true;
                caps->common_bar = bar;
                caps->common_off = off;
                caps->common_len = bytes;
            } else if (type == VRNG_PCI_CAP_NOTIFY) {
                if (len < 20 || bytes < 2 || (off & 3u) ||
                    bytes > 0x1000000u || caps->have_notify)
                    return -EINVAL;
                caps->have_notify = true;
                caps->notify_bar = bar;
                caps->notify_off = off;
                caps->notify_len = bytes;
                caps->notify_mult = pci_config_read32(pci->bus, pci->slot,
                                                      pci->func,
                                                      (u16)(cap + 16));
            }
        }
        cap = next;
    }
    if (cap || !caps->have_common || !caps->have_notify)
        return -ENODEV;
    return 0;
}

/* Map a validated memory BAR slice through the direct map. */
static volatile u8 *vrng_map_bar(const struct pci_dev *pci, u8 bar, u32 off,
                                 u32 bytes)
{
    u64 base;
    u64 total;

    if (bar >= 6 || pci_bar_is_io(pci, bar) || !bytes || off > 0x1000000u ||
        bytes > 0x1000000u)
        return NULL;
    base = pci_bar_base64(pci, bar);
    total = (u64)off + (u64)bytes;
    if (!base || total < (u64)off || base + total < base)
        return NULL;
    paging_map_mmio(base, total);
    return (volatile u8 *)__va(base) + off;
}

static int vrng_layout(u32 size, u64 *desc_bytes, u64 *avail_off,
                       u64 *used_off, u32 *order)
{
    u64 avail_bytes;
    u64 used_bytes;
    u64 total;
    u32 pages = 1;
    u32 ord = 0;

    if (!size || size > VRNG_MAX_QUEUE_SIZE || (size & (size - 1)) != 0)
        return -EINVAL;
    *desc_bytes = (u64)size * sizeof(struct vring_desc);
    avail_bytes = 6 + (u64)size * sizeof(u16);
    *avail_off = *desc_bytes;
    *used_off = ALIGN(*desc_bytes + avail_bytes, PAGE_SIZE);
    used_bytes = 6 + (u64)size * sizeof(struct vring_used_elem);
    total = *used_off + used_bytes;
    while ((u64)pages * PAGE_SIZE < total) {
        pages <<= 1;
        ord++;
    }
    if (ord > 10)
        return -EINVAL;
    *order = ord;
    return 0;
}

static int vrng_alloc_memory(u16 size, u32 order, u64 desc_bytes,
                             u64 used_off)
{
    u8 *base;
    void *buf;

    vrng.buf_pg = alloc_zeroed_page(MIGRATE_UNMOVABLE);
    if (!vrng.buf_pg)
        return -ENOMEM;
    buf = page_address(vrng.buf_pg);
    if (!buf)
        return -ENOMEM;
    vrng.buf = buf;
    vrng.buf_phys = __pa(vrng.buf);
    memset(vrng.buf, 0, VRNG_BUF_SIZE);

    vrng.ring_pg = alloc_pages(order, MIGRATE_UNMOVABLE);
    if (!vrng.ring_pg)
        return -ENOMEM;
    base = page_address(vrng.ring_pg);
    if (!base)
        return -ENOMEM;
    memset(base, 0, (usize)(1u << order) * PAGE_SIZE);
    vrng.desc = (struct vring_desc *)base;
    vrng.avail = (volatile struct vring_avail *)(base + desc_bytes);
    vrng.used = (volatile struct vring_used *)(base + used_off);
    vrng.queue_size = size;
    vrng.used_seen = 0;
    vrng.avail->flags = VRNG_AVAIL_F_NO_INTERRUPT;
    vrng.desc[0].addr = vrng.buf_phys;
    vrng.desc[0].len = VRNG_BUF_SIZE;
    vrng.desc[0].flags = VRNG_DESC_F_WRITE;
    vrng.desc[0].next = 0;
    vrng.buf_pos = 0;
    vrng.buf_len = 0;
    return 0;
}

static void vrng_disable(void)
{
    if (vrng.transport == VRNG_TRANSPORT_MODERN && vrng.common)
        vrng_w8(vrng.common, VRNG_COMMON_STATUS, 0);
    else if (vrng.transport == VRNG_TRANSPORT_LEGACY && vrng.ioport)
        outb((u16)(vrng.ioport + VRNG_LEGACY_STATUS), 0);
    vrng.ready = false;
}

static void vrng_notify(void)
{
    if (vrng.transport == VRNG_TRANSPORT_MODERN)
        vrng_w16(vrng.notify, vrng.notify_off, 0);
    else
        outw((u16)(vrng.ioport + VRNG_LEGACY_QUEUE_NOTIFY), 0);
}

static void vrng_post(void)
{
    u16 idx;

    memset(vrng.buf, 0, VRNG_BUF_SIZE);
    vrng.buf_pos = 0;
    vrng.buf_len = 0;
    idx = vrng.avail->idx;
    vrng.avail->ring[idx % vrng.queue_size] = 0;
    __sync_synchronize();
    vrng.avail->idx = (u16)(idx + 1);
    __sync_synchronize();
    vrng.pending = true;
    vrng_notify();
}

static int vrng_wait(u32 timeout_ms)
{
    u64 start = time_uptime_ms();

    for (;;) {
        u16 idx;

        __sync_synchronize();
        idx = vrng.used->idx;
        if (idx != vrng.used_seen) {
            u16 slot = (u16)(vrng.used_seen % vrng.queue_size);
            volatile struct vring_used_elem *e = &vrng.used->ring[slot];
            u32 id = e->id;
            u32 len = e->len;

            if ((u16)(idx - vrng.used_seen) != 1 || id != 0 || len == 0 ||
                len > VRNG_BUF_SIZE) {
                vrng.errors++;
                vrng.pending = false;
                vrng.ready = false;
                vrng_disable();
                return -EIO;
            }
            vrng.used_seen = (u16)(vrng.used_seen + 1);
            vrng.pending = false;
            vrng.buf_len = (u16)len;
            vrng.buf_pos = 0;
            vrng.bytes += len;
            vrng.requests++;
            __sync_synchronize();
            return 0;
        }
        if (time_uptime_ms() - start >= (u64)timeout_ms) {
            vrng.errors++;
            return -ETIMEDOUT;
        }
        cpu_relax();
    }
}

/* Configure modern PCI transport and return NULL or an error label. */
static const char *vrng_setup_modern(struct pci_dev *pci,
                                     const struct vrng_caps *caps)
{
    volatile u8 *common;
    volatile u8 *notify;
    u16 num_queues;
    u16 max_size;
    u16 qsize;
    u16 qoff;
    u16 cmd;
    u64 desc_bytes;
    u64 avail_off;
    u64 used_off;
    u64 ring_phys;
    u64 bytes;
    u32 order;
    u8 status;

    common = vrng_map_bar(pci, caps->common_bar, caps->common_off,
                          caps->common_len);
    if (!common)
        return "common-mmio";
    notify = vrng_map_bar(pci, caps->notify_bar, caps->notify_off,
                          caps->notify_len);
    if (!notify)
        return "notify-mmio";
    vrng.common = common;
    vrng.notify = notify;
    vrng.notify_len = caps->notify_len;
    vrng.notify_mult = caps->notify_mult;
    vrng.transport = VRNG_TRANSPORT_MODERN;

    cmd = pci_config_read16(pci->bus, pci->slot, pci->func, 0x04);
    cmd = (u16)(cmd | PCI_CMD_BUS_MASTER | PCI_CMD_MEMORY |
                VRNG_PCI_CMD_INTX_DISABLE);
    pci_config_write16(pci->bus, pci->slot, pci->func, 0x04, cmd);

    vrng_w8(common, VRNG_COMMON_STATUS, 0);
    for (int i = 0; i < 1000; i++) {
        if (vrng_r8(common, VRNG_COMMON_STATUS) == 0)
            break;
        io_wait();
    }
    if (vrng_r8(common, VRNG_COMMON_STATUS) != 0)
        return "reset-timeout";

    vrng_w8(common, VRNG_COMMON_STATUS, VRNG_STATUS_ACKNOWLEDGE);
    vrng_w8(common, VRNG_COMMON_STATUS,
            VRNG_STATUS_ACKNOWLEDGE | VRNG_STATUS_DRIVER);
    vrng_w32(common, VRNG_COMMON_DEV_FEAT_SEL, 0);
    (void)vrng_r32(common, VRNG_COMMON_DEV_FEAT);
    vrng_w32(common, VRNG_COMMON_DEV_FEAT_SEL, 1);
    if (!(vrng_r32(common, VRNG_COMMON_DEV_FEAT) & 1u))
        return "version1";
    vrng_w32(common, VRNG_COMMON_DRV_FEAT_SEL, 0);
    vrng_w32(common, VRNG_COMMON_DRV_FEAT, 0);
    vrng_w32(common, VRNG_COMMON_DRV_FEAT_SEL, 1);
    vrng_w32(common, VRNG_COMMON_DRV_FEAT, 1);
    vrng_w8(common, VRNG_COMMON_STATUS,
            VRNG_STATUS_ACKNOWLEDGE | VRNG_STATUS_DRIVER |
                VRNG_STATUS_FEATURES_OK);
    if (!(vrng_r8(common, VRNG_COMMON_STATUS) & VRNG_STATUS_FEATURES_OK))
        return "features-ok";

    vrng_w16(common, VRNG_COMMON_MSIX_CFG, 0xffff);
    num_queues = vrng_r16(common, VRNG_COMMON_NUM_QUEUES);
    if (num_queues < 1)
        return "no-queues";
    vrng_w16(common, VRNG_COMMON_Q_SELECT, 0);
    max_size = vrng_r16(common, VRNG_COMMON_Q_SIZE);
    if (!max_size || (max_size & (max_size - 1)) != 0 ||
        max_size > VRNG_MAX_QUEUE_SIZE)
        return "queue-size";
    if (vrng_r16(common, VRNG_COMMON_Q_ENABLE) != 0)
        return "queue-enabled";
    qsize = max_size > VRNG_MODERN_QUEUE_SIZE ? VRNG_MODERN_QUEUE_SIZE
                                              : max_size;
    if (vrng_layout(qsize, &desc_bytes, &avail_off, &used_off, &order) != 0)
        return "queue-layout";
    qoff = vrng_r16(common, VRNG_COMMON_Q_NOTIFY_OFF);
    bytes = (u64)qoff * (u64)vrng.notify_mult;
    if (bytes + 2 > (u64)vrng.notify_len || (bytes & 1) != 0)
        return "notify-offset";
    vrng.notify_off = (u32)bytes;
    if (vrng_alloc_memory(qsize, order, desc_bytes, used_off) != 0)
        return "queue-alloc";

    ring_phys = __pa(vrng.desc);
    vrng_w16(common, VRNG_COMMON_Q_SIZE, qsize);
    vrng_w16(common, VRNG_COMMON_Q_MSIX, 0xffff);
    vrng_w64(common, VRNG_COMMON_Q_DESC, ring_phys);
    vrng_w64(common, VRNG_COMMON_Q_AVAIL, ring_phys + avail_off);
    vrng_w64(common, VRNG_COMMON_Q_USED, ring_phys + used_off);
    __sync_synchronize();
    vrng_w16(common, VRNG_COMMON_Q_ENABLE, 1);
    vrng_w8(common, VRNG_COMMON_STATUS,
            VRNG_STATUS_ACKNOWLEDGE | VRNG_STATUS_DRIVER |
                VRNG_STATUS_FEATURES_OK | VRNG_STATUS_DRIVER_OK);
    status = vrng_r8(common, VRNG_COMMON_STATUS);
    if ((status & (VRNG_STATUS_DRIVER_OK | VRNG_STATUS_NEEDS_RESET |
                   VRNG_STATUS_FAILED)) != VRNG_STATUS_DRIVER_OK)
        return "driver-ok";
    return NULL;
}

/* Configure the legacy I/O port transport at BAR0. */
static const char *vrng_setup_legacy(struct pci_dev *pci)
{
    u32 base = pci_bar_base(pci, 0);
    u16 port;
    u16 size;
    u16 cmd;
    u64 desc_bytes;
    u64 avail_off;
    u64 used_off;
    u64 ring_phys;
    u32 order;
    u8 status;

    if (!pci_bar_is_io(pci, 0))
        return "legacy-bar";
    if (base == 0) {
        u32 bar_size = pci_bar_size(pci, 0);
        u32 try_base = 0xD000;

        if (bar_size == 0)
            bar_size = 0x100;
        if (bar_size > 0x1000)
            return "legacy-bar-size";
        for (int n = 0; n < 32; n++) {
            if (!pci_bar_in_use((u16)try_base, bar_size))
                break;
            try_base += 0x100;
        }
        if (try_base > 0xff00)
            return "legacy-bar-assign";
        if (pci_assign_io_bar(pci, 0, (u16)try_base) != 0)
            return "legacy-bar-assign";
        base = pci_bar_base(pci, 0);
    }
    if (base == 0 || base > 0xffe0 || base > 0xffff - 0x14)
        return "legacy-bar";
    port = (u16)base;
    vrng.ioport = port;
    vrng.transport = VRNG_TRANSPORT_LEGACY;

    cmd = pci_config_read16(pci->bus, pci->slot, pci->func, 0x04);
    cmd = (u16)(cmd | PCI_CMD_BUS_MASTER | PCI_CMD_IO |
                VRNG_PCI_CMD_INTX_DISABLE);
    pci_config_write16(pci->bus, pci->slot, pci->func, 0x04, cmd);

    outb((u16)(port + VRNG_LEGACY_STATUS), 0);
    for (int i = 0; i < 1000; i++) {
        if (inb((u16)(port + VRNG_LEGACY_STATUS)) == 0)
            break;
        io_wait();
    }
    if (inb((u16)(port + VRNG_LEGACY_STATUS)) != 0)
        return "reset-timeout";
    outb((u16)(port + VRNG_LEGACY_STATUS), VRNG_STATUS_ACKNOWLEDGE);
    outb((u16)(port + VRNG_LEGACY_STATUS),
         VRNG_STATUS_ACKNOWLEDGE | VRNG_STATUS_DRIVER);
    outl((u16)(port + VRNG_LEGACY_GUEST_FEAT), 0);

    outw((u16)(port + VRNG_LEGACY_QUEUE_SELECT), 0);
    size = inw((u16)(port + VRNG_LEGACY_QUEUE_SIZE));
    if (vrng_layout(size, &desc_bytes, &avail_off, &used_off, &order) != 0)
        return "queue-size";
    if (vrng_alloc_memory(size, order, desc_bytes, used_off) != 0)
        return "queue-alloc";
    ring_phys = __pa(vrng.desc);
    if (ring_phys >> 32)
        return "queue-address";
    outl((u16)(port + VRNG_LEGACY_QUEUE_PFN), (u32)(ring_phys >> 12));
    outb((u16)(port + VRNG_LEGACY_STATUS),
         VRNG_STATUS_ACKNOWLEDGE | VRNG_STATUS_DRIVER |
             VRNG_STATUS_DRIVER_OK);
    status = inb((u16)(port + VRNG_LEGACY_STATUS));
    if (!(status & VRNG_STATUS_DRIVER_OK) || (status & VRNG_STATUS_FAILED))
        return "driver-ok";
    return NULL;
}

static const char *vrng_setup(struct pci_dev *pci)
{
    struct vrng_caps caps;
    const char *err;
    int rc;

    if (vrng_discover_modern(pci, &caps) == 0) {
        err = vrng_setup_modern(pci, &caps);
        if (err)
            return err;
    } else if (pci->device == VRNG_DEVICE_LEGACY) {
        err = vrng_setup_legacy(pci);
        if (err)
            return err;
    } else {
        return "modern-caps";
    }

    vrng_post();
    rc = vrng_wait(VRNG_TIMEOUT_MS);
    if (rc != 0) {
        vrng_disable();
        return rc == -ETIMEDOUT ? "request-timeout" : "request-invalid";
    }
    vrng.ready = true;
    return NULL;
}

int virtio_rng_init(void)
{
    u32 total = pci_device_count();

    if (vrng.ready)
        return 0;
    memset(&vrng, 0, sizeof(vrng));
    for (u32 i = 0; i < total; i++) {
        const struct pci_dev *d = pci_device_get(i);
        struct pci_dev pci;
        const char *err;

        if (!d || d->vendor != VRNG_VENDOR ||
            (d->device != VRNG_DEVICE_MODERN &&
             d->device != VRNG_DEVICE_LEGACY))
            continue;
        vrng.present = true;
        vrng.pci_device = d->device;
        vrng.pci_bus = d->bus;
        vrng.pci_slot = d->slot;
        vrng.pci_func = d->func;
        pci = *d;
        err = vrng_setup(&pci);
        if (!err) {
            pr_info("[rng] virtio-rng ready bytes=%u requests=%u transport=%s "
                    "device=%04x pci=%02x:%02x.%u\n",
                    (unsigned)vrng.bytes, (unsigned)vrng.requests,
                    vrng_transport_name(), (unsigned)vrng.pci_device,
                    (unsigned)vrng.pci_bus, (unsigned)vrng.pci_slot,
                    (unsigned)vrng.pci_func);
            return 0;
        }
        vrng_disable();
        vrng.ready = false;
        pr_err("[rng] virtio-rng fail: %s\n", err);
        return -EIO;
    }
    pr_info("[rng] virtio-rng not present\n");
    return -ENODEV;
}

static int vrng_collect_locked(void)
{
    if (!vrng.ready)
        return -ENODEV;
    if (!vrng.pending)
        vrng_post();
    return vrng_wait(VRNG_TIMEOUT_MS);
}

/*
 * Copy up to VRNG_BUF_SIZE hardware entropy bytes into buf.
 * Returns the number of bytes copied (== len) on success, or -errno.
 */
int virtio_rng_bytes(void *buf, unsigned len)
{
    u8 *out = buf;
    unsigned done = 0;
    u64 flags;
    int rc = 0;

    if (!out)
        return -EINVAL;
    if (!len)
        return 0;
    if (len > VRNG_BUF_SIZE)
        return -EINVAL;
    flags = spin_lock_irqsave(&vrng_lock);
    if (!vrng.ready) {
        spin_unlock_irqrestore(&vrng_lock, flags);
        return -ENODEV;
    }
    while (done < len) {
        unsigned n;

        if (vrng.buf_pos >= vrng.buf_len) {
            rc = vrng_collect_locked();
            if (rc != 0) {
                memset(out, 0, len);
                spin_unlock_irqrestore(&vrng_lock, flags);
                return rc;
            }
        }
        n = (unsigned)(vrng.buf_len - vrng.buf_pos);
        if (n > len - done)
            n = len - done;
        memcpy(out + done, vrng.buf + vrng.buf_pos, n);
        memset(vrng.buf + vrng.buf_pos, 0, n);
        vrng.buf_pos = (u16)(vrng.buf_pos + n);
        done += n;
    }
    spin_unlock_irqrestore(&vrng_lock, flags);
    return (int)done;
}

usize virtio_rng_proc_dump(char *buf, usize cap)
{
    unsigned present;
    unsigned ready;
    unsigned bytes;
    unsigned requests;
    unsigned errors;
    unsigned device;
    unsigned bus;
    unsigned slot;
    unsigned func;
    const char *transport;
    u64 flags;
    int n;

    if (!buf || !cap)
        return 0;
    flags = spin_lock_irqsave(&vrng_lock);
    present = vrng.present ? 1u : 0u;
    ready = vrng.ready ? 1u : 0u;
    bytes = vrng.bytes;
    requests = vrng.requests;
    errors = vrng.errors;
    device = vrng.pci_device;
    bus = vrng.pci_bus;
    slot = vrng.pci_slot;
    func = vrng.pci_func;
    transport = vrng_transport_name();
    spin_unlock_irqrestore(&vrng_lock, flags);
    n = snprintf(buf, cap,
                 "virtio=%u ready=%u bytes=%u requests=%u errors=%u "
                 "transport=%s device=%04x pci=%02x:%02x.%u\n",
                 present, ready, bytes, requests, errors, transport, device,
                 bus, slot, func);
    return n > 0 ? (usize)n : 0;
}
