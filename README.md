# freax-kernel

![Freax](assets/branding/freax-lockup-horizontal-1600.png)

Freax 内核源码仓库：自研 x86_64 宏内核（调度、SMP、内存管理、VFS、网络协议栈、驱动与 ABI 兼容层）。
当前版本 **1.1.0**，FX ABI **1.17**。

完整系统 Freax 为闭源项目；本仓库仅公开内核源码。  
开发者：Freax Team / HGSpace Studio  
完整系统仓库（私有）：https://github.com/HGSpace-Studio/Freax-operating-system

## 2026-12-31 内核更新

- **全新 Freax 标识**：完整 F（象牙白）+ 右下半个 X（朱红折角）叠合，无圆环印章；
  内核开机画面与 panic 品牌横幅已切换到该标记，源码见 `arch/x86_64/kernel/console.c`
  与 `assets/branding/`（SVG/PNG 与设计说明）。
- **统一黑屏崩溃界面**：内核 panic 使用纯黑屏，固定文案
  `Your system has encountered a problem :(`，错误码前带 `kernel ` 前缀
  （例如 `kernel FX-CPU-2002`、`kernel FX-PANIC-9999`）；串口同步输出
  `Freax kernel panic`、前缀错误码与完整寄存器/调用栈。用户态桌面守护崩溃同样为黑屏，
  错误码前带 `System ` 前缀（`FX-USER-6050..6056`）。用户态崩溃先由桌面守护自动重启修复
  最多 3 次，仍失败则黑屏并 6 秒倒计时自动强制重启，按键可立即重启；与内核黑屏保持同一套
  视觉与日志规范。
- **错误码目录**：内核停点与用户态崩溃码见 `Documentation/error-codes.md` 和
  `Documentation/error-codes.tsv`；黑屏界面说明见 `Documentation/crash-screen.md`。
- **VirtIO GPU VirGL 3D 硬件加速**：`drivers/gpu/virtio_gpu.c` 完成 VIRTIO_GPU_F_VIRGL 协商、
  capset 2 查询、3D 资源/上下文、ramfs backing 连续页合并、资源池与 16 槽异步 EXECBUFFER 环；
  `drivers/gpu/virtgpu_drm.c` 提供 Linux DRM render node `/dev/dri/renderD128`（226:128、sysfs
  拓扑、DRM ioctl 与共享页 mmap）；启用时 `/proc/gpu` 输出 `virgl=1 capset_version=... capset_size=...`。
  Mesa 实测 `GL_RENDERER=virgl` 与像素读回正确，Minecraft 26.1 进入扁平测试世界稳态 78–118fps（超过 60fps 目标），详见 `Documentation/virgl-3d.md`。
- **崩溃反馈仓库**：https://github.com/HGSpace-Studio/Freax-erro 接收新错误码、
  遗漏场景、复现步骤与串口日志；官网文章区同步维护全部错误码说明。
- **配套系统桌面**：Freax 用户态接入 StardustUI 原生运行时（`usr/lib/stardust.*`），扩展
  Flutter-style Material 3 组件（胶囊按钮/FAB/Snackbar/ListTile/AppBar/颜色插值），与
  Fluent 控件混用并完成桌面重设计（新任务栏/X11 圆角窗口 chrome/开始菜单/锁屏/桌面快捷方式 v4）；
  用户态崩溃自动修复 3 次失败后黑屏 6 秒倒计时强制重启。说明见完整系统仓库
  `Documentation/stardust-ui.md`。
  1.1.0 桌面进一步升级为浅色玻璃风格：顶部玻璃控制栏集成 Freax 开始按钮、九点全部应用下拉面板、
  文件/设置/终端/进程/关于、网络/音量/输入法与 CPU/MEM/NET/时钟；开始菜单从顶栏展开；底部半透明任务栏
  默认自动隐藏、仅显示已打开应用并支持曲线收缩最小化；窗口右上角 Windows 风格最小化/最大化/关闭三键；
  右键菜单多层玻璃与图标芯片美化；
  交互式演示见 `demo/desktop-1.1.0/index.html`。

## 构建

内核 ELF 构建需要 Python 3、GNU Make 和 `x86_64-elf` 交叉工具链。默认工具链前缀为
`~/.local/x86_64-elf/bin/x86_64-elf-`。

```sh
make defconfig
make -j"$(nproc)" build/freax.elf  # 只构建内核 ELF
make check                         # 静态检查，不启动内核
```

完整镜像构建还需要 NASM、clang、lld-link 和镜像工具。当前源码树缺少 `bootloader/` 目录，所以 `make all` 不能完成镜像构建；xmake 默认目标仅尝试构建内核 ELF。安装 xmake 后也可使用 `xmake kernel`、`xmake check` 等入口；Make 仍是底层构建实现。测试的 QEMU 启动边界和 Git 工作流见
[构建与检查指南](Documentation/build-and-test.md)。架构介绍见
[架构概览](Documentation/00-architecture.md)，提交流程见 [CONTRIBUTING.md](CONTRIBUTING.md)。

## License

The freax-kernel repository and the full-system repository are released under the MIT License. See
[LICENSE](LICENSE) for the full terms.
Third-party components under `third_party/` remain governed by their own
licenses and notices; their LICENSE/NOTICE files are preserved.
