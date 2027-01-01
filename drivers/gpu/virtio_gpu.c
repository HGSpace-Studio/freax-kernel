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
#include <asm/console.h>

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
#define VGPU_CMD_RESOURCE_CREATE_2D 0x0101
#define VGPU_CMD_RESOURCE_UNREF 0x0102
#define VGPU_CMD_SET_SCANOUT 0x0103
#define VGPU_CMD_RESOURCE_FLUSH 0x0104
#define VGPU_CMD_TRANSFER_TO_HOST_2D 0x0105
#define VGPU_CMD_RESOURCE_ATTACH_BACKING 0x0106
#define VGPU_RESP_OK_NODATA 0x1100
#define VGPU_FB_RESOURCE_ID 1
#define VGPU_FB_FORMAT 2u /* B8G8R8X8_UNORM */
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
struct virtio_gpu_mem_entry {
    u64 address;
    u32 length;
    u32 padding;
} __attribute__((packed));

struct virtio_gpu_resource_create_2d {
    struct virtio_gpu_ctrl_hdr hdr;
    u32 resource_id;
    u32 format;
    u32 width;
    u32 height;
} __attribute__((packed));

struct virtio_gpu_resource_attach_backing {
    struct virtio_gpu_ctrl_hdr hdr;
    u32 resource_id;
    u32 nr_entries;
    struct virtio_gpu_mem_entry entry;
} __attribute__((packed));

struct virtio_gpu_set_scanout {
    struct virtio_gpu_ctrl_hdr hdr;
    struct virtio_gpu_rect r;
    u32 scanout_id;
    u32 resource_id;
} __attribute__((packed));

struct virtio_gpu_resource_flush {
    struct virtio_gpu_ctrl_hdr hdr;
    struct virtio_gpu_rect r;
    u32 resource_id;
    u32 padding;
} __attribute__((packed));

struct virtio_gpu_transfer_to_host_2d {
    struct virtio_gpu_ctrl_hdr hdr;
    struct virtio_gpu_rect r;
    u64 offset;
    u32 resource_id;
    u32 padding;
} __attribute__((packed));

_Static_assert(sizeof(struct virtio_gpu_resource_create_2d) == 40,
               "virtio gpu create 2d layout");
_Static_assert(sizeof(struct virtio_gpu_resource_attach_backing) == 48,
               "virtio gpu attach backing layout");
_Static_assert(sizeof(struct virtio_gpu_set_scanout) == 48,
               "virtio gpu set scanout layout");
_Static_assert(sizeof(struct virtio_gpu_resource_flush) == 48,
               "virtio gpu flush layout");
_Static_assert(sizeof(struct virtio_gpu_transfer_to_host_2d) == 56,
               "virtio gpu transfer layout");


/* VirtIO GPU 3D / VirGL control commands, ported from the Aether
 * virtio-gpu driver (aether-os-studio/aether, Apache-2.0). */
#define VGPU_CMD_GET_CAPSET_INFO       0x0108
#define VGPU_CMD_GET_CAPSET            0x0109
#define VGPU_CMD_CTX_CREATE            0x0200
#define VGPU_CMD_CTX_DESTROY           0x0201
#define VGPU_CMD_CTX_ATTACH_RESOURCE   0x0202
#define VGPU_CMD_RESOURCE_CREATE_3D    0x0204
#define VGPU_CMD_TRANSFER_TO_HOST_3D   0x0205
#define VGPU_CMD_TRANSFER_FROM_HOST_3D 0x0206
#define VGPU_CMD_SUBMIT_3D             0x0207
#define VGPU_RESP_OK_CAPSET_INFO       0x1102
#define VGPU_CAPSET_VIRGL              1u

struct virtio_gpu_get_capset_info {
    struct virtio_gpu_ctrl_hdr hdr;
    u32 capset_index;
    u32 padding;
} __attribute__((packed));

struct virtio_gpu_resp_capset_info {
    struct virtio_gpu_ctrl_hdr hdr;
    u32 capset_id;
    u32 capset_max_version;
    u32 capset_max_size;
    u32 padding;
} __attribute__((packed));

struct virtio_gpu_context_create {
    struct virtio_gpu_ctrl_hdr hdr;
    u32 nlen;
    u32 context_init;
    char name[64];
} __attribute__((packed));

struct virtio_gpu_context_destroy {
    struct virtio_gpu_ctrl_hdr hdr;
    u32 padding;
    u32 padding2;
} __attribute__((packed));

struct virtio_gpu_ctx_resource {
    struct virtio_gpu_ctrl_hdr hdr;
    u32 resource;
    u32 padding;
} __attribute__((packed));

struct virtio_gpu_resource_create_3d {
    struct virtio_gpu_ctrl_hdr hdr;
    u32 resource;
    u32 target;
    u32 format;
    u32 bind;
    u32 width;
    u32 height;
    u32 depth;
    u32 array_size;
    u32 last_level;
    u32 samples;
    u32 flags;
    u32 padding;
} __attribute__((packed));

struct virtio_gpu_box {
    u32 x, y, z;
    u32 width, height, depth;
} __attribute__((packed));

struct virtio_gpu_transfer_host_3d {
    struct virtio_gpu_ctrl_hdr hdr;
    struct virtio_gpu_box box;
    u64 offset;
    u32 resource;
    u32 level;
    u32 stride;
    u32 layer_stride;
} __attribute__((packed));

struct virtio_gpu_attach_binding {
    struct virtio_gpu_ctrl_hdr hdr;
    u32 resource;
    u32 entries;
    struct virtio_gpu_mem_entry entry;
} __attribute__((packed));

struct virtio_gpu_resource_unref {
    struct virtio_gpu_ctrl_hdr hdr;
    u32 resource;
    u32 padding;
} __attribute__((packed));

struct virtio_gpu_cmd_submit {
    struct virtio_gpu_ctrl_hdr hdr;
    u32 size;
    u32 padding;
} __attribute__((packed));

_Static_assert(sizeof(struct virtio_gpu_get_capset_info) == 32, "capset info request");
_Static_assert(sizeof(struct virtio_gpu_resp_capset_info) == 40, "capset info reply");
_Static_assert(sizeof(struct virtio_gpu_context_create) == 96, "context create");
_Static_assert(sizeof(struct virtio_gpu_resource_create_3d) == 72, "resource create 3d");
_Static_assert(sizeof(struct virtio_gpu_attach_binding) == 48, "attach binding");
_Static_assert(sizeof(struct virtio_gpu_transfer_host_3d) == 72, "transfer 3d");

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

struct vgpu_state {
    bool active;
    bool fb;
    volatile u8 *notify;
    u32 notify_off;
    u16 qsize;
    struct vring_desc *desc;
    volatile struct vring_avail *avail;
    volatile struct vring_used *used;
    u8 *dma;
    u64 dma_phys;
    u8 *fb_mem;
    struct page *fb_pages;
    u64 fb_phys;
    u32 fb_order;
    u32 fb_w;
    u32 fb_h;
    u32 fb_pitch;
    u32 fb_bytes;
    u8 *big;
    u64 big_phys;
    u32 big_size;
    u32 big_resp_off;
    u32 big_order;
    u64 next_fence;
    u8 *async_mem;
    u64 async_phys;
    u32 async_order;
    u32 async_stride;
    u32 async_req_cap;
    u32 exec_seq;
    u32 completed_seq;
    u16 used_seen;
    bool used_seen_init;
    bool async_ready;
    bool async_dirty;
    struct {
        bool used;
        u16 tag;
        u32 seq;
        u64 fence;
    } aslot[16];
    struct spinlock lock;
};

static struct vgpu_state vgpu = {
    .lock = SPINLOCK_INITIALIZER("vgpu"),
};

static int vgpu_ctrl_cmd(volatile u8 *notify, u32 notify_off, u16 qsize,
                         struct vring_desc *desc, volatile struct vring_avail *avail,
                         volatile struct vring_used *used, u8 *dma, u64 dma_phys,
                         const void *req, u32 req_len, u32 resp_len, u32 expect)
{
    u16 slot;
    u16 target;
    u64 start;

    if (!req || req_len == 0 || req_len > 1024 || resp_len > 2048)
        return -1;
    memset(dma, 0, 4096);
    memcpy(dma, req, req_len);
    desc[0].addr = dma_phys;
    desc[0].len = req_len;
    desc[0].flags = VIRTQ_DESC_F_NEXT;
    desc[0].next = 1;
    desc[1].addr = dma_phys + 1024;
    desc[1].len = resp_len;
    desc[1].flags = VIRTQ_DESC_F_WRITE;
    desc[1].next = 0;
    slot = (u16)(avail->idx % qsize);
    avail->ring[slot] = 0;
    __sync_synchronize();
    target = (u16)(avail->idx + 1);
    avail->idx = target;
    __sync_synchronize();
    vg_w16(notify, notify_off, 0);
    start = time_uptime_ms();
    while (*(volatile u16 *)&used->idx < target) {
        if (time_uptime_ms() - start >= 1000) {
            pr_info("[gpu] virgl cmd=%x timeout avail=%u used=%u\n",
                    ((const struct virtio_gpu_ctrl_hdr *)req)->type,
                    (unsigned)avail->idx, (unsigned)used->idx);
            return -1;
        }
        cpu_relax();
    }
    __sync_synchronize();
    if (used->ring[slot].id != 0) {
        pr_info("[gpu] virgl cmd=%x used-id=%u\n",
                ((const struct virtio_gpu_ctrl_hdr *)req)->type,
                (unsigned)used->ring[slot].id);
        return -1;
    }
    if (((volatile struct virtio_gpu_ctrl_hdr *)(dma + 1024))->type != expect) {
        pr_info("[gpu] virgl cmd=%x expected=%x got=%x len=%u\n",
                ((const struct virtio_gpu_ctrl_hdr *)req)->type,
                (unsigned)expect,
                (unsigned)((volatile struct virtio_gpu_ctrl_hdr *)(dma + 1024))->type,
                (unsigned)used->ring[slot].len);
        return -1;
    }
    return 0;
}

static int vgpu_cmd(const void *req, usize req_len, u32 expect)
{
    if (!vgpu.active || !vgpu.dma || !vgpu.desc || !vgpu.avail ||
        !vgpu.used || !vgpu.notify)
        return -1;
    return vgpu_ctrl_cmd(vgpu.notify, vgpu.notify_off, vgpu.qsize,
                         vgpu.desc, vgpu.avail, vgpu.used, vgpu.dma,
                         vgpu.dma_phys, req, (u32)req_len, 24, expect);
}

static int vgpu_big_prepare(void)
{
    if (vgpu.big)
        return 0;
    for (int o = 10; o >= 5; o--) {
        struct page *pg = alloc_pages((u32)o, MIGRATE_UNMOVABLE);
        u8 *mem;

        if (!pg)
            continue;
        mem = page_address(pg);
        if (!mem)
            continue;
        vgpu.big = mem;
        vgpu.big_phys = __pa(mem);
        vgpu.big_size = PAGE_SIZE << o;
        vgpu.big_resp_off = vgpu.big_size / 2u;
        vgpu.big_order = (u32)o;
        pr_info("[gpu] virtio-gpu dma buffer %uKiB resp_off=%u\n",
                vgpu.big_size / 1024u, vgpu.big_resp_off);
        return 0;
    }
    return -1;
}

static bool vgpu_ring_reached(u16 cur, u16 target)
{
    return (s16)(cur - target) >= 0;
}

static void vgpu_async_kick_locked(void)
{
    if (!vgpu.async_ready || !vgpu.async_dirty || !vgpu.notify)
        return;
    __sync_synchronize();
    vg_w16(vgpu.notify, vgpu.notify_off, 0);
    vgpu.async_dirty = false;
}

static int vgpu_async_prepare(void)
{
    if (vgpu.async_mem)
        return 0;
    for (int o = 10; o >= 8; o--) {
        struct page *pg = alloc_pages((u32)o, MIGRATE_UNMOVABLE);
        u8 *mem;

        if (!pg)
            continue;
        mem = page_address(pg);
        if (!mem)
            continue;
        vgpu.async_mem = mem;
        vgpu.async_phys = __pa(mem);
        vgpu.async_order = (u32)o;
        vgpu.async_stride = (PAGE_SIZE << o) / 16u;
        vgpu.async_stride &= ~63u;
        vgpu.async_req_cap = vgpu.async_stride - 64u;
        vgpu.async_ready = true;
        pr_info("[gpu] virtio-gpu async pool %uKiB stride=%u\n",
                (u32)((PAGE_SIZE << o) / 1024u), vgpu.async_stride);
        return 0;
    }
    return -1;
}

static void vgpu_async_poll_locked(void)
{
    volatile struct vring_used *used;
    u16 used_idx;
    u32 seq_done = 0;

    if (!vgpu.async_ready || !vgpu.used)
        return;
    used = vgpu.used;
    __sync_synchronize();
    used_idx = *(volatile u16 *)&used->idx;
    if (!vgpu.used_seen_init) {
        vgpu.used_seen = used_idx;
        vgpu.used_seen_init = true;
    }
    while (vgpu.used_seen != used_idx) {
        u16 id = used->ring[vgpu.used_seen % vgpu.qsize].id;
        u32 slot;

        vgpu.used_seen++;
        if (id < 8u || id >= 40u || ((id - 8u) & 1u))
            continue;
        slot = (u32)(id - 8u) / 2u;
        if (slot >= 16u || !vgpu.aslot[slot].used)
            continue;
        {
            u8 *resp = vgpu.async_mem + slot * vgpu.async_stride +
                       vgpu.async_req_cap;
            volatile struct virtio_gpu_ctrl_hdr *rh =
                (volatile struct virtio_gpu_ctrl_hdr *)resp;

            if (rh->type != 0x1100 ||
                ((rh->flags & 1u) && rh->fence_id != vgpu.aslot[slot].fence)) {
                pr_info("[gpu] async exec error slot=%u type=%x fence=%llu/%llu\n",
                        (unsigned)slot, (unsigned)rh->type,
                        (unsigned long long)rh->fence_id,
                        (unsigned long long)vgpu.aslot[slot].fence);
            }
            if (vgpu.aslot[slot].seq > seq_done)
                seq_done = vgpu.aslot[slot].seq;
        }
        vgpu.aslot[slot].used = false;
    }
    if (seq_done > vgpu.completed_seq)
        vgpu.completed_seq = seq_done;
}

int vgpu3d_submit_async_user(const void *req, u32 req_len,
                             const void *user_tail, u32 tail_len,
                             u32 expect, u32 *seq_out)
{
    u64 flags = spin_lock_irqsave(&vgpu.lock);
    u32 total, slot = 16, seq = 0;
    u64 start;
    int ret = 0;
    struct vring_desc *desc;
    volatile struct vring_avail *avail;
    volatile struct vring_used *used;

    if (!vgpu.active || !vgpu.async_ready || !seq_out ||
        !req || !req_len) {
        ret = -ENODEV;
        goto out;
    }
    total = req_len + tail_len;
    if (total > vgpu.async_req_cap) {
        ret = -E2BIG;
        goto out;
    }
    desc = vgpu.desc;
    avail = vgpu.avail;
    used = vgpu.used;
    if (!desc || !avail || !used || !vgpu.notify) {
        ret = -ENODEV;
        goto out;
    }
    start = time_uptime_ms();
    for (;;) {
        vgpu_async_poll_locked();
        for (u32 i = 0; i < 16; i++) {
            if (!vgpu.aslot[i].used) {
                slot = i;
                break;
            }
        }
        if (slot < 16)
            break;
        vgpu_async_kick_locked();
        if (time_uptime_ms() - start >= 10000) {
            ret = -ETIMEDOUT;
            goto out;
        }
        cpu_relax();
    }
    {
        u8 *base = vgpu.async_mem + slot * vgpu.async_stride;
        u8 *resp = base + vgpu.async_req_cap;
        struct virtio_gpu_ctrl_hdr *h = (struct virtio_gpu_ctrl_hdr *)base;
        u64 fence = ++vgpu.next_fence;
        u16 d = (u16)(8u + slot * 2u);
        u16 ring_slot = avail->idx % vgpu.qsize;

        if (!fence)
            fence = ++vgpu.next_fence;
        memcpy(base, req, req_len);
        if (tail_len &&
            copy_from_user(base + req_len, user_tail, tail_len) != 0) {
            ret = -EFAULT;
            goto out;
        }
        h->flags |= 1u;
        h->fence_id = fence;
        memset(resp, 0, 64);
        desc[d].addr = vgpu.async_phys + (u64)slot * vgpu.async_stride;
        desc[d].len = total;
        desc[d].flags = VIRTQ_DESC_F_NEXT;
        desc[d].next = (u16)(d + 1);
        desc[d + 1].addr = vgpu.async_phys + (u64)slot * vgpu.async_stride +
                           vgpu.async_req_cap;
        desc[d + 1].len = 64;
        desc[d + 1].flags = VIRTQ_DESC_F_WRITE;
        desc[d + 1].next = 0;
        seq = ++vgpu.exec_seq;
        vgpu.aslot[slot].used = true;
        vgpu.aslot[slot].tag = avail->idx;
        vgpu.aslot[slot].seq = seq;
        vgpu.aslot[slot].fence = fence;
        avail->ring[ring_slot] = d;
        __sync_synchronize();
        avail->idx = (u16)(avail->idx + 1);
        __sync_synchronize();
        vgpu.async_dirty = true;
        *seq_out = seq;
        ret = 0;
    }
out:
    spin_unlock_irqrestore(&vgpu.lock, flags);
    return ret;
}

int vgpu3d_wait_async(u32 timeout_ms)
{
    u64 start_ms = time_uptime_ms();

    if (!vgpu.async_ready)
        return 0;
    for (;;) {
        u64 flags = spin_lock_irqsave(&vgpu.lock);
        bool busy = false;

        vgpu_async_kick_locked();
        vgpu_async_poll_locked();
        for (u32 i = 0; i < 16; i++)
            if (vgpu.aslot[i].used)
                busy = true;
        spin_unlock_irqrestore(&vgpu.lock, flags);
        if (!busy)
            return 0;
        if (time_uptime_ms() - start_ms >= timeout_ms) {
            pr_info("[vgpu] async wait timeout after %ums\n", timeout_ms);
            return -ETIMEDOUT;
        }
        cpu_relax();
    }
}

int vgpu3d_wait_seq(u32 seq, u32 timeout_ms)
{
    u64 start_ms = time_uptime_ms();

    if (!vgpu.async_ready || !seq)
        return 0;
    for (;;) {
        u64 flags = spin_lock_irqsave(&vgpu.lock);
        bool busy = false;

        vgpu_async_kick_locked();
        vgpu_async_poll_locked();
        if ((s32)(vgpu.completed_seq - seq) < 0)
            busy = true;
        for (u32 i = 0; i < 16 && !busy; i++)
            if (vgpu.aslot[i].used && (s32)(vgpu.aslot[i].seq - seq) <= 0)
                busy = true;
        spin_unlock_irqrestore(&vgpu.lock, flags);
        if (!busy)
            return 0;
        if (time_uptime_ms() - start_ms >= timeout_ms) {
            pr_info("[vgpu] async seq wait timeout seq=%u after %ums\n",
                    seq, timeout_ms);
            return -ETIMEDOUT;
        }
        cpu_relax();
    }
}

u32 vgpu3d_poll_completed(void)
{
    u64 flags = spin_lock_irqsave(&vgpu.lock);
    u32 seq;

    vgpu_async_kick_locked();
    vgpu_async_poll_locked();
    seq = vgpu.completed_seq;
    spin_unlock_irqrestore(&vgpu.lock, flags);
    return seq;
}

static int vgpu3d_submit_locked(const void *req, u32 req_len,
                                const void *user_tail, u32 tail_len,
                                bool use_fence, u32 expect, void *resp,
                                u32 resp_cap, u32 *resp_len_out)
{
    struct vring_desc *desc;
    volatile struct vring_avail *avail;
    volatile struct vring_used *used;
    volatile struct virtio_gpu_ctrl_hdr *rh;
    u16 slot, target;
    u32 total, actual, copylen;
    u64 start, resp_fence = 0;

    if (!req || !req_len || !vgpu.active || !vgpu.big)
        return -ENODEV;
    total = req_len + tail_len;
    if (total > vgpu.big_resp_off)
        return -ENOMEM;
    desc = vgpu.desc;
    avail = vgpu.avail;
    used = vgpu.used;
    if (!desc || !avail || !used || !vgpu.notify)
        return -ENODEV;
    memset(vgpu.big, 0, 64);
    memcpy(vgpu.big, req, req_len);
    if (tail_len) {
        if (!user_tail ||
            copy_from_user(vgpu.big + req_len, user_tail, tail_len) != 0)
            return -EFAULT;
    }
    {
        struct virtio_gpu_ctrl_hdr *h = (struct virtio_gpu_ctrl_hdr *)vgpu.big;
        u64 fence_id = ++vgpu.next_fence;

        if (!fence_id)
            fence_id = ++vgpu.next_fence;
        if (use_fence) {
            h->flags |= 1u;
            h->fence_id = fence_id;
            resp_fence = fence_id;
        } else {
            h->flags &= ~1u;
            h->fence_id = 0;
            resp_fence = 0;
        }
    }
    memset(vgpu.big + vgpu.big_resp_off, 0, 64);
    desc[0].addr = vgpu.big_phys;
    desc[0].len = total;
    desc[0].flags = VIRTQ_DESC_F_NEXT;
    desc[0].next = 1;
    desc[1].addr = vgpu.big_phys + vgpu.big_resp_off;
    desc[1].len = vgpu.big_resp_off;
    desc[1].flags = VIRTQ_DESC_F_WRITE;
    desc[1].next = 0;
    slot = (u16)(avail->idx % vgpu.qsize);
    avail->ring[slot] = 0;
    __sync_synchronize();
    target = (u16)(avail->idx + 1);
    avail->idx = target;
    __sync_synchronize();
    vg_w16(vgpu.notify, vgpu.notify_off, 0);
    vgpu.async_dirty = false;
    start = time_uptime_ms();
    while (!vgpu_ring_reached(*(volatile u16 *)&used->idx, target)) {
        if (time_uptime_ms() - start >= 10000) {
            pr_info("[gpu] 3d cmd=%x timeout avail=%u used=%u\n",
                    ((const struct virtio_gpu_ctrl_hdr *)req)->type,
                    (unsigned)avail->idx, (unsigned)used->idx);
            return -ETIMEDOUT;
        }
        cpu_relax();
    }
    __sync_synchronize();
    if (used->ring[slot].id != 0)
        return -EIO;
    actual = used->ring[slot].len;
    if (actual > vgpu.big_resp_off)
        actual = vgpu.big_resp_off;
    rh = (volatile struct virtio_gpu_ctrl_hdr *)(vgpu.big + vgpu.big_resp_off);
    if (rh->type != expect) {
        pr_info("[gpu] 3d cmd=%x expect=%x got=%x len=%u\n",
                ((const struct virtio_gpu_ctrl_hdr *)req)->type,
                (unsigned)expect, (unsigned)rh->type, (unsigned)actual);
        return -EIO;
    }
    if ((rh->flags & 1u) && rh->fence_id != resp_fence) {
        pr_info("[gpu] 3d cmd=%x bad fence got=%llu want=%llu\n",
                ((const struct virtio_gpu_ctrl_hdr *)req)->type,
                (unsigned long long)rh->fence_id,
                (unsigned long long)resp_fence);
        return -EIO;
    }
    if (resp && resp_cap) {
        copylen = actual < resp_cap ? actual : resp_cap;
        memcpy(resp, vgpu.big + vgpu.big_resp_off, copylen);
    }
    if (resp_len_out)
        *resp_len_out = actual;
    return 0;
}

int vgpu3d_submit_batch(const void *const *reqs, const u32 *lens,
                        u32 count, u32 expect)
{
    u64 flags = spin_lock_irqsave(&vgpu.lock);
    struct vring_desc *desc;
    volatile struct vring_avail *avail;
    volatile struct vring_used *used;
    u32 offs[3];
    u64 fences[3];
    u32 total = 0;
    u16 start, target, slot;
    int ret = 0;

    if (!reqs || !lens || !count || count > 3 || !vgpu.active || !vgpu.big)
        ret = -EINVAL;
    if (!ret && count > vgpu.qsize / 2)
        ret = -EINVAL;
    for (u32 i = 0; !ret && i < count; i++) {
        if (!reqs[i] || !lens[i]) {
            ret = -EINVAL;
            break;
        }
        offs[i] = (total + 3u) & ~3u;
        total = offs[i] + lens[i];
    }
    if (!ret && (total > vgpu.big_resp_off - count * 64u ||
                 vgpu.big_resp_off + count * 64u > vgpu.big_size))
        ret = -ENOMEM;
    if (ret) {
        spin_unlock_irqrestore(&vgpu.lock, flags);
        return ret;
    }
    desc = vgpu.desc;
    avail = vgpu.avail;
    used = vgpu.used;
    if (!desc || !avail || !used || !vgpu.notify) {
        spin_unlock_irqrestore(&vgpu.lock, flags);
        return -ENODEV;
    }
    for (u32 i = 0; i < count; i++) {
        u8 *reqp = vgpu.big + offs[i];
        u8 *respp = vgpu.big + vgpu.big_resp_off + i * 64u;
        struct virtio_gpu_ctrl_hdr *h;
        u64 fence;

        memcpy(reqp, reqs[i], lens[i]);
        h = (struct virtio_gpu_ctrl_hdr *)reqp;
        fence = ++vgpu.next_fence;
        if (!fence)
            fence = ++vgpu.next_fence;
        h->flags |= 1u;
        h->fence_id = fence;
        fences[i] = fence;
        memset(respp, 0, 64);
        desc[i * 2].addr = vgpu.big_phys + offs[i];
        desc[i * 2].len = lens[i];
        desc[i * 2].flags = VIRTQ_DESC_F_NEXT;
        desc[i * 2].next = (u16)(i * 2 + 1);
        desc[i * 2 + 1].addr = vgpu.big_phys + vgpu.big_resp_off + i * 64u;
        desc[i * 2 + 1].len = 64;
        desc[i * 2 + 1].flags = VIRTQ_DESC_F_WRITE;
        desc[i * 2 + 1].next = 0;
    }
    start = avail->idx;
    for (u32 i = 0; i < count; i++) {
        slot = (u16)((start + i) % vgpu.qsize);
        avail->ring[slot] = (u16)(i * 2);
    }
    __sync_synchronize();
    target = (u16)(start + count);
    avail->idx = target;
    __sync_synchronize();
    vg_w16(vgpu.notify, vgpu.notify_off, 0);
    vgpu.async_dirty = false;
    {
        u64 t = time_uptime_ms();

        while (!vgpu_ring_reached(*(volatile u16 *)&used->idx, target)) {
            if (time_uptime_ms() - t >= 10000) {
                pr_info("[gpu] 3d batch=%u timeout avail=%u used=%u\n",
                        (unsigned)count, (unsigned)avail->idx,
                        (unsigned)used->idx);
                ret = -ETIMEDOUT;
                break;
            }
            cpu_relax();
        }
    }
    if (!ret) {
        __sync_synchronize();
        for (u32 i = 0; i < count; i++) {
            volatile struct virtio_gpu_ctrl_hdr *rh =
                (volatile struct virtio_gpu_ctrl_hdr *)
                    (vgpu.big + vgpu.big_resp_off + i * 64u);

            if (rh->type != expect ||
                ((rh->flags & 1u) && rh->fence_id != fences[i])) {
                pr_info("[gpu] 3d batch[%u] expect=%x got=%x fence=%llu/%llu\n",
                        (unsigned)i, (unsigned)expect, (unsigned)rh->type,
                        (unsigned long long)rh->fence_id,
                        (unsigned long long)fences[i]);
                ret = -EIO;
                break;
            }
        }
    }
    spin_unlock_irqrestore(&vgpu.lock, flags);
    return ret;
}

int vgpu3d_submit(const void *req, u32 req_len, u32 expect, void *resp,
                  u32 resp_cap, u32 *resp_len_out)
{
    u64 flags = spin_lock_irqsave(&vgpu.lock);
    int ret = vgpu3d_submit_locked(req, req_len, NULL, 0, true, expect, resp,
                                   resp_cap, resp_len_out);

    spin_unlock_irqrestore(&vgpu.lock, flags);
    return ret;
}

int vgpu3d_submit_user(const void *req, u32 req_len, const void *user_tail,
                       u32 tail_len, u32 expect)
{
    u64 flags = spin_lock_irqsave(&vgpu.lock);
    int ret = vgpu3d_submit_locked(req, req_len, user_tail, tail_len, true, expect,
                                   NULL, 0, NULL);

    spin_unlock_irqrestore(&vgpu.lock, flags);
    return ret;
}

int vgpu3d_submit_user_nofence(const void *req, u32 req_len,
                               const void *user_tail, u32 tail_len, u32 expect)
{
    u64 flags = spin_lock_irqsave(&vgpu.lock);
    int ret = vgpu3d_submit_locked(req, req_len, user_tail, tail_len, false,
                                   expect, NULL, 0, NULL);

    spin_unlock_irqrestore(&vgpu.lock, flags);
    return ret;
}

u32 vgpu3d_max_request(void)
{
    return vgpu.big_resp_off > 128u ? vgpu.big_resp_off - 128u : 0;
}

int vgpu3d_available(void)
{
    return vgpu.active && vgpu.big != NULL;
}

static int vgpu_transfer_locked(u32 x, u32 y, u32 w, u32 h)
{
    struct virtio_gpu_transfer_to_host_2d tr;
    struct virtio_gpu_resource_flush fl;

    if (!vgpu.fb || !w || !h)
        return -1;
    if (x >= vgpu.fb_w || y >= vgpu.fb_h)
        return -1;
    if (x + w > vgpu.fb_w)
        w = vgpu.fb_w - x;
    if (y + h > vgpu.fb_h)
        h = vgpu.fb_h - y;
    memset(&tr, 0, sizeof(tr));
    tr.hdr.type = VGPU_CMD_TRANSFER_TO_HOST_2D;
    tr.r.x = x;
    tr.r.y = y;
    tr.r.width = w;
    tr.r.height = h;
    tr.offset = (u64)y * vgpu.fb_pitch + (u64)x * 4u;
    tr.resource_id = VGPU_FB_RESOURCE_ID;
    if (vgpu_cmd(&tr, sizeof(tr), VGPU_RESP_OK_NODATA) != 0)
        return -1;
    memset(&fl, 0, sizeof(fl));
    fl.hdr.type = VGPU_CMD_RESOURCE_FLUSH;
    fl.r = tr.r;
    fl.resource_id = VGPU_FB_RESOURCE_ID;
    return vgpu_cmd(&fl, sizeof(fl), VGPU_RESP_OK_NODATA);
}

static int vgpu_fb_init(u32 width, u32 height)
{
    struct virtio_gpu_resource_create_2d cr;
    struct virtio_gpu_resource_attach_backing ab;
    struct virtio_gpu_set_scanout so;
    u64 bytes;
    u32 order = 0;
    struct page *pg;
    u8 *mem;
    u64 phys;

    if (!vgpu.active || !width || !height || width > 4096 || height > 4096)
        return -1;
    bytes = (u64)width * 4u * height;
    while (((u64)PAGE_SIZE << order) < bytes && order <= MAX_ORDER)
        order++;
    if (order > MAX_ORDER)
        return -1;
    pg = alloc_pages(order, MIGRATE_UNMOVABLE);
    if (!pg)
        return -1;
    mem = page_address(pg);
    if (!mem)
        return -1;
    memset(mem, 0, (usize)bytes);
    phys = __pa(mem);
    if (!phys)
        return -1;

    memset(&cr, 0, sizeof(cr));
    cr.hdr.type = VGPU_CMD_RESOURCE_CREATE_2D;
    cr.resource_id = VGPU_FB_RESOURCE_ID;
    cr.format = VGPU_FB_FORMAT;
    cr.width = width;
    cr.height = height;
    if (vgpu_cmd(&cr, sizeof(cr), VGPU_RESP_OK_NODATA) != 0)
        return -1;
    memset(&ab, 0, sizeof(ab));
    ab.hdr.type = VGPU_CMD_RESOURCE_ATTACH_BACKING;
    ab.resource_id = VGPU_FB_RESOURCE_ID;
    ab.nr_entries = 1;
    ab.entry.address = phys;
    ab.entry.length = (u32)bytes;
    if (vgpu_cmd(&ab, sizeof(ab), VGPU_RESP_OK_NODATA) != 0)
        return -1;
    vgpu.fb_mem = mem;
    vgpu.fb_pages = pg;
    vgpu.fb_order = order;
    vgpu.fb_phys = phys;
    vgpu.fb_w = width;
    vgpu.fb_h = height;
    vgpu.fb_pitch = width * 4u;
    vgpu.fb_bytes = (u32)bytes;
    vgpu.fb = true;

    memset(&so, 0, sizeof(so));
    so.hdr.type = VGPU_CMD_SET_SCANOUT;
    so.r.x = 0;
    so.r.y = 0;
    so.r.width = width;
    so.r.height = height;
    so.scanout_id = 0;
    so.resource_id = VGPU_FB_RESOURCE_ID;
    if (vgpu_cmd(&so, sizeof(so), VGPU_RESP_OK_NODATA) != 0)
        return -1;
    if (vgpu_transfer_locked(0, 0, width, height) != 0)
        return -1;
    return 0;
}

void gpu_virtio_damage(u32 x, u32 y, u32 w, u32 h)
{
    u64 flags;

    if (!vgpu.fb || !w || !h)
        return;
    flags = spin_lock_irqsave(&vgpu.lock);
    if (vgpu.fb)
        (void)vgpu_transfer_locked(x, y, w, h);
    spin_unlock_irqrestore(&vgpu.lock, flags);
}

static int vgpu_virgl_probe(volatile u8 *notify, u32 notify_off, u16 qsize,
                            struct vring_desc *desc, volatile struct vring_avail *avail,
                            volatile struct vring_used *used, u8 *dma, u64 dma_phys,
                            volatile u8 *devcfg, u32 *version_out, u32 *size_out)
{
    struct virtio_gpu_resp_capset_info info;
    struct virtio_gpu_get_capset_info req;
    struct virtio_gpu_context_create create;
    struct virtio_gpu_context_destroy destroy;
    struct virtio_gpu_ctx_resource attach_ctx;
    struct virtio_gpu_resource_create_3d create3d;
    struct virtio_gpu_attach_binding bind;
    struct virtio_gpu_transfer_host_3d transfer;
    struct virtio_gpu_resource_unref unref;
    struct {
        struct virtio_gpu_cmd_submit cmd;
        u32 stream;
    } submit;
    struct page *back_pg;
    u8 *back;
    u64 back_phys;
    u32 count;
    u32 i;
    u32 cap_ver = 0;
    u32 cap_size = 0;
    bool found = false;
    int ret = -1;
    int stage = 0;

    if (!devcfg)
        return -1;
    memset(&info, 0, sizeof(info));
    count = vg_r32(devcfg, 12);
    if (count > 8)
        count = 8;
    for (i = 0; i < count; i++) {
        stage = 1;
        memset(&req, 0, sizeof(req));
        memset(&info, 0, sizeof(info));
        req.hdr.type = VGPU_CMD_GET_CAPSET_INFO;
        req.hdr.ctx_id = 1;
        req.capset_index = i;
        if (vgpu_ctrl_cmd(notify, notify_off, qsize, desc, avail, used, dma,
                          dma_phys, &req, sizeof(req), sizeof(info),
                          VGPU_RESP_OK_CAPSET_INFO) != 0)
            continue;
        memcpy(&info, dma + 1024, sizeof(info));
        if (info.capset_id == VGPU_CAPSET_VIRGL) {
            cap_ver = info.capset_max_version;
            cap_size = info.capset_max_size;
            found = true;
            break;
        }
    }
    if (!found) {
        pr_info("[gpu] virgl probe: no VirGL capset among %u capset(s)\n",
                (unsigned)count);
        return -1;
    }
    stage = 2;
    back_pg = alloc_pages(2, MIGRATE_UNMOVABLE);
    if (!back_pg)
        return -1;
    back = page_address(back_pg);
    if (!back)
        return -1;
    memset(back, 0, 16384);
    for (i = 0; i < 16384; i++)
        back[i] = (u8)((i & 1u) ? 0xa5 : 0x5a);
    back_phys = __pa(back);

    stage = 3;
    memset(&create, 0, sizeof(create));
    create.hdr.type = VGPU_CMD_CTX_CREATE;
    create.hdr.ctx_id = 1;
    create.nlen = 5;
    memcpy(create.name, "freax", 5);
    if (vgpu_ctrl_cmd(notify, notify_off, qsize, desc, avail, used, dma,
                      dma_phys, &create, sizeof(create), 24,
                      VGPU_RESP_OK_NODATA) != 0)
        goto out;

    stage = 4;
    memset(&create3d, 0, sizeof(create3d));
    create3d.hdr.type = VGPU_CMD_RESOURCE_CREATE_3D;
    create3d.hdr.ctx_id = 1;
    create3d.resource = 0xffffffffu;
    create3d.target = 2; /* VIRTGL_TARGET_2D */
    create3d.format = 2; /* B8G8R8X8_UNORM */
    create3d.bind = (1u << 1) | (1u << 3); /* render target | sampler */
    create3d.width = 64;
    create3d.height = 64;
    create3d.depth = 1;
    create3d.array_size = 1;
    if (vgpu_ctrl_cmd(notify, notify_off, qsize, desc, avail, used, dma,
                      dma_phys, &create3d, sizeof(create3d), 24,
                      VGPU_RESP_OK_NODATA) != 0) {
        memset(&destroy, 0, sizeof(destroy));
        destroy.hdr.type = VGPU_CMD_CTX_DESTROY;
        destroy.hdr.ctx_id = 1;
        (void)vgpu_ctrl_cmd(notify, notify_off, qsize, desc, avail, used, dma,
                            dma_phys, &destroy, sizeof(destroy), 24,
                            VGPU_RESP_OK_NODATA);
        goto out;
    }

    stage = 5;
    memset(&bind, 0, sizeof(bind));
    bind.hdr.type = 0x0106; /* RESOURCE_ATTACH_BACKING */
    bind.resource = create3d.resource;
    bind.entries = 1;
    bind.entry.address = back_phys;
    bind.entry.length = 16384;
    if (vgpu_ctrl_cmd(notify, notify_off, qsize, desc, avail, used, dma,
                      dma_phys, &bind, sizeof(bind), 24,
                      VGPU_RESP_OK_NODATA) != 0)
        goto unref;

    stage = 6;
    memset(&attach_ctx, 0, sizeof(attach_ctx));
    attach_ctx.hdr.type = VGPU_CMD_CTX_ATTACH_RESOURCE;
    attach_ctx.hdr.ctx_id = 1;
    attach_ctx.resource = create3d.resource;
    if (vgpu_ctrl_cmd(notify, notify_off, qsize, desc, avail, used, dma,
                      dma_phys, &attach_ctx, sizeof(attach_ctx), 24,
                      VGPU_RESP_OK_NODATA) != 0)
        goto unref;

    stage = 7;
    memset(&transfer, 0, sizeof(transfer));
    transfer.hdr.type = VGPU_CMD_TRANSFER_TO_HOST_3D;
    transfer.box.width = 64;
    transfer.box.height = 64;
    transfer.box.depth = 1;
    transfer.resource = create3d.resource;
    transfer.stride = 64 * 4;
    transfer.layer_stride = 16384;
    if (vgpu_ctrl_cmd(notify, notify_off, qsize, desc, avail, used, dma,
                      dma_phys, &transfer, sizeof(transfer), 24,
                      VGPU_RESP_OK_NODATA) != 0)
        goto unref;

    stage = 8;
    memset(back, 0, 16384);
    transfer.hdr.type = VGPU_CMD_TRANSFER_FROM_HOST_3D;
    if (vgpu_ctrl_cmd(notify, notify_off, qsize, desc, avail, used, dma,
                      dma_phys, &transfer, sizeof(transfer), 24,
                      VGPU_RESP_OK_NODATA) != 0)
        goto unref;
    for (i = 0; i < 16384; i++) {
        if (back[i] != (u8)((i & 1u) ? 0xa5 : 0x5a))
            goto unref;
    }

    stage = 9;
    memset(&submit, 0, sizeof(submit));
    submit.cmd.hdr.type = VGPU_CMD_SUBMIT_3D;
    submit.cmd.hdr.ctx_id = 1;
    submit.cmd.size = sizeof(u32);
    submit.stream = 0; /* VIRGL_CMD0(NOP, NULL, 0) */
    if (vgpu_ctrl_cmd(notify, notify_off, qsize, desc, avail, used, dma,
                      dma_phys, &submit, sizeof(submit), 24,
                      VGPU_RESP_OK_NODATA) != 0)
        goto unref;

    *version_out = cap_ver;
    *size_out = cap_size;
    ret = 0;

unref:
    memset(&unref, 0, sizeof(unref));
    unref.hdr.type = 0x0102; /* RESOURCE_UNREF */
    unref.resource = create3d.resource;
    (void)vgpu_ctrl_cmd(notify, notify_off, qsize, desc, avail, used, dma,
                        dma_phys, &unref, sizeof(unref), 24,
                        VGPU_RESP_OK_NODATA);
    memset(&destroy, 0, sizeof(destroy));
    destroy.hdr.type = VGPU_CMD_CTX_DESTROY;
    destroy.hdr.ctx_id = 1;
    (void)vgpu_ctrl_cmd(notify, notify_off, qsize, desc, avail, used, dma,
                        dma_phys, &destroy, sizeof(destroy), 24,
                        VGPU_RESP_OK_NODATA);
out:
    if (ret != 0)
        pr_info("[gpu] virgl probe failed stage=%d count=%u id=%u ver=%u size=%u\n",
                stage, (unsigned)count, (unsigned)info.capset_id,
                (unsigned)cap_ver, (unsigned)cap_size);
    return ret;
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
    u32 feat0 = 0;
    u32 feat1 = 0;
    bool virgl_offered = false;
    u32 virgl_version = 0;
    u32 virgl_size = 0;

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
    feat0 = vg_r32(common, VGPU_COMMON_DEV_FEAT);
    vg_w32(common, VGPU_COMMON_DEV_FEAT_SEL, 1);
    feat1 = vg_r32(common, VGPU_COMMON_DEV_FEAT);
    if (!(feat1 & 1u))
        return vgpu_fail(gpu, "probe-failed", "virtio-version1");
    /* VIRTIO_GPU_F_VIRGL (feature word 0, bit 0) is only offered by a
     * virtio-gpu-gl device. Negotiating it enables the 3D control commands
     * used by the VirGL capability probe below. */
    virgl_offered = (feat0 & 1u) != 0;
    vg_w32(common, VGPU_COMMON_DRV_FEAT_SEL, 0);
    vg_w32(common, VGPU_COMMON_DRV_FEAT, virgl_offered ? 1u : 0u);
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
    vgpu.notify = notify;
    vgpu.notify_off = notify_off_bytes;
    vgpu.qsize = size;
    vgpu.desc = desc;
    vgpu.avail = avail;
    vgpu.used = used;
    vgpu.dma = dma;
    vgpu.dma_phys = dma_phys;
    vgpu.active = true;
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
    if (virgl_offered && devcfg && caps.device_len >= 16) {
        if (vgpu_virgl_probe(notify, notify_off_bytes, size, desc, avail,
                             used, dma, dma_phys, devcfg, &virgl_version,
                             &virgl_size) == 0) {
            gpu->virgl = true;
            gpu->virgl_capset_version = virgl_version;
            gpu->virgl_capset_size = virgl_size;
            pr_info("[gpu] virtio-gpu virgl=1 capset_version=%u capset_size=%u\n",
                    (unsigned)virgl_version, (unsigned)virgl_size);
            if (vgpu_big_prepare() != 0)
                pr_warn("[gpu] virtio-gpu 3d dma buffer allocation failed\n");
            if (vgpu_async_prepare() != 0)
                pr_warn("[gpu] virtio-gpu async exec pool allocation failed\n");
        } else {
            pr_warn("[gpu] virtio-gpu virgl offered but 3D probe failed\n");
        }
    }
    if (!console_have_fb() && enabled0 && width0 && height0) {
        if (vgpu_fb_init(width0, height0) == 0 &&
            console_adopt_fb(vgpu.fb_phys, width0, height0,
                             vgpu.fb_pitch) == 0) {
            gpu->virtio_fb = true;
            pr_info("[gpu] virtio-gpu 2d framebuffer %ux%u pitch=%u fb=0x%lx order=%u\n",
                    (unsigned)width0, (unsigned)height0,
                    (unsigned)vgpu.fb_pitch,
                    (unsigned long)vgpu.fb_phys, (unsigned)vgpu.fb_order);
        } else {
            pr_warn("[gpu] virtio-gpu 2d framebuffer not adopted\n");
        }
    }
    pr_info("[gpu] virtio-gpu display0=%ux%u enabled=%u\n",
            (unsigned)width0, (unsigned)height0, (unsigned)enabled0);
    return 0;
}
