# 引导 ABI 与引导器

## 唯一契约

`include/boot.h` 是内核与引导器共享的唯一来源，两侧都直接包含它，禁止复制字段。

- magic：`"FREAXBOT"`（结构体首 8 字节），镜像头 magic：`"FREAXIMG"`。
- `FREAX_BOOT_ABI_VERSION = 0x00010000`，主版本不同即拒绝启动。
- `total_size` 含全部 tag，8 字节对齐；`checksum` 为全结构 u32 累加必须为 0。
- tag 流以 `FREAX_TAG_END` 结束，未知 tag 按 `size` 跳过（前向兼容的唯一手段）。

## 交接状态

| 项目 | 值 |
|------|-----|
| RDI | `freax_boot_info` 物理地址 |
| RSI/RDX/其他 GPR | 0 |
| RFLAGS.IF | 0 |
| CR0 | PE=1, PG=1, WP=1, CD/NW=0 |
| CR4 | PAE=1, OSFXSR=1, OSXMMEXCPT=1 |
| EFER | LME=1, LMA=1, NXE=1, SCE=1 |
| CR3 | 引导器页表：直接映射 + 内核高位 + 低 4 GiB 恒等映射 |

内核在 `head.S` 中立即切换栈、清 BSS，并在 `boot_validate` 中逐项校验；任一项失败
都会把实际值写到 COM1 并停机（不得继续初始化）。

## UEFI 路径（bootloader/arch/x86_64/uefi）

1. `efi_main`（ms_abi）→ 关闭看门狗 → 初始化 COM1 → 打印版本与署名。
2. 定位 `LoadedImage->DeviceHandle` 上的 `SimpleFileSystem`，打开 ESP。
3. 按 `/freax/freax.cfg` → `/freax.cfg` → `/boot/freax.cfg` 顺序读取配置。
4. GOP 按 `gfxmode` 选模式（`auto` 取面板最佳模式），以纯色卡片、抗锯齿
   Noto Sans 位图字体（`bootloader/include/font_aa.h`，由
   `tools/gen_boot_font.py` 生成 small/body/title 三档）绘制引导菜单、
   默认项标记、倒计时与进度条；默认配置项为 `desktop`（`Freax Desktop`），
   上下键选择、Enter 启动，菜单不使用 Esc 启动/关闭。
5. 读取内核 ELF，校验 `.freax.image` 段（magic/abi），按 `PT_LOAD` 的 `p_paddr` 装载，
   `p_memsz - p_filesz` 清零。
6. 构建内存图（EFI 内存描述符翻译成 `freax_mmap_entry`），把内核、boot_info、
   initrd 所在的可用区切分为 `FREAX_MMAP_BOOTLOADER`。
7. 构建页表（恒等 0..4 GiB、直接映射、内核高位），`ExitBootServices` 最多重试 8 次。
8. `CR3 = pml4`，`RDI = boot_info 物理地址`，跳转内核入口。

页表与 boot_info 使用 `AllocatePool` 分配（不得使用 1 MiB 以下的裸内存：OVMF 会在
`ExitBootServices` 期间回收该区域，早期实现因此出现过切换 CR3 后取指缺页）。

## BIOS 路径（bootloader/arch/x86_64/bios）

```
LBA0        MBR        512 字节，读 LBA1..3 到 0x6000，校验 "FREX"，跳 0x6020
LBA1..3     stage1     362 字节，A20、LBA48 读 stage2（描述符在 0x6000 起 32 字节）
LBA5..      stage2     16 位：E820、RSDP、页表；64 位：ATA PIO 取内核、构建 boot info
LBA512..    内核       平铺镜像（objcopy -O binary），由 stage1 描述符指向
LBA2048..   FAT32 ESP  同时供 UEFI 与工具使用
```

- stage2 的 16 位部分在 0x8000 运行，64 位部分在 0x20000 运行，两者同一镜像拼接
  （`tools/mkstage2.py`，64 位部分固定偏移 0x18000）。
- RSDP 扫描：先读 `0x40:0x0E` 的 EBDA 段，再扫 `0xE000..0xFF00` 共 32 段，逐字节比对
  `"RSD PTR "` 并做 20 字节校验和。实现时发现 NASM 在 16 位下生成的
  `cmp dword [es:di]`（66h 前缀）在这台 SeaBIOS 上不可靠，改为逐字节比较。
- 页表固定放在 0x40000..0x49000：PML4、恒等 PDPT+4 个 PD、内核 PDPT+PD、直接映射 PDPT。
  内核高位映射要求 `PDPT[510]` 指向内核 PD（PML4[511] → PDPT[510] → PD[1]）。
- 长模式切换顺序：`lgdt` → `CR4.PAE` → `CR3` → `EFER.LME` → `CR0.PE|PG` → 远跳 64 位段。
- 磁盘访问用 ATA PIO（主通道），因此当前不支持仅暴露 USB/CD 的启动设备。

## 配置语法（freax.cfg）

```
default=desktop          # 序号或 menuentry id；发布镜像默认进入桌面
timeout=5                # 秒；0 不自动启动
gfxmode=auto
theme=default
menuentry "标题" --id=freax {
    kernel /freax/freax.elf root=tmpfs rw console=tty0
    initrd /freax/initramfs.cpio
    options abi=1
}
```

解析失败时 `E01` 报错并给出行号，随后回退到内置默认项（不静默启动）。

## 错误码

E01 配置解析 / E02 内核不存在 / E03 镜像格式 / E04 校验 / E05 ABI 不匹配 /
E06 内存不足 / E07 区段重叠 / E08 页表 / E09 ExitBootServices / E10 文件系统 /
E11 图形 / E12 CPU / E13 initrd / E14 Secure Boot。