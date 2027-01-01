#ifndef FREAX_GPU_H
#define FREAX_GPU_H

#include <freax/types.h>

/* Report a changed framebuffer rectangle to an active native GPU display
 * driver. The driver may deliver it to hardware asynchronously; a no-op when
 * no accelerated display driver is bound. */
void gpu_svga_damage(u32 x, u32 y, u32 w, u32 h);
bool gpu_svga_active(void);

void gpu_damage(u32 x, u32 y, u32 w, u32 h);

long vgpu_drm_ioctl(int fd, unsigned long cmd, unsigned long arg);
long vgpu_drm_mmap(u64 hint, u64 offset, u64 len, u64 prot, u64 flags);

int vgpu3d_available(void);

#endif
