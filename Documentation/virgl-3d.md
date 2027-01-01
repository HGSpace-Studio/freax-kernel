# VirGL 3D 与硬件 OpenGL 加速

Freax 通过 VirtIO GPU 的 VirGL 功能把 Mesa 的 OpenGL 渲染提交到 QEMU /
`virglrenderer` 与宿主 GPU，同时保留已有的 VirtIO GPU 2D 扫描输出和
VMSVGA（SVGA-II FIFO）通道。目标是在 QEMU/Q35 上让标准 Linux glibc +
Mesa 程序（包括 Minecraft 26.1 的 LWJGL）直接使用 `/dev/dri/renderD128`。

## 启动条件

QEMU 主机需要可用的 EGL/OpenGL 环境：

```sh
qemu-system-x86_64 -enable-kvm -cpu host -machine q35 -m 4G -smp 8 \
  -display egl-headless -vga std -device virtio-gpu-gl-pci \
  -drive file=freax-tty.img,if=none,id=boot,format=raw,snapshot=on \
  -device ide-hd,drive=boot,bus=ide.0
```

`-vga std` 让桌面继续使用快速的线性控制台帧缓冲，同时 `virtio-gpu-gl-pci`
只负责 VirGL 3D；也可以使用 `-vga none`，此时由 VirtIO GPU 2D 扫描输出
接管桌面帧缓冲（每次 `gpu_damage` 通过 `TRANSFER_TO_HOST_2D` +
`RESOURCE_FLUSH` 刷新脏矩形）。没有 `VIRTIO_GPU_F_VIRGL` 特性时驱动不会
创建 `/dev/dri`，GLFW 兼容层自动回退到 llvmpipe 软件渲染。

## 内核侧

代码位置：

- `drivers/gpu/virtio_gpu.c`：现代 VirtIO PCI 传输、控制队列 0、2D 扫描
  输出、VirGL capset（id 2）探测、3D 资源/命令提交与异步执行环。
- `drivers/gpu/virtgpu_drm.c`：Linux DRM render node 实现。
- `fs/devtmpfs.c`：仅当 `vgpu3d_available()` 为真时暴露 `/dev/dri/renderD128`。
- `fs/sysfs.c`：`/sys/dev/char/226:128/device` 拓扑，供 libdrm 枚举。
- `arch/x86_64/kernel/syscall.c`：字符设备 stat、ioctl 分发与 mmap 分发。

### 协议与资源

- 特性协商：`VIRTIO_GPU_F_VIRGL`（feature bit 0）。
- 能力集：`VIRTIO_GPU_CMD_GET_CAPSET`，要求 capset id 2、version 0；
  探测成功后打印 `[gpu] virtio-gpu virgl=1 capset_version=... capset_size=...`。
- 3D 请求：`RESOURCE_CREATE_3D`、`RESOURCE_ATTACH_BACKING`、`CTX_CREATE`、
  `CTX_ATTACH_RESOURCE`/`CTX_DETACH_RESOURCE`、`TRANSFER_TO_HOST_3D`、
  `TRANSFER_FROM_HOST_3D`、`SUBMIT_3D`、`RESOURCE_UNREF`，全部携带
  `VIRTIO_GPU_FLAG_FENCE` 和递增的 fence id。
- 资源 backing：每个资源在 ramfs 中建立 `/tmp/.vgpu-<id>` 共享内存文件，
  页面通过 `mm_mmap_file_at` 映射给用户态；attach backing 时合并连续物理
  页，避免 128MiB 级缓冲超过 QEMU 的 16384 个 sg 表项限制。
- 资源池：最多 512 个同规格已关闭资源进入池中复用，复用前清空 backing，
  并检查 `pending_seq <= completed_seq`，避免覆盖仍有异步绘制在途的资源。
  稳态下 Minecraft 的纹理/缓冲创建命中池，不再触发宿主 `RESOURCE_CREATE`
  往返。
- 命令缓冲：4MiB 大 DMA 缓冲用于同步命令与 capset 响应；另有 16 槽异步
  EXECBUFFER 环（每槽独立请求/响应描述符，desc 索引 8..39），`cmd_wait`、
  `TRANSFER_*` 与资源池驱逐前等待异步命令完成。完成判定扫描 used ring
  的 descriptor id，不依赖顺序计数。
- 环形索引：所有同步/批量/异步完成判断使用 16 位环绕安全的
  `vgpu_ring_reached()`。

### Linux DRM render node

- 设备：`/dev/dri/renderD128`，字符设备主/次设备号 226:128，权限 0666。
- sysfs：`/sys/dev/char/226:128/device/uevent` 提供
  `PCI_SLOT_NAME=0000:00:01.0` / `DRIVER=virtio_gpu`；`subsystem` 为指向
  `../../../../bus/pci` 的符号链接；另有 `vendor`/`device`/
  `subsystem_vendor`/`subsystem_device`/`revision` 和 `drm/renderD128`。
- 支持 ioctl：`VERSION`、`GEM_CLOSE`、`GET_CAP`、`SET_CLIENT_CAP`、
  `VIRTGPU_MAP`、`EXECBUFFER`、`GETPARAM`、`RESOURCE_CREATE`、
  `RESOURCE_INFO`、`TRANSFER_FROM`/`TRANSFER_TO`、`WAIT`、`GET_CAPS`、
  `CONTEXT_INIT`。
- `DRM_IOCTL_VERSION` 报告驱动 `virtio_gpu`；`SUPPORTED_CAPSET_IDs` 返回
  capset 2；`RESOURCE_CREATE` 使用完整 VirGL 格式 bpp 表估算缓冲大小，
  并支持 `RESOURCE_INFO` 查询与 `GEM_CLOSE` 回池。
- `mmap` 偏移编码为 `handle << PAGE_SHIFT`，映射到资源共享页。

## 用户态与运行时

- `tools/mkimage.py` 打包 glibc 运行时库（`libpthread`/`libdl`/`librt`/
  `libm`/`libgcc_s`/`libstdc++` 与 `/usr/lib/ld-linux-x86-64.so.2`），修复
  LWJGL 原生库加载。
- `runtime/minecraft/glfw_compat.c`：构造时探测 `/dev/dri/renderD128`，
  存在则选择
  `MESA_LOADER_DRIVER_OVERRIDE=virtio_gpu`、`GALLIUM_DRIVER=virgl`、
  `EGL_PLATFORM=surfaceless`；否则保持 llvmpipe。渲染缩放从
  `/mnt/mc/render_scale` 读取 1..8 的除数（默认 2），并输出帧率/swap
  遥测，方便性能验证。
- `usr/desktop.c` 与 `usr/lib/fxcomp.c`：桌面以 120Hz 合成并自适应唤醒
  活跃客户端；nearest 缩放使用定点步进，减少每帧合成开销。
- `drivers/block/ahci.c`：修复 AHCI BAR5 4KiB 对齐映射与 FLUSH CACHE EXT
  误置写位；在宿主严重过载时把命令等待上限放宽到 120s，避免慢 I/O 被误判
  为失败导致后续文件读取/类加载出错。

## 验证

```sh
python3 tests/virgl_3d.py      # VirGL 探测、/dev/dri、sysfs、/proc/gpu、ACPI 关机
python3 tests/virtio_gpu_fb.py # VirtIO GPU 2D 扫描输出与桌面截图
python3 tests/gpu_probe.py     # 现代 VirtIO GPU 控制队列
# Minecraft 26.1 VirGL 世界实测（本地 Minecraft 数据盘存在时运行）：
python3 tests/mc_virgl.py
# 默认 --wait 150 --linger 60；需要校验帧率时加 --min-fps 60
# （宿主空闲时目标为 60fps）
```

`tests/virgl_3d.py` 期望输出：

```text
virgl-3d: PASS renderD128=1 virgl=1 async=1
```

`tests/mc_virgl.py` 会在 QEMU `egl-headless -vga std -device
virtio-gpu-gl-pci` 下启动桌面与 Minecraft 启动器，quick-play 一个扁平测试
世界到出生点，读取 `[freax-glfw] frame fps=` 并 QMP 截屏到
`artifacts/virgl-3d/mc-virgl.ppm`。Mesa 端到端探针源码位于
`tests/virgl_egl_probe.c`（宿主 `gcc -O2 -static -o eglvirgl
tests/virgl_egl_probe.c -ldl` 生成，放入测试盘根目录，挂载到 `/mnt` 后执行
`/mnt/eglvirgl`），在 QEMU `egl-headless` 下实测输出
`GL_RENDERER=virgl (NVIDIA GeForce RTX 3050 Laptop GPU/PCIe/SSE2)`、
`GL_VERSION=4.2 (Core Profile) Mesa 26.3.1-arch3.5`、`PIXEL=255,0,0,255`、
`GLERR=0x0`；Minecraft 26.1 使用 `driver=virgl` 加载资源并进入世界。

### 性能结果

在宿主空闲（16 线程，无其他高负载 VM/编译/训练任务）时，QEMU 8 vCPU / 4G
`-display egl-headless -vga std -device virtio-gpu-gl-pci` 实测 Minecraft
26.1 扁平测试世界（`renderDistance:2`、`simulationDistance:5`、
`maxFps:260`、`/mnt/mc/render_scale=4` 即内部 240×135、桌面 4× nearest
放大）：

```text
python3 tests/mc_virgl.py --min-fps 60
mc-virgl: PASS virgl=1 joined=1 world_fps_max=118.5 steady_min=78.6 avg=37.7 samples=139
```

进入世界后的稳态 60 帧采样窗口持续在约 78–118 fps（超过 60fps 目标）；
资源加载/地形进入阶段仍有 22–46 fps 的过渡帧，不纳入稳态判定。Minecraft
菜单本身有 60fps 上限。验证时请关闭其他高负载 VM（Android 模拟器、Gradle
构建、训练任务）；若宿主内存/I/O 严重过载，帧率与块设备延迟会明显变差。
桌面缩放、帧遥测与 `tests/mc_virgl.py` 的 steady_min 判定可用于回归。
