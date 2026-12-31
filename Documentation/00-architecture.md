# Freax 内核总览

版本：v0.1.0（freax-kernel-v0.1.1）
代码名：Freax

## 形态

Freax 是自研 x86_64 宏内核。当前里程碑对应《FreaxKernel.txt》的**阶段 0：可启动骨架**，
并已提前落地部分阶段 1 的基础设施（中断、时钟、panic 回溯）。

内核不使用任何第三方内核代码，不链接 libc，运行在 `-ffreestanding` 环境。

## 虚拟地址布局

| 区域 | 虚拟地址 | 物理映射 | 页大小 |
|------|----------|----------|--------|
| 直接映射 | `0xFFFF8000_00000000` | 全部 RAM 与低 4 GiB MMIO | 2 MiB |
| 内核镜像 | `0xFFFFFFFF_80000000` | 镜像物理基址（默认 0x200000） | 2 MiB |

内核镜像的虚拟地址与物理地址关系固定为 `virt = 0xFFFFFFFF80000000 + phys`，
因此 `__pa_kernel(x) = x - 0xFFFFFFFF80000000`。引导器与内核都必须遵守该关系。

## 启动时序

```
Bootloader (UEFI BOOTX64.EFI / BIOS MBR+stage1+stage2)
  -> 校验 freax.cfg、装载 ELF、构建 freax_boot_info
  -> 建立初始页表（恒等 + 直接映射 + 内核高位），CR3 切换
  -> RDI = boot_info 物理地址，跳转 0xFFFFFFFF80200000
kernel _start
  -> 清 BSS、独立栈、校验 boot info（magic/abi/size/checksum）
  -> 早期串口 + VGA/帧缓冲控制台
  -> GDT/TSS -> IDT/PIC -> memblock/buddy/slab -> 重建页表
  -> TSC 校准 + PIT tick -> 摘要输出 -> 进入 idle
```

详细数据流见 `Documentation/boot.md`、`Documentation/memory.md`、`Documentation/interrupts.md`。

## 目录

```
include/boot.h            引导 ABI（内核与引导器共享的唯一权威定义）
include/freax/            内核内部头（types/printk/mm/time/spinlock/...）
arch/x86_64/boot/         入口汇编、链接脚本、boot info 解析
arch/x86_64/kernel/       GDT/IDT/异常、串口、控制台、CPU、栈
arch/x86_64/mm/           页表重建
mm/                       memblock、buddy、slab
kernel/printk             printk 环形缓冲与控制台注册
kernel/panic.c            异常分发、panic 屏、帧指针回溯
kernel/locking            自旋锁/读写锁
kernel/timer              TSC 校准与 tick
lib/                      字符串、格式化
init/main.c               kmain 与初始化顺序
bootloader/               UEFI 与 BIOS 两套自研引导器
tools/                    镜像构建、字体生成
tests/                    QEMU 冒烟测试
```

## 初始化顺序约束

1. `boot_validate` 必须早于任何依赖 boot info 的代码。
2. `mm_init` 依赖 boot info 的内存图，必须先于 `paging_init`（页表重建需要 memblock 查询）。
3. `paging_init` 必须早于任何可能访问 >4 GiB 或 MMIO 的代码。
4. `gdt_init`/`idt_init` 必须在启用中断前完成；当前 `sti` 只在 `kmain` 末尾出现一次。
5. `slab_init` 依赖 buddy，`kmalloc` 在 slab 未初始化时会自动初始化一次。

## 已知边界（v0.1.0）

- 仅 BSP 运行；AP 启动（INIT-SIPI-SIPI）与 LAPIC/IOAPIC 未接入，`cpu cores` 取自 CPUID。
- 没有进程、VFS、文件系统、网络；内核在初始化后进入 idle。
- BIOS 引导器使用 ATA PIO 从保留区读取内核平铺镜像，FAT32 读取仅在 UEFI 路径（固件 FAT 驱动）。
- 帧缓冲中文字形只内置署名所需的 刘/洪/旭 三字。
- 引导器未实现 Secure Boot 校验、PNG 主题、模块签名。

差距清单与下一阶段计划见 `Documentation/roadmap.md`。