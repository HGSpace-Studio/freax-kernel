# FREAX GPU

Freax 官方 GPU 驱动板块源码树，包含 SVGA、VirtIO/VirGL、Intel、AMD 与 NVIDIA 后端实现。

当前 Freax 内核启用的驱动位于 `drivers/gpu/`：

- `vmware_svga.c`：SVGA-II / VirtualBox VMSVGA 显示与 FIFO 驱动
- `virtio_gpu.c`：VirtIO GPU 控制面探测
- `gpu_core.c` / `gpu_ids.c`：GPU PCI 枚举与 `/proc/gpu`

本目录保存 FREAX GPU 完整后端源码，供后续 2D/3D 加速、实体机显卡与 VirGL 路线继续接入。
