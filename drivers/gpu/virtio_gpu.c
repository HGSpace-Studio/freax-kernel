/* SPDX-License-Identifier: Apache-2.0 */
/*
 * FREAX GPU VirtIO GPU modern PCI control-plane probe.
 *
 * Implements the bounded modern PCI virtio transport, VIRTIO_F_VERSION_1
 * negotiation, capability discovery for common/notify/device config, control
 * virtqueue 0 setup in DMA memory and VIRTIO_GPU_CMD_GET_DISPLAY_INFO.
 * Full VirGL/virtio backend sources live in drivers/gpu/freax-gpu/.
 */
#include "gpu_internal.h"

#include <freax/pci.h>
#include <freax/printk.h>
#include <freax/string.h>
#include <freax/mm.h>
#include <freax/time.h>
#include <freax/spinlock.h>
#include <freax/errno.h>
#include <asm/io.h>
#include <asm/pgtable.h>

#define VGPU_VENDOR          0x1af4
#define VGPU_DEVICE_MODERN   0x1050
#define VGPU_DEVICE_LEGACY   0x1010

#define PCI_CAP_ID_VENDOR    0x09
#define VIRTIO_PCI_CAP_COMMON 1
#define VIRTIO_PCI_CAP_NOTIFY 2
#define VIRTIO_PCI_CAP_DEVICE 4

/* virtio_pci_common_cfg offsets (VirtIO 1.2). */
#define VGPU_COMMON_DEV_FEAT_SEL 0x00
#define VGPU_COMMON_DEV_FEAT     0x04
#define VGPU_COMMON_DRV_FEAT_SEL 0x08
#define VGPU_COMMON_DRV_FEAT     0x0c
#define VGPU_COMMON_MSIX_CFG     0x10
#define VGPU_COMMON_NUM_QUEUES   0x12
#define VGPU_COMMON_STATUS       0x14
#define VGPU_COMMON_Q_SELECT     0x16
#define VGPU_COMMON_Q_SIZE       0x18
#define VGPU_COMMON_Q_MSIX       0x1a
#define VGPU_COMMON_Q_ENABLE     0x1c
#define VGPU_COMMON_Q_NOTIFY_OFF 0x1e
#define VGPU_COMMON_Q_DESC       0x20
#define VGPU_COMMON_Q_AVAIL      0x28
#define VGPU_COMMON_Q_USED       0x30

#define VIRTIO_STATUS_ACKNOWLEDGE 0x01
#define VIRTIO_STATUS_DRIVER      0x02
#define VIRTIO_STATUS_DRIVER_OK   0x04
#define VIRTIO_STATUS_FEATURES_OK 0x08
#define VIRTIO_STATUS_NEEDS_RESET 0x40
#define VIRTIO_STATUS_FAILED      0x80

#define VIRTQ_DESC_F_NEXT         0x01
#define VIRTQ_DESC_F_WRITE        0x02
#define VRING_AVAIL_F_NO_INTERRUPT 0x01

#define VGPU_CMD_GET_DISPLAY_INFO 0x0100
#define VGPU_RESP_OK_DISPLAY_INFO 0x1101
#define VGPU_MAX_SCANOUTS         16
#define VGPU_RESP_OFFSET          64
#define VGPU_QUEUE_MAX_SIZE       64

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

struct virtio_gpu_ctrl_hdr {
    u32 type;
    u32 flags;
    u64 fence_id;
    u32 ctx_id;
    u32 padding;
} __attribute__((packed));

struct virtio_gpu_rect {
    u32 x;
    u32 y;
    u32 width;
    u32 height;
} __attribute__((packed));

struct virtio_gpu_display_one {
    struct virtio_gpu_rect r;
    u32 enabled;
    u32 flags;
} __attribute__((packed));

struct virtio_gpu_resp_display_info {
    struct virtio_gpu_ctrl_hdr hdr;
    struct virtio_gpu_display_one pmodes[VGPU_MAX_SCANOUTS];
} __attribute__((packed));

_Static_assert(sizeof(struct vring_desc) == 16, "vring descriptor layout");
_Static_assert(sizeof(struct vring_used_elem) == 8, "vring used layout");
_Static_assert(sizeof(struct virtio_gpu_ctrl_hdr) == 24, "virtio gpu header");
_Static_assert(sizeof(struct virtio_gpu_resp_display_info) == 408,
               "virtio gpu display info layout");

struct vgpu_caps {
    u8 common_bar;
    u8 notify_bar;
    u8 device_bar;
    u32 common_off;
    u32 common_len;
    u32 notify_off;
    u32 notify_len;
    u32 notify_mult;
    u32 device_off;
    u32 device_len;
    bool have_common;
    bool have_notify;
    bool have_device;
};

static u8 vg_r8(volatile u8 *base, u32 off)
{
    return base[off];
}

static u16 vg_r16(volatile u8 *base, u32 off)
{
    return *(volatile u16 *)(base + off);
}

static u32 vg_r32(volatile u8 *base, u32 off)
{
    return *(volatile u32 *)(base + off);
}

static void vg_w8(volatile u8 *base, u32 off, u8 value)
{
    base[off] = value;
}

static void vg_w16(volatile u8 *base, u32 off, u16 value)
{
    *(volatile u16 *)(base + off) = value;
}

static void vg_w32(volatile u8 *base, u32 off, u32 value)
{
    *(volatile u32 *)(base + off) = value;
}

static void vg_w64(volatile u8 *base, u32 off, u64 value)
{
    vg_w32(base, off, (u32)value);
    vg_w32(base, off + 4, (u32)(value >> 32));
}

static int vgpu_fail(struct gpu_device *gpu, const char *status,
                     const char *error)
{
    gpu->status = status;
    gpu->error = error;
    pr_err("[gpu] virtio-gpu probe status=%s error=%s\n", status, error);
    return -EIO;
}

/* Walk the PCI capability list for vendor-specific VirtIO modern caps. */
static int vgpu_discover(const struct pci_dev *pci, struct vgpu_caps *caps)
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
        if (id == PCI_CAP_ID_VENDOR) {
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
            if (type == VIRTIO_PCI_CAP_COMMON) {
                if (bytes < 56 || (off & 3u) || bytes > 0x1000000u ||
                    caps->have_common)
                    return -EINVAL;
                caps->have_common = true;
                caps->common_bar = bar;
                caps->common_off = off;
                caps->common_len = bytes;
            } else if (type == VIRTIO_PCI_CAP_NOTIFY) {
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
            } else if (type == VIRTIO_PCI_CAP_DEVICE) {
                if (bytes < 16 || (off & 3u) || bytes > 0x1000000u ||
                    caps->have_device)
                    return -EINVAL;
                caps->have_device = true;
                caps->device_bar = bar;
                caps->device_off = off;
                caps->device_len = bytes;
            }
        }
        cap = next;
    }
    if (cap || !caps->have_common || !caps->have_notify)
        return -ENODEV;
    return 0;
}

/* Map a validated memory BAR slice through the direct map. */
static volatile u8 *vgpu_map_bar(const struct pci_dev *pci, u8 bar, u32 off,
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

int gpu_virtio_probe(struct gpu_device *gpu)
{
    const struct pci_dev *pci = &gpu->pci;
    struct vgpu_caps caps;
    volatile u8 *common;
    volatile u8 *notify;
    volatile u8 *devcfg = NULL;
    u32 notify_len;
    u32 notify_mult;
    u32 notify_off_bytes = 0;
    u16 ucmd;
    u16 num_queues;
    u16 max_size;
    u16 size = 2;
    u32 scanout_count = VGPU_MAX_SCANOUTS;
    u64 desc_bytes;
    u64 avail_bytes;
    u64 used_off;
    u64 used_bytes;
    u64 total;
    struct page *ring_pg;
    u8 *ring;
    u64 ring_phys;
    struct vring_desc *desc;
    volatile struct vring_avail *avail;
    volatile struct vring_used *used;
    struct page *dma_pg;
    u8 *dma;
    u64 dma_phys;
    struct virtio_gpu_ctrl_hdr *req;
    struct virtio_gpu_resp_display_info *resp;
    u32 rtype;
    u32 rflags;
    u64 rfence;
    u32 width0 = 0;
    u32 height0 = 0;
    u32 enabled0 = 0;
    u32 active = 0;

    if (pci->vendor != VGPU_VENDOR ||
        (pci->device != VGPU_DEVICE_MODERN &&
         pci->device != VGPU_DEVICE_LEGACY))
        return vgpu_fail(gpu, "probe-failed", "virtio-gpu-id");
    if (vgpu_discover(pci, &caps) != 0)
        return vgpu_fail(gpu, "probe-failed", "virtio-modern-caps");
    common = vgpu_map_bar(pci, caps.common_bar, caps.common_off,
                          caps.common_len);
    if (!common)
        return vgpu_fail(gpu, "probe-failed", "virtio-common-mmio");
    notify = vgpu_map_bar(pci, caps.notify_bar, caps.notify_off,
                          caps.notify_len);
    if (!notify)
        return vgpu_fail(gpu, "probe-failed", "virtio-notify-mmio");
    notify_len = caps.notify_len;
    notify_mult = caps.notify_mult;
    if (caps.have_device)
        devcfg = vgpu_map_bar(pci, caps.device_bar, caps.device_off,
                              caps.device_len);

    pci_enable(&gpu->pci);
    ucmd = pci_config_read16(pci->bus, pci->slot, pci->func, 0x04);
    pci_config_write16(pci->bus, pci->slot, pci->func, 0x04,
                       (u16)(ucmd | PCI_CMD_IRQ));

    vg_w8(common, VGPU_COMMON_STATUS, 0);
    for (int i = 0; i < 1000; i++) {
        if (vg_r8(common, VGPU_COMMON_STATUS) == 0)
            break;
        io_wait();
    }
    if (vg_r8(common, VGPU_COMMON_STATUS) != 0)
        return vgpu_fail(gpu, "probe-failed", "virtio-reset-timeout");

    vg_w8(common, VGPU_COMMON_STATUS, VIRTIO_STATUS_ACKNOWLEDGE);
    vg_w8(common, VGPU_COMMON_STATUS,
          VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER);
    vg_w32(common, VGPU_COMMON_DEV_FEAT_SEL, 0);
    (void)vg_r32(common, VGPU_COMMON_DEV_FEAT);
    vg_w32(common, VGPU_COMMON_DEV_FEAT_SEL, 1);
    if (!(vg_r32(common, VGPU_COMMON_DEV_FEAT) & 1u))
        return vgpu_fail(gpu, "probe-failed", "virtio-version1");
    vg_w32(common, VGPU_COMMON_DRV_FEAT_SEL, 0);
    vg_w32(common, VGPU_COMMON_DRV_FEAT, 0);
    vg_w32(common, VGPU_COMMON_DRV_FEAT_SEL, 1);
    vg_w32(common, VGPU_COMMON_DRV_FEAT, 1);
    vg_w8(common, VGPU_COMMON_STATUS,
          VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER |
              VIRTIO_STATUS_FEATURES_OK);
    if (!(vg_r8(common, VGPU_COMMON_STATUS) & VIRTIO_STATUS_FEATURES_OK))
        return vgpu_fail(gpu, "probe-failed", "virtio-features");

    vg_w16(common, VGPU_COMMON_MSIX_CFG, 0xffff);
    num_queues = vg_r16(common, VGPU_COMMON_NUM_QUEUES);
    if (num_queues < 1)
        return vgpu_fail(gpu, "no-queue", "virtio-no-queues");
    vg_w16(common, VGPU_COMMON_Q_SELECT, 0);
    max_size = vg_r16(common, VGPU_COMMON_Q_SIZE);
    if (max_size < 2 || (max_size & (max_size - 1)) != 0)
        return vgpu_fail(gpu, "no-queue", "virtio-queue-size");
    if (vg_r16(common, VGPU_COMMON_Q_ENABLE) != 0)
        return vgpu_fail(gpu, "no-queue", "virtio-queue-enabled");
    while ((u32)size * 2 <= max_size && (u32)size * 2 <= VGPU_QUEUE_MAX_SIZE)
        size = (u16)(size * 2);
    desc_bytes = (u64)size * sizeof(struct vring_desc);
    avail_bytes = 6 + (u64)size * sizeof(u16);
    used_off = (desc_bytes + avail_bytes + 4095ull) & ~4095ull;
    used_bytes = 6 + (u64)size * sizeof(struct vring_used_elem);
    total = used_off + used_bytes;
    if (total > 4 * 4096)
        return vgpu_fail(gpu, "no-queue", "virtio-queue-large");
    ring_pg = alloc_pages(2, MIGRATE_UNMOVABLE);
    if (!ring_pg)
        return vgpu_fail(gpu, "no-queue", "virtio-queue-alloc");
    ring = page_address(ring_pg);
    if (!ring)
        return vgpu_fail(gpu, "no-queue", "virtio-queue-addr");
    memset(ring, 0, 4 * 4096);
    ring_phys = __pa(ring);
    desc = (struct vring_desc *)ring;
    avail = (volatile struct vring_avail *)(ring + desc_bytes);
    used = (volatile struct vring_used *)(ring + used_off);

    vg_w16(common, VGPU_COMMON_Q_SIZE, size);
    vg_w16(common, VGPU_COMMON_Q_MSIX, 0xffff);
    vg_w64(common, VGPU_COMMON_Q_DESC, ring_phys);
    vg_w64(common, VGPU_COMMON_Q_AVAIL, ring_phys + desc_bytes);
    vg_w64(common, VGPU_COMMON_Q_USED, ring_phys + used_off);
    __sync_synchronize();
    vg_w16(common, VGPU_COMMON_Q_ENABLE, 1);
    {
        u16 qoff = vg_r16(common, VGPU_COMMON_Q_NOTIFY_OFF);
        u64 bytes = (u64)qoff * (u64)notify_mult;

        if (bytes > notify_len || bytes + 2 > notify_len ||
            (bytes & 1) != 0)
            return vgpu_fail(gpu, "no-queue", "virtio-notify-offset");
        notify_off_bytes = (u32)bytes;
    }

    vg_w8(common, VGPU_COMMON_STATUS,
          VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER |
              VIRTIO_STATUS_FEATURES_OK | VIRTIO_STATUS_DRIVER_OK);
    {
        u8 st = vg_r8(common, VGPU_COMMON_STATUS);

        if ((st & (VIRTIO_STATUS_DRIVER_OK | VIRTIO_STATUS_NEEDS_RESET |
                   VIRTIO_STATUS_FAILED)) != VIRTIO_STATUS_DRIVER_OK)
            return vgpu_fail(gpu, "probe-failed", "virtio-driver-ok");
    }

    dma_pg = alloc_zeroed_page(MIGRATE_UNMOVABLE);
    if (!dma_pg)
        return vgpu_fail(gpu, "probe-failed", "virtio-dma-alloc");
    dma = page_address(dma_pg);
    if (!dma)
        return vgpu_fail(gpu, "probe-failed", "virtio-dma-addr");
    dma_phys = __pa(dma);
    req = (struct virtio_gpu_ctrl_hdr *)dma;
    resp = (struct virtio_gpu_resp_display_info *)(dma + VGPU_RESP_OFFSET);
    memset(dma, 0, 4096);
    req->type = VGPU_CMD_GET_DISPLAY_INFO;
    req->flags = 1; /* VIRTIO_GPU_FLAG_FENCE */
    req->fence_id = 1;
    req->ctx_id = 0;
    req->padding = 0;
    desc[0].addr = dma_phys;
    desc[0].len = sizeof(struct virtio_gpu_ctrl_hdr);
    desc[0].flags = VIRTQ_DESC_F_NEXT;
    desc[0].next = 1;
    desc[1].addr = dma_phys + VGPU_RESP_OFFSET;
    desc[1].len = sizeof(struct virtio_gpu_resp_display_info);
    desc[1].flags = VIRTQ_DESC_F_WRITE;
    desc[1].next = 0;
    avail->flags = VRING_AVAIL_F_NO_INTERRUPT;
    avail->ring[0] = 0;
    __sync_synchronize();
    avail->idx = 1;
    __sync_synchronize();
    vg_w16(notify, notify_off_bytes, 0);

    {
        u64 start = time_uptime_ms();

        while (used->idx == 0) {
            if (time_uptime_ms() - start >= 1000)
                break;
            cpu_relax();
        }
    }
    if (used->idx == 0)
        return vgpu_fail(gpu, "probe-failed", "virtio-display-timeout");
    if (used->ring[0].id != 0)
        return vgpu_fail(gpu, "probe-failed", "virtio-used-id");

    __sync_synchronize();
    {
        volatile struct virtio_gpu_ctrl_hdr *rh =
            (volatile struct virtio_gpu_ctrl_hdr *)&resp->hdr;
        volatile struct virtio_gpu_display_one *pm =
            (volatile struct virtio_gpu_display_one *)resp->pmodes;

        rtype = rh->type;
        rflags = rh->flags;
        rfence = rh->fence_id;
        if (rtype != VGPU_RESP_OK_DISPLAY_INFO)
            return vgpu_fail(gpu, "probe-failed",
                             "virtio-display-reply");
        if ((rflags & 1u) && rfence != 1ull)
            return vgpu_fail(gpu, "probe-failed",
                             "virtio-display-fence");
        if (devcfg && caps.device_len >= 12) {
            u32 n = vg_r32(devcfg, 8);

            if (n >= 1 && n <= VGPU_MAX_SCANOUTS)
                scanout_count = n;
        }
        for (u32 i = 0; i < scanout_count; i++) {
            u32 w = pm[i].r.width;
            u32 h = pm[i].r.height;
            u32 en = pm[i].enabled ? 1u : 0u;

            if (en)
                active++;
            if (i == 0) {
                width0 = w;
                height0 = h;
                enabled0 = en;
            }
        }
    }
    gpu->display_width = width0;
    gpu->display_height = height0;
    gpu->display_enabled = enabled0;
    gpu->scanouts = active;
    gpu->has_display = true;
    gpu->status = "ready";
    gpu->error = NULL;
    pr_info("[gpu] virtio-gpu display0=%ux%u enabled=%u\n",
            (unsigned)width0, (unsigned)height0, (unsigned)enabled0);
    return 0;
}
