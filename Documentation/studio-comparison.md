# Freax 与 XJ380 / NAOS（Aether）横向对比与改进结论

日期：2027-01-02  
版本基线：Freax 1.1.0（FX ABI 1.17）

本对比只采用可核实的仓库源码、公开文档与已复测门禁；XJ380 正式版为闭源系统，公开仓库主要是
`xingji-studio/OpenXJ380` 内核骨架，外部媒体数据和功能清单无法逐项复核，因此不对其做无依据的跑分
或“全面超过”结论。

## 对比对象与资料来源

- **Freax**：本仓库与 `HGSpace-Studio/freax-kernel`。
- **XJ380**：XINGJI Studio 的闭源 x86_64 操作系统；公开的 `OpenXJ380` 提供 UEFI 引导、单体内核、
  XAPI、可加载模块（E1000、xHCI、lwIP）、Socket ABI（键鼠/帧缓冲/电源/系统调用钩子），README 明确说明
  GUI 已于 2026-08-04 从公开仓库移除。Freax 早期已按其同款路线实现 FINUX Linux ABI，并移植了
  XJ380 风格的 Intel 8260 Wi-Fi 驱动实现。公开官网/视频信息缺少官方可复现跑分与完整硬件矩阵。
- **NAOS / Aether**：本地参考源码 `aether-refs/{aether,na-kernel,naos,lcompat}`，以及公开仓库
  `aether-os-studio/{aether,na-kernel,naos}`。
  - Aether：微内核（共享内存 IPC / ambus）+ 多架构（x86_64、aarch64、riscv32/64）；
    `drivers/lcompat` 通过 LKL/lcompat 在用户态运行 Linux 驱动源码，已接入 Intel `iwlwifi`、
    Realtek `rtw88`（USB）、NVIDIA open GPU、virtio-gpu、USB/net/wireless/genl 适配；用户态可构建
    Arch Linux 根文件系统，支持 pacman 与 KDE Plasma/Wayland。
  - NAOS / na-kernel：多架构（x86_64、aarch64、riscv64、loongarch64）；内核 + 安全 Rust 模块
    （`na-std`）、uACPI、cgroup/BPF、VFS、可加载 NVMe/virtio-blk/USB MSC/ext/fat、virtio-gpu DRM、
    HID/hub/e1000/rndis/virtio-net、legacy/virtio-sound、lwIP netserver；用户态编排 Void Linux /
    NixOS 根文件系统。

## 分项对比

| 维度 | Freax 1.1.0 | XJ380（公开信息 + 已移植部分） | NAOS / Aether |
|---|---|---|---|
| 内核架构 | x86_64 单体内核，C/C++，完整集成内核线程/调度/驱动/FS | 单体内核、UEFI、xAPI、可加载模块（公开 OpenXJ380 无 GUI） | Aether 微内核 + 多服务；na-kernel 宏内核 + 可加载 Rust/C 模块，多架构 |
| 架构支持 | x86_64 | x86_64 | x86_64 + aarch64 + riscv64 (+ loongarch64 in na-kernel) |
| 隔离/稳定性设计 | 单内核；黑屏崩溃自动修复/强制重启、`/proc/health`、94 错误码、TLB 重发加固；仍依赖共享地址空间 | 闭源，公开仓库体现模块化内核；缺少可复核压力数据 | 微内核隔离更好；Rust 模块降低内存错误；LKL 把 Linux 驱动隔离到用户态进程 |
| Linux 软件兼容 | 自研 FX ABI + FINUX Linux ABI：动态 glibc、X11/core、Minecraft 26.1、QQ、Linux 命令行程序 | 采用 Linux 兼容路线（Freax 文档记录为“同款路线”），官方完整能力未公开验证 | 原生 POSIX + Linux 根文件系统/驱动兼容；Aether 可直接使用 Arch 用户态与 LKL 驱动 |
| 桌面/GUI | 自研 StardustUI（Material 3 × Fluent）完整桌面：开始菜单磁贴、窗口/任务栏/锁屏/右键菜单/Files/Office/PDF/浏览器/游戏等 | 闭源原生 GUI；公开 OpenXJ380 不含 GUI | Aether/NAOS 依赖 Linux 桌面会话（KDE Plasma/Wayland、XFCE 等），不自研完整桌面套件 |
| 图形/GPU | 原生 VMSVGA 2D、VirtIO GPU 2D、**VirGL 3D + Linux DRM render node `/dev/dri/renderD128`**；Mesa EGL 实测 RTX 3050 `GL_RENDERER=virgl`、GL 4.2；实体机 Intel/AMD/NVIDIA GPU 驱动未完成 | 公开仓库未包含完整 GPU/3D 栈细节 | Aether 通过 LKL 接入 NVIDIA open kernel modules、virtio-gpu DRM；NAOS 有 virtio-gpu DRM；实体机驱动覆盖有限 |
| 无线网卡 | 原生 XJ380 风格 Intel 8260 驱动（固件启动、扫描、802.11 关联、WPA2-PSK CCMP、wlan0 数据面）；新增 Intel 8265 固件/模型支持；MT7922 已完成固件/扫描 bring-up，关联/WPA 仍待实现；其余芯片探测+固件表 | 已提供 Intel 8260 同路线驱动源码（Freax 已移植） | `iwlwifi`（Intel）+ `rtw88`（Realtek USB）经 LKL/lcompat 接入，覆盖面和复用 Linux 驱动能力明显更广 |
| 网络/其他硬件 | e1000e/igb/rtl8139/rtl8168/virtio-net、USB ECM/RNDIS、蓝牙 HCI 扫描、AHCI/NVMe/ATA/virtio-blk、xHCI/HID/存储、AC97/HDA/SB16/ES1371/PC speaker、ACPI EC/电池/S5 | 公开 OpenXJ380 含 E1000、xHCI、lwIP 模块 | Aether/NAOS 驱动树覆盖多架构，含 USB/声音/DRM；可借 LKL 使用 Linux 驱动 |
| 应用生态 | 内置大量原生应用（Files、Terminal、Editor、Office、PDF、Photos、Media、Wonder、Minecraft 启动器、QQ 兼容、Chess、Calendar、Calculator、Store 等），开箱即用 | 闭源系统，应用生态以官方发布为准，无法逐项复核 | 通过 Arch/Void/Nix 根文件系统获得大量 Linux 软件；但原生自研应用少 |
| 虚拟化/游戏 | QEMU/KVM q35 + OVMF + KVM 全硬件加速；VirtualBox 7.2（VMSVGA/AC97/e1000e/xHCI）；Minecraft 26.1 经 VirGL 实测稳态 78–118fps；VBox 修复 AHCI SATA 复位/等待竞态与桌面帧截止漂移 | 公开资料有限，缺少可复现的同环境对比 | 主要面向 QEMU/virtio 与多架构开发板，桌面游戏性能非重点 |
| 构建/许可/规模 | 自包含 Ninja/Makefile + Python 镜像工具；系统与内核仓库 MIT；`git ls-files` 约 3582 文件，核心源码约 31 万行（不含第三方/生成物） | OpenXJ380 公开内核骨架；完整系统闭源 | Aether 约 1171 个源码文件/20 万行（本地参考不含拉取的 Linux 驱动/根文件系统）；Aether Apache-2.0 等，NAOS 多组件许可 |
| 可验证性 | 大量 `tests/*.py` 门禁与 artifacts 证据；但实体机 HCL 仍为 0/3 | 缺少公开可复现官方指标 | 有构建/测试与真实镜像，但同样依赖具体硬件配置 |

## 结论

1. **Freax 的强项**是“自带完整桌面与软件栈”的一体化体验，以及虚拟化下的硬件加速：VirGL 3D、Minecraft
   原生运行、VMSVGA/AHCI/NVMe、FINUX Linux ABI（glibc/X11）和完整的自研 UI/应用生态。对普通用户，
   QEMU/VBox 中启动后即可直接操作桌面、文件、办公、浏览器、QQ、Minecraft，这是 Aether/NAOS 当前
   “内核 + Linux 根文件系统”路线没有提供的完整度。
2. **Freax 的主要缺陷**在于：
   - 硬件驱动覆盖面仍窄：没有 LKL/lcompat 复用 Linux 驱动的能力，实体机 GPU（Intel/AMD/NVIDIA）、
     更多 Wi-Fi/USB/触摸板/声卡 DSP 驱动未完成；MT7922 只有 bring-up/scan，不能 WPA2 关联。
   - 仅支持 x86_64，缺少 Aether/NAOS 的多架构与微内核/Rust 模块级隔离。
   - 真实硬件验证（HCL）为 0/3，公开对比只能基于 QEMU/VirtualBox 与源码事实。
   - Linux ABI/驱动兼容深度低于 NAOS/Aether 的 Linux 根文件系统 + Linux 驱动方案，第三方软件适配
     仍会遇到缺失的 Linux ioctl/driver 语义。
3. **本次已按缺陷优先落地**：
   - VirtualBox 下 QQ/Minecraft 卡顿/崩溃：修复 AHCI SATA 端口 COMRESET/引擎时序与命令完成等待竞态，
     VBox 上 QQ 与 Minecraft 数据盘由“60 秒后单盘/经常缺失”变为 0.3 秒内双盘挂载；修复桌面活动
     客户端帧截止时间漂移导致的冻结；为 Mesa 着色器缓存创建 `.cache/mesa_shader_cache` 并限流
     路径解析失败日志，减少启动抖动。
   - 桌面：去掉常驻图标底板，左对齐 Windows 7/10 风格网格、悬停/选中高亮、白底蓝箭头角标、右键
     “自动排列图标”，并新增可交互 Web Demo `demo/desktop-1.1.0/`。
   - 无线网卡：保留 XJ380 同源 Intel 8260 全功能驱动，新增 Intel 8265 设备 ID/模型/固件与探测分支；
     统一驱动加载路径支持 `/lib/firmware` 与 home 持久化固件。
   - 稳定化：修复 TLB shootdown 发布/确认顺序竞态，继续使用 CR3/INVLPG 同步；后续路线是把
     LKL/lcompat 作为用户态驱动进程或补齐 MT7922/Realtek 关联层，并用实体机建立 HCL 门禁。
