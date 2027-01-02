# Freax 内核架构概览

README 记录当前项目版本。本文介绍源码结构和需要谨慎维护的接口。路线图和早期阶段说明是历史记录，不能用来判断当前功能状态。

## 设计

Freax 是面向 x86_64 的宏内核，内核和引导器使用 freestanding C/C++ 与汇编构建。源码树包含调度、SMP、内存管理、VFS、网络、驱动和用户 ABI 兼容层。系统采用自有引导交接结构与版本化 FX ABI；修改交接结构或 ABI 编号前，必须检查 `include/boot.h`、`include/uapi/` 和 `Documentation/abi/` 的对应快照。

## 虚拟地址

地址常量和映射规则以当前实现为准，重点查看 `arch/x86_64/mm/`、`include/freax/mm.h` 与链接脚本。历史说明中的固定物理地址和映射范围可能随引导器和内存管理器调整，不应作为新代码的唯一依据。

## 启动路径

UEFI 使用 `BOOTX64.EFI`，BIOS 使用 MBR、stage1 与 stage2。引导器校验配置并载入内核 ELF，建立初始页表，填充 boot info 后跳入内核入口。内核入口清理 BSS、建立早期控制台和 CPU/中断状态，再初始化内存管理、驱动与其他子系统。

完整顺序会随配置改变。增加初始化依赖时，更新对应子系统说明，并核实 `init/` 下的调用顺序；不要仅凭这段概述判断某个设备或服务已启用。

## 目录导航

| 路径 | 内容 |
|---|---|
| `include/boot.h` | 引导器和内核共享的 boot info 定义 |
| `include/freax/`、`include/uapi/` | 内核接口和用户 ABI 头文件 |
| `arch/x86_64/` | 启动、异常、中断、CPU 与页表代码 |
| `bootloader/` | UEFI 和 BIOS 引导器 |
| `kernel/`、`mm/` | 核心服务、调度和内存管理 |
| `fs/`、`block/`、`net/`、`drivers/` | 文件系统、块设备、网络和驱动 |
| `tools/`、`scripts/` | 构建、镜像、配置与维护工具 |
| `Documentation/abi/` | FX ABI 版本说明、差异和 JSON 快照 |

## 维护约束

- 验证 boot info 后再访问其中的字段；修改其布局需保持引导器和内核同步。
- 更新 ABI 时保持已发布调用编号稳定，并配套更新人类可读文档与 JSON 快照。
- 页表、SMP、中断和锁修改需要考虑每 CPU 状态与并发访问。
- 以当前代码和可复现检查为准。路线图、版本说明和早期阶段文档是历史记录，可能落后于实现。

构建命令见 [构建与检查](build-and-test.md)，贡献规范见仓库根目录的 [CONTRIBUTING.md](../CONTRIBUTING.md)。
