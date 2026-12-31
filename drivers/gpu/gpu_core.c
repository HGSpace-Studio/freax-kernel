/* SPDX-License-Identifier: Apache-2.0 */
/*
 * FREAX GPU display-device enumeration and /proc/gpu support.
 *
 * Bounded PCI class 0x03 scan using the FREAX GPU vendor/device family
 * tables in drivers/gpu/gpu_ids.c (full backend source tree in
 * drivers/gpu/freax-gpu/).
 */
#include "gpu_internal.h"
#include <freax/gpu.h>

#include <freax/pci.h>
#include <freax/printk.h>
#include <freax/string.h>
#include <freax/errno.h>

struct gpu_device gpu_devices[GPU_MAX_DEVICES];
u32 gpu_device_count;

int gpu_init(void)
{
    u32 total = pci_device_count();
    u32 virtio = 0;
    u32 ready = 0;
    u32 errors = 0;

    gpu_device_count = 0;
    for (u32 i = 0; i < total && gpu_device_count < GPU_MAX_DEVICES; i++) {
        const struct pci_dev *pci = pci_device_get(i);
        struct gpu_device *g;
        const char *driver;
        bool known = false;

        if (!pci || pci->class_code != 0x03)
            continue;
        driver = gpu_driver_family(pci, &known);
        if (!driver)
            continue;
        g = &gpu_devices[gpu_device_count];
        memset(g, 0, sizeof(*g));
        g->pci = *pci;
        g->driver = driver;
        g->status = "detected";
        g->known_id = known;
        for (int b = 0; b < 6; b++) {
            g->bar_io[b] = pci_bar_is_io(pci, b);
            if (g->bar_io[b])
                g->bar_addr[b] = pci_bar_base(pci, b);
            else
                g->bar_addr[b] = pci_bar_base64(pci, b);
        }
        pr_info("[gpu] gpu%u pci=%02x:%02x.%u vendor=%04x device=%04x driver=%s class=%02x:%02x known=%u\n",
                gpu_device_count, pci->bus, pci->slot, pci->func,
                pci->vendor, pci->device, driver, pci->class_code,
                pci->subclass, known ? 1u : 0u);
        gpu_device_count++;
        if (!strcmp(driver, "virtio-gpu"))
            gpu_virtio_probe(g);
        else if (!strcmp(driver, "vmware-svga"))
            gpu_svga_probe(g);
    }
    for (u32 i = 0; i < gpu_device_count; i++) {
        struct gpu_device *g = &gpu_devices[i];

        if (!strcmp(g->driver, "virtio-gpu"))
            virtio++;
        if (!strcmp(g->status, "ready"))
            ready++;
        if (g->error)
            errors++;
    }
    pr_info("[gpu] display devices=%u virtio=%u ready=%u errors=%u\n",
            gpu_device_count, virtio, ready, errors);
    return gpu_device_count ? 0 : -ENODEV;
}

static void gpu_append(char *buf, usize cap, usize *used, const char *fmt, ...)
{
    __builtin_va_list ap;
    int n;

    if (*used >= cap)
        return;
    __builtin_va_start(ap, fmt);
    n = vsnprintf(buf + *used, cap - *used, fmt, ap);
    __builtin_va_end(ap);
    if (n <= 0)
        return;
    if ((usize)n >= cap - *used)
        *used = cap;
    else
        *used += (usize)n;
}

usize gpu_proc_dump(char *buf, usize cap)
{
    usize used = 0;
    u32 virtio = 0;
    u32 ready = 0;
    u32 errors = 0;

    if (!buf || !cap)
        return 0;
    for (u32 i = 0; i < gpu_device_count; i++) {
        struct gpu_device *g = &gpu_devices[i];

        if (!strcmp(g->driver, "virtio-gpu"))
            virtio++;
        if (!strcmp(g->status, "ready"))
            ready++;
        if (g->error)
            errors++;
        gpu_append(buf, cap, &used,
                   "gpu%u vendor=%04x device=%04x driver=%s status=%s pci=%02x:%02x.%u class=%02x:%02x",
                   i, g->pci.vendor, g->pci.device, g->driver, g->status,
                   g->pci.bus, g->pci.slot, g->pci.func, g->pci.class_code,
                   g->pci.subclass);
        if (g->has_display)
            gpu_append(buf, cap, &used, " display0=%ux%u enabled=%u",
                       (unsigned)g->display_width,
                       (unsigned)g->display_height,
                       (unsigned)g->display_enabled);
        if (g->virgl)
            gpu_append(buf, cap, &used, " virgl=1 capset_version=%u capset_size=%u",
                       (unsigned)g->virgl_capset_version,
                       (unsigned)g->virgl_capset_size);
        if (g->virtio_fb)
            gpu_append(buf, cap, &used, " accel=virtio-2d fb=1");
        if (g->svga_pitch)
            gpu_append(buf, cap, &used,
                       " mode=%ux%u pitch=%u fb_offset=%u vram=%u fifo=%u fifo_caps=%x wc=%u accel=svga2-fifo",
                       (unsigned)g->display_width,
                       (unsigned)g->display_height,
                       (unsigned)g->svga_pitch,
                       (unsigned)g->svga_fb_offset,
                       (unsigned)g->svga_vram_bytes,
                       (unsigned)g->svga_fifo_bytes,
                       (unsigned)g->svga_fifo_caps,
                       g->svga_wc ? 1u : 0u);
        for (int b = 0; b < 6; b++)
            gpu_append(buf, cap, &used, " bar%d=0x%lx", b,
                       (unsigned long)g->bar_addr[b]);
        if (g->error)
            gpu_append(buf, cap, &used, " error=%s", g->error);
        gpu_append(buf, cap, &used, "\n");
    }
    gpu_append(buf, cap, &used, "gpus=%u virtio=%u ready=%u errors=%u\n",
               gpu_device_count, virtio, ready, errors);
    return used;
}

void gpu_damage(u32 x, u32 y, u32 w, u32 h)
{
    gpu_svga_damage(x, y, w, h);
    gpu_virtio_damage(x, y, w, h);
}
