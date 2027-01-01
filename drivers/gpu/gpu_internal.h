/* SPDX-License-Identifier: Apache-2.0 */
/*
 * FREAX GPU hardware detection and internal driver interfaces.
 *
 * Active Freax kernel GPU display drivers: vmware_svga.c (SVGA-II/VMSVGA),
 * virtio_gpu.c (VirtIO GPU control plane), with full backends in
 * drivers/gpu/freax-gpu/.
 */
#ifndef FREAX_DRIVERS_GPU_INTERNAL_H
#define FREAX_DRIVERS_GPU_INTERNAL_H

#include <freax/types.h>
#include <freax/pci.h>

#define GPU_MAX_DEVICES 8

struct gpu_device {
    struct pci_dev pci;
    const char *driver;
    const char *status;
    const char *error;
    bool known_id;
    bool has_display;
    u32 display_width;
    u32 display_height;
    u32 display_enabled;
    u32 scanouts;
    u32 svga_pitch;
    u32 svga_fb_offset;
    u32 svga_vram_bytes;
    u32 svga_fifo_bytes;
    u32 svga_fifo_caps;
    bool svga_wc;
    bool virgl;
    bool virtio_fb;
    u32 virgl_capset_version;
    u32 virgl_capset_size;
    bool bar_io[6];
    u64 bar_addr[6];
};

extern struct gpu_device gpu_devices[GPU_MAX_DEVICES];
extern u32 gpu_device_count;

/* FREAX GPU display-device family selection. */
const char *gpu_driver_family(const struct pci_dev *pci, bool *known_id);

/* Modern VirtIO PCI control-queue probe for a virtio-gpu display device. */
int gpu_virtio_probe(struct gpu_device *gpu);
void gpu_virtio_damage(u32 x, u32 y, u32 w, u32 h);
int vgpu3d_submit(const void *req, u32 req_len, u32 expect, void *resp,
                  u32 resp_cap, u32 *resp_len_out);
int vgpu3d_submit_user(const void *req, u32 req_len, const void *user_tail,
                       u32 tail_len, u32 expect);
int vgpu3d_submit_user_nofence(const void *req, u32 req_len,
                               const void *user_tail, u32 tail_len, u32 expect);
int vgpu3d_submit_async_user(const void *req, u32 req_len,
                             const void *user_tail, u32 tail_len,
                             u32 expect, u32 *seq_out);
int vgpu3d_wait_async(u32 timeout_ms);
int vgpu3d_wait_seq(u32 seq, u32 timeout_ms);
u32 vgpu3d_poll_completed(void);
int vgpu3d_submit_batch(const void *const *reqs, const u32 *lens,
                        u32 count, u32 expect);
u32 vgpu3d_max_request(void);
int vgpu3d_available(void);

/* VMware SVGA-II / VirtualBox VMSVGA framebuffer and FIFO driver. */
int gpu_svga_probe(struct gpu_device *gpu);

#endif
