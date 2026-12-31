# 构建、镜像与测试

## Ninja 构建

主构建系统是 Ninja。先生成 `build.ninja`：

```sh
python3 tools/fxgen.py
ninja
```

常用目标：

```sh
ninja kernel       # 只编内核
ninja bootloader   # 只编引导器
ninja image        # 完整镜像
ninja test         # 全量测试
ninja test-apps    # 原生应用验收
ninja clean        # 清理构建产物
```

`tools/fxgen.py` 扫描 `arch init kernel mm lib fs block net drivers security ipc crypto`、
引导器和用户态源码，生成编译、链接、模块签名、trampoline、镜像和测试规则。
增量构建由 Ninja 依赖图驱动；无改动时 `ninja` 直接返回 `no work to do`。
Makefile 保留为兼容入口，不再是主构建路径。

## 工具链

| 组件 | 期望 | 说明 |
|------|------|------|
| 目标 triple | `x86_64-elf` | 无 libc、无宿主依赖 |
| 编译器 | `x86_64-elf-gcc` | Makefile 默认前缀 `$(HOME)/.local/x86_64-elf/bin/x86_64-elf-` |
| 汇编 | `x86_64-elf-as`、NASM | 内核用 GAS，引导代码用 NASM |
| 链接 | `x86_64-elf-ld` | 内核 `elf64-x86-64`，UEFI `i386pep` |
| UEFI 编译 | `clang --target=x86_64-pc-win32` + `lld-link` | 见下方说明 |

`scripts/build-toolchain.sh` 会构建 binutils 与 gcc（`--target=x86_64-elf`）。

本机已安装到 `$HOME/.local/x86_64-elf`：binutils 2.43.1 + gcc 14.3.0
（`make` 默认使用该前缀）。

**宿主兼容性说明**：宿主 GCC 16.2 无法直接编译 GCC 14.3（libstdc++ 的
`toupper`/`tolower` 宏冲突、libcody 的 `u8""` 字面量冲突），因此用 clang 23
作为宿主编译器完成构建：

```
../gcc-14.3.0/configure --target=x86_64-elf --prefix=$HOME/.local/x86_64-elf \
    --enable-languages=c --without-headers --disable-shared --disable-threads \
    --disable-libssp --disable-libquadmath --disable-libatomic --disable-libgomp \
    --disable-libstdcxx --disable-werror --disable-bootstrap CC=clang CXX=clang++
make -j4 all-gcc && make all-target-libgcc
make install-gcc install-target-libgcc
```

若交叉编译器缺失，`make CROSS=` 会退回宿主 gcc（freestanding 编译，产物一致）。

**UEFI 说明**：GNU ld 的 `i386pep` 输出会被 OVMF 以 `Unsupported` 拒绝（libloadimage
不认该 PE 布局），因此 UEFI 应用改用 `clang -target x86_64-pc-win32` +
`lld-link /subsystem:efi_application` 生成 PE32+，已实测可被 OVMF 加载。
（文档中 `objcopy -O efi-app-x86_64` 的目标在 binutils 2.4x 已移除。）

## 常用命令

```
make defconfig          # 生成 .config 与 include/generated/autoconf.h
make                    # 编译内核 + 引导器 + 生成 freax.img
make CROSS=             # 用宿主 gcc 构建（交叉工具链缺失时）
make test               # 双固件启动、签名、内存和安全负例；产物写入 artifacts/
make clean
```

## 镜像布局（freax.img，256 MiB）

| LBA | 内容 |
|-----|------|
| 0 | MBR（引导代码 ≤446 字节 + 分区表，0x0C FAT32 LBA，可启动标志） |
| 1..3 | stage1（362 字节，含 "FREX" 私有描述符） |
| 5..324 | stage2（16 位 + 64 位拼接，160 KiB） |
| 512.. | 内核平铺镜像（BIOS 路径直接读取） |
| 2048.. | FAT32 ESP：`/EFI/BOOT/BOOTX64.EFI`、`/freax/freax.elf`、`/freax/freax.cfg` |

镜像由 `tools/mkimage.py` 生成：先写裸分区与引导区，再用 `mkfs.fat` 建立 FAT32
并 `mcopy` 文件，最后 dd 回镜像。

## 运行

```
# UEFI
qemu-system-x86_64 -bios /usr/share/OVMF/x64/OVMF.4m.fd \
  -drive format=raw,file=freax.img -m 2G -serial stdio

# BIOS
qemu-system-x86_64 -drive format=raw,file=freax.img -m 2G -serial stdio

# 调试
qemu-system-x86_64 -S -s -drive format=raw,file=freax.img -m 2G
gdb -ex 'target remote :1234' build/freax.elf
```

本机没有 `/usr/share/OVMF/OVMF.fd`，实际路径为 `/usr/share/OVMF/x64/OVMF.4m.fd`，
`tests/run_tests.sh` 会自动探测。

## 测试

`make test` 包含 `tests/run_tests.sh` 的双固件启动测试，另运行模块签名向量与
负例、uptime、ktest、slab 双重释放、内核页权限、用户地址、syscall 白名单、
capability、固定策略和 PID namespace 生命周期负例。`bash tests/run_tests.sh`
仅运行双固件启动子集。阶段出口另见 `tests/level_L10.sh`（含四核 3600 秒 soak）、
`tests/level_L11.sh`、`tests/level_L12.sh` 和 `tests/level_L13.sh`；后者当前
仍要求尚未合入的随机源正反例，不能把 `make test` 通过当成 L13 通过。

桌面/FXUI 回归运行 `bash tests/ui_gate.sh`。它串行检查 Linux 风格 open/trunc、图形
UEFI boot menu、桌面、内嵌应用、FXUI 计算器/笔记/画廊、设置中心、商店、`.fxpkg`
双击安装器、KDE 配色/全局主题 ZIP 与 tar.gz 双击导入、文件管理器滚动/重命名/删除确认、
FX11、Office、FDP、文件持久化和 SDK
示例，并校验 ABI 1.15 快照及自 v13 以来的追加式编号；日志写入
`artifacts/ui-gate/<UTC>/`。
该门禁不替代真机、长时间 soak 或完整发布门禁。

KDE 主题导入回归使用真实 `.colors`、ZIP 全局主题和 tar.gz 全局主题，覆盖双击窗口、
配色热重载、PNG 壁纸、Plasma 布局跳过、路径穿越拒绝与配置持久化；宿主存在
`/usr/share/color-schemes/BreezeDark.colors` 时还会导入该真实 KDE 配色并重启桌面复验。
导入器支持 `.colors`、`.zip`、`.tar.gz`、`.tgz` 和 PNG；JPEG/交错 PNG 等不支持的壁纸
会跳过，Plasma widget 与布局不会当成本机应用执行。

**前置检查**
- 镜像存在性；对 `freax.img` 做 flock 独占锁预检，被其他 QEMU 占用时直接失败；
- 脚本内 `trap` 保证退出时终止 QEMU、删除 monitor socket。

**流程**
1. 启动 QEMU（`-snapshot`，不污染镜像），串口写入 `artifacts/<case>/serial.log`；
2. 约 13 秒后通过 monitor socket 执行 `screendump artifacts/<case>/screen.ppm`。

**串口断言（tests/check_log.py，全部为数值/字段级校验）**
- banner：`Freax 0.1.8-dev (freax-kernel-v0.1.8-dev)`、`Powered by Freax Team / HGSpace Studio`；
- ABI：`abi=1`、`boot-abi=0x00010000`；
- 内存：total 落在 [2000,2100] MiB、usable > 0、0 < free <= usable、
  free > usable/2；
- `cpu cores` 等于期望值、`firmware` 与用例一致、`framebuffer` 与用例一致；
- 必须出现 `boot complete`，且不含 `kernel panic`。

**截图断言（tests/check_screen.py）**
- 截图存在且 mtime >= 本次运行开始时间（防伪造/复用旧图）；
- 放大后交给 tesseract OCR（可用语言自动降级），断言文本含 `FREAX` 与 `HOMBLE`；
- 禁用词表（Linux/GNU/Ubuntu/Debian/Fedora/BSD/Windows/Microsoft/Minix/HarmonyOS）
  与水印词（QEMU）逐词边界匹配，CPU 型号行豁免（QEMU Virtual CPU 是内核探测结果）；
- 缺失截图直接 FAIL。

**时钟门禁（tests/time/check_uptime.py）**
- 连续 5 次启动（UEFI/BIOS 交替），采样 1 Hz 心跳 `[hb] uptime_ms=`
- 用宿主单调时钟测量相邻心跳间隔，与内核自报间隔求比值
- 判据：每次比值落在 0.95–1.05，任一越界即失败

**内核自检（tests/run_ktest.sh + kernel/ktest.c）**
- 以 ktest 菜单项启动（UEFI，BIOS 路径暂未接配置解析）
- 当前 69 项断言：bootinfo/tag 遍历、memblock、buddy、slab、时间、printk、
  内核和模块页权限/直映别名、旧用户 mm 可见性、调度、1000 行日志压力
- 日志压力判据：`max_irqoff_ns < 50us` 且 `tick_loss < 5%`

**产物**
每个用例目录包含：`serial.log`、`screen.ppm`、`screen.png`、`log-check.json`、
`screen-check.json`（含 OCR 原文与逐项结果）、`command.txt`（完整 QEMU 命令），
汇总为 `artifacts/report.md`（含镜像 SHA-256 与结果矩阵）。

负向校验：篡改署名或内存数字后 `check_log.py` 返回非 0；黑屏假图与缺失截图
`check_screen.py` 返回非 0（已验证）。

当前结果：UEFI 与 BIOS 两个用例均通过。

若宿主 `/tmp` tmpfs 空间不足，可在测试命令前设置
`TMPDIR=$PWD/build/tmp`（先创建目录）。这只改变编译临时文件位置，
不改变任何测试断言或阈值；容量失败仍须保留原始日志并复测。
