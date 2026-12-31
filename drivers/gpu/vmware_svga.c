/* SPDX-License-Identifier: Apache-2.0 */
/*
 * FREAX GPU VMware SVGA-II / VirtualBox VMSVGA framebuffer and FIFO driver.
 *
 * Implements the SVGA-II register/FIFO transport, 32bpp XRGB modeset,
 * write-combining VRAM framebuffer takeover, SVGA_CMD_UPDATE damage
 * delivery and /proc/gpu reporting. Full SVGA/VirtIO/Intel/AMD/NVIDIA
 * backend sources live in drivers/gpu/freax-gpu/.
 *
 * Supported path (Freax 0.3.31):
 *   - bind PCI 15ad:0405 (QEMU vmware-vga, VirtualBox VMSVGA)
 *   - validate and map SVGA VRAM (BAR1) write-combining and FIFO (BAR2)
 *   - initialize the SVGA-II FIFO and take over the native SVGA scanout mode
 *   - hand the VRAM primary framebuffer to the Freax console/desktop
 *   - emit SVGA_CMD_UPDATE dirty-rectangle commands through the FIFO
 *
 * GBOBJECTS/SVGA3D command queue (accelerated 2D shaders and scanout
 * surfaces) is not wired into Freax yet; 3D/OpenGL remains llvmpipe.
 */
#include "gpu_internal.h"

#include <freax/pci.h>
#include <freax/printk.h>
#include <freax/string.h>
#include <freax/time.h>
#include <freax/spinlock.h>
#include <freax/errno.h>
#include <freax/gpu.h>
#include <asm/io.h>
#include <asm/pgtable.h>
#include <asm/console.h>

#define SVGA_VENDOR            0x15ad
#define SVGA_DEVICE_SVGA2      0x0405
#define SVGA_VERSION_2         0x90000002u

#define SVGA_REG_ID             0
#define SVGA_REG_ENABLE         1
#define SVGA_REG_WIDTH          2
#define SVGA_REG_HEIGHT         3
#define SVGA_REG_MAX_WIDTH      4
#define SVGA_REG_MAX_HEIGHT     5
#define SVGA_REG_DEPTH          6
#define SVGA_REG_BPP            7
#define SVGA_REG_PSEUDOCOLOR    8
#define SVGA_REG_RED_MASK       9
#define SVGA_REG_GREEN_MASK     10
#define SVGA_REG_BLUE_MASK      11
#define SVGA_REG_BYTES_PER_LINE 12
#define SVGA_REG_FB_START       13
#define SVGA_REG_FB_OFFSET      14
#define SVGA_REG_VRAM_SIZE      15
#define SVGA_REG_FB_SIZE        16
#define SVGA_REG_CAPABILITIES   17
#define SVGA_REG_FIFO_START     18
#define SVGA_REG_FIFO_SIZE      19
#define SVGA_REG_CONFIG_DONE    20
#define SVGA_REG_SYNC           21
#define SVGA_REG_BUSY           22
#define SVGA_REG_MEM_REGS       30
#define SVGA_REG_IRQ_MASK       33

#define SVGA_CAP_EXTENDED_FIFO  0x00008000u
#define SVGA_CAP_IRQMASK        0x00040000u
#define SVGA_CAP_3D             0x00004000u

#define SVGA_CMD_UPDATE         1u
#define SVGA_FIFO_RESERVED_IDX  14u

#define SVGA_MAX_VRAM           (256u * 1024u * 1024u)
#define SVGA_MAX_FIFO           (16u * 1024u * 1024u)
#define SVGA_TIMEOUT_MS         1000u

struct svga_state {
    bool active;
    u16 io_base;
    u32 width;
    u32 height;
    u32 pitch;
    u32 fb_offset;
    u32 vram_bytes;
    u32 fifo_bytes;
    u32 header_bytes;
    u32 capabilities;
    u64 vram_phys;
    u64 fifo_phys;
    u64 fb_phys;
    volatile u32 *fifo;
    struct spinlock lock;
};

static struct svga_state svga = {
    .lock = SPINLOCK_INITIALIZER("svga"),
};

static inline u32 svga_read(struct svga_state *s, u32 index)
{
    outl(s->io_base, index);
    return inl((u16)(s->io_base + 1));
}

static inline void svga_write(struct svga_state *s, u32 index, u32 value)
{
    outl(s->io_base, index);
    outl((u16)(s->io_base + 1), value);
}

static void svga_sync(struct svga_state *s)
{
    svga_write(s, SVGA_REG_SYNC, 1);
}

static int svga_wait_idle(struct svga_state *s)
{
    u64 start = time_uptime_ms();

    svga_sync(s);
    while (svga_read(s, SVGA_REG_BUSY)) {
        if (time_uptime_ms() - start >= SVGA_TIMEOUT_MS)
            return -ETIMEDOUT;
        cpu_relax();
    }
    return 0;
}

static int svga_fifo_write_locked(struct svga_state *s, const u32 *words,
                                  u32 count)
{
    u64 start;
    u32 min, max, next, stop, cur, i;
    u64 available;
    bool reserve;

    if (!s->fifo || !words || !count)
        return -EINVAL;
    if ((u64)count * 4 + 4 >= s->fifo_bytes - s->header_bytes)
        return -E2BIG;

    start = time_uptime_ms();
    for (;;) {
        min = s->fifo[0];
        max = s->fifo[1];
        next = s->fifo[2];
        stop = s->fifo[3];
        if (min != s->header_bytes || max != s->fifo_bytes ||
            (next & 3) || (stop & 3) || next < min || next >= max ||
            stop < min || stop >= max)
            return -EIO;
        available = next >= stop ? (u64)(max - next) + (stop - min)
                                 : (u64)(stop - next);
        if ((u64)count * 4 + 4 <= available)
            break;
        if (time_uptime_ms() - start >= SVGA_TIMEOUT_MS)
            return -ETIMEDOUT;
        svga_sync(s);
        cpu_relax();
    }

    reserve = s->header_bytes > SVGA_FIFO_RESERVED_IDX * 4 &&
              (s->fifo[4] & (1u << 6));
    if (reserve)
        s->fifo[SVGA_FIFO_RESERVED_IDX] = count * 4;
    cur = next;
    for (i = 0; i < count; i++) {
        s->fifo[cur / 4] = words[i];
        cur += 4;
        if (cur == max)
            cur = min;
    }
    __sync_synchronize();
    s->fifo[2] = cur;
    if (reserve)
        s->fifo[SVGA_FIFO_RESERVED_IDX] = 0;
    return 0;
}

static int svga_update_locked(struct svga_state *s, u32 x, u32 y, u32 w, u32 h)
{
    u32 cmd[5];

    cmd[0] = SVGA_CMD_UPDATE;
    cmd[1] = x;
    cmd[2] = y;
    cmd[3] = w;
    cmd[4] = h;
    int ret = svga_fifo_write_locked(s, cmd, 5);

    if (ret == 0)
        svga_sync(s);
    return ret;
}

bool gpu_svga_active(void)
{
    return svga.active;
}

void gpu_svga_damage(u32 x, u32 y, u32 w, u32 h)
{
    u64 flags;

    if (!svga.active || !w || !h)
        return;
    if (x >= svga.width || y >= svga.height)
        return;
    if (x + w > svga.width)
        w = svga.width - x;
    if (y + h > svga.height)
        h = svga.height - y;
    flags = spin_lock_irqsave(&svga.lock);
    if (svga.active)
        (void)svga_update_locked(&svga, x, y, w, h);
    spin_unlock_irqrestore(&svga.lock, flags);
}

int gpu_svga_probe(struct gpu_device *gpu)
{
    const struct pci_dev *pci = &gpu->pci;
    struct fb_info *fb;
    struct svga_state *s = &svga;
    u32 io_bar, cmd, version, boot_w, boot_h, native, req_w, req_h;
    u32 regs, fifo_bytes, vram_bytes, pitch, fb_offset;
    u64 bar1, bar2;
    bool wc;
    int ret;

    if (pci->vendor != SVGA_VENDOR || pci->device != SVGA_DEVICE_SVGA2) {
        gpu->status = "probe-failed";
        gpu->error = "svga-id";
        return -ENODEV;
    }
    if (!pci_bar_is_io(pci, 0) || pci_bar_is_io(pci, 1) ||
        pci_bar_is_io(pci, 2)) {
        gpu->status = "probe-failed";
        gpu->error = "svga-bars";
        return -ENOTSUP;
    }
    io_bar = pci_config_read32(pci->bus, pci->slot, pci->func, 0x10);
    if (!(io_bar & 1) || (io_bar & ~3u) > 65520u ||
        !(io_bar & ~3u)) {
        gpu->status = "probe-failed";
        gpu->error = "svga-io-bar";
        return -ENOTSUP;
    }
    bar1 = pci_bar_base64(pci, 1);
    bar2 = pci_bar_base64(pci, 2);
    if (!bar1 || !bar2) {
        gpu->status = "probe-failed";
        gpu->error = "svga-mem-bars";
        return -ENOTSUP;
    }
    if (pci_bar_base(pci, 0) != (io_bar & ~3u)) {
        gpu->status = "probe-failed";
        gpu->error = "svga-io-mismatch";
        return -ENOTSUP;
    }

    s->io_base = (u16)(io_bar & ~3u);
    cmd = pci_config_read32(pci->bus, pci->slot, pci->func, 4);
    pci_config_write32(pci->bus, pci->slot, pci->func, 4,
                       (cmd & 0xffffu) | 7u | (1u << 10));

    svga_write(s, SVGA_REG_ID, SVGA_VERSION_2);
    version = svga_read(s, SVGA_REG_ID);
    if (version != SVGA_VERSION_2) {
        gpu->status = "probe-failed";
        gpu->error = "svga-version";
        return -ENOTSUP;
    }

    boot_w = svga_read(s, SVGA_REG_WIDTH);
    boot_h = svga_read(s, SVGA_REG_HEIGHT);
    native = svga_read(s, SVGA_REG_ENABLE) & 1u;
    fb = console_fb();
    if (fb && fb->width && fb->height && fb->bpp == 32) {
        req_w = fb->width;
        req_h = fb->height;
    } else {
        req_w = boot_w;
        req_h = boot_h;
    }
    if (!req_w || !req_h || req_w > 8192 || req_h > 8192 ||
        (u64)req_w * req_h > 8u * 1024u * 1024u ||
        req_w > svga_read(s, SVGA_REG_MAX_WIDTH) ||
        req_h > svga_read(s, SVGA_REG_MAX_HEIGHT)) {
        gpu->status = "probe-failed";
        gpu->error = "svga-mode";
        return -ENOTSUP;
    }
    (void)native; /* Live SVGA mode programming is validated by readback below. */

    s->capabilities = svga_read(s, SVGA_REG_CAPABILITIES);
    if (s->capabilities & SVGA_CAP_IRQMASK)
        svga_write(s, SVGA_REG_IRQ_MASK, 0);
    ret = svga_wait_idle(s);
    if (ret) {
        gpu->status = "probe-failed";
        gpu->error = "svga-busy";
        return ret;
    }
    /* Stop firmware FIFO ownership before publishing our ring. */
    svga_write(s, SVGA_REG_CONFIG_DONE, 0);
    svga_write(s, SVGA_REG_ENABLE, 0);

    fifo_bytes = svga_read(s, SVGA_REG_FIFO_SIZE);
    regs = (s->capabilities & SVGA_CAP_EXTENDED_FIFO)
               ? svga_read(s, SVGA_REG_MEM_REGS)
               : 4u;
    vram_bytes = svga_read(s, SVGA_REG_VRAM_SIZE);
    if (vram_bytes > SVGA_MAX_VRAM)
        vram_bytes = SVGA_MAX_VRAM;
    if (!vram_bytes || fifo_bytes < 4096 || fifo_bytes > SVGA_MAX_FIFO ||
        (fifo_bytes & 3) || regs < 4 || regs > 4096 ||
        (u64)regs * 4 + 8 > fifo_bytes ||
        svga_read(s, SVGA_REG_FB_START) != (u32)bar1 ||
        svga_read(s, SVGA_REG_FIFO_START) != (u32)bar2) {
        pr_err("[gpu] svga invalid registers: vram=%u fifo=%u regs=%u fbstart=%x bar1=%x fifostart=%x bar2=%x\n",
               vram_bytes, fifo_bytes, regs,
               svga_read(s, SVGA_REG_FB_START), (u32)bar1,
               svga_read(s, SVGA_REG_FIFO_START), (u32)bar2);
        gpu->status = "probe-failed";
        gpu->error = "svga-registers";
        return -ENOTSUP;
    }

    if ((bar1 & (HUGE_PAGE_SIZE - 1)) == 0) {
        paging_map_mmio_wc(bar1, vram_bytes);
        wc = true;
    } else {
        paging_map_mmio(bar1, vram_bytes);
        wc = false;
    }
    paging_map_mmio(bar2, fifo_bytes);
    s->vram_phys = bar1;
    s->fifo_phys = bar2;
    s->vram_bytes = vram_bytes;
    s->fifo_bytes = fifo_bytes;
    s->header_bytes = regs * 4;
    s->fifo = (volatile u32 *)__va(bar2);
    memset((void *)s->fifo, 0, (usize)s->header_bytes);

    s->fifo[0] = s->header_bytes;
    s->fifo[1] = s->fifo_bytes;
    s->fifo[2] = s->header_bytes;
    s->fifo[3] = s->header_bytes;
    if (s->header_bytes > SVGA_FIFO_RESERVED_IDX * 4)
        s->fifo[SVGA_FIFO_RESERVED_IDX] = 0;
    __sync_synchronize();

    /* Advertise guest SVGA3D 2.1 capability when the device exposes the
     * extended FIFO register window, but keep 2D/display-only ownership. */
    if ((s->capabilities & SVGA_CAP_3D) && regs > 288) {
        s->fifo[288] = 0x00020001u;
        __sync_synchronize();
    }

    svga_write(s, SVGA_REG_WIDTH, req_w);
    svga_write(s, SVGA_REG_HEIGHT, req_h);
    svga_write(s, SVGA_REG_BPP, 32);
    svga_write(s, SVGA_REG_ENABLE, 1);
    pitch = svga_read(s, SVGA_REG_BYTES_PER_LINE);
    fb_offset = svga_read(s, SVGA_REG_FB_OFFSET);
    if (svga_read(s, SVGA_REG_WIDTH) != req_w ||
        svga_read(s, SVGA_REG_HEIGHT) != req_h ||
        svga_read(s, SVGA_REG_BPP) != 32 ||
        svga_read(s, SVGA_REG_RED_MASK) != 0xff0000u ||
        svga_read(s, SVGA_REG_GREEN_MASK) != 0xff00u ||
        svga_read(s, SVGA_REG_BLUE_MASK) != 0xffu ||
        pitch < (u64)req_w * 4 || (pitch & 3) || (fb_offset & 3) ||
        (u64)fb_offset + (u64)pitch * req_h > vram_bytes) {
        pr_err("[gpu] svga mode readback failed w=%u h=%u bpp=%u masks=%x/%x/%x pitch=%u off=%u vram=%u\n",
               req_w, req_h, svga_read(s, SVGA_REG_BPP),
               svga_read(s, SVGA_REG_RED_MASK),
               svga_read(s, SVGA_REG_GREEN_MASK),
               svga_read(s, SVGA_REG_BLUE_MASK), pitch, fb_offset,
               vram_bytes);
        svga_write(s, SVGA_REG_ENABLE, 0);
        gpu->status = "probe-failed";
        gpu->error = "svga-mode-readback";
        return -ENOTSUP;
    }

    s->width = req_w;
    s->height = req_h;
    s->pitch = pitch;
    s->fb_offset = fb_offset;
    s->fb_phys = bar1 + fb_offset;

    /* Preserve the current screen by copying the firmware framebuffer into
     * the new SVGA VRAM primary before handing it to the console. */
    if (fb && fb->addr && fb->width == req_w && fb->height == req_h &&
        fb->bpp == 32 && fb->pitch >= (u64)req_w * 4) {
        const u8 *src = __va(fb->addr);
        u8 *dst = __va(s->fb_phys);
        u32 rowbytes = req_w * 4;

        for (u32 y = 0; y < req_h; y++)
            memcpy(dst + (u64)y * pitch, src + (u64)y * fb->pitch,
                   rowbytes);
    }
    svga_write(s, SVGA_REG_CONFIG_DONE, 1);
    __sync_synchronize();
    if (console_adopt_fb(s->fb_phys, req_w, req_h, pitch) != 0) {
        svga_write(s, SVGA_REG_CONFIG_DONE, 0);
        svga_write(s, SVGA_REG_ENABLE, 0);
        gpu->status = "probe-failed";
        gpu->error = "console-adopt";
        return -ENOTSUP;
    }
    s->active = true;

    /* Publish the new primary and dirty the whole screen once. */
    {
        u64 flags = spin_lock_irqsave(&s->lock);

        (void)svga_update_locked(s, 0, 0, req_w, req_h);
        spin_unlock_irqrestore(&s->lock, flags);
    }

    gpu->has_display = true;
    gpu->display_width = req_w;
    gpu->display_height = req_h;
    gpu->display_enabled = 1;
    gpu->scanouts = 1;
    gpu->svga_pitch = pitch;
    gpu->svga_fb_offset = fb_offset;
    gpu->svga_vram_bytes = vram_bytes;
    gpu->svga_fifo_bytes = fifo_bytes;
    gpu->svga_fifo_caps = s->fifo[4];
    gpu->svga_wc = wc;
    gpu->status = "ready";
    gpu->error = NULL;
    pr_info("[gpu] vmware-svga ready mode=%ux%u pitch=%u fb=0x%lx offset=%u vram=%uKiB fifo=%uKiB caps=%x fifocaps=%x wc=%u\n",
            req_w, req_h, pitch, (unsigned long)s->fb_phys, fb_offset,
            vram_bytes / 1024, fifo_bytes / 1024, s->capabilities,
            s->fifo[4], wc ? 1u : 0u);
    return 0;
}
