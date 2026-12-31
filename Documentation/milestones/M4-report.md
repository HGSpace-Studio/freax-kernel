# M4 报告（包管理与安装器）

日期：2026-11-21
结论：M4 P0 门禁通过，`tests/level_M4.sh` exit 0，脚本生成 `tasks/M4-DONE`。

## 门禁

```text
M4 build: PASS
M4 check: PASS
M4 m4_pkg: PASS
M4 m4_repo: PASS
M4 m4_installer: PASS
M4 m4_image: PASS
M4: PASS
```

- 全量门禁：`artifacts/M4/runs/20261121T151300Z-291618`
- `m4_pkg`：24 个 guest 用例，覆盖版本、仓库信息、查询、包校验、
  安装、升级、卸载、依赖自动安装、依赖阻塞、签名/ABI/路径穿越/Linux
  解释器拒绝。
- `m4_repo`：稳定仓库与测试通道签名、包查询/校验、篡改索引拒绝、
  仓库二进制扫描。
- `m4_installer`：MBR + FAT 引导分区 + ext4 根分区，用户/网络配置，
  SBOM 签名，QEMU 启动安装盘并写入 ext4 根。
- `m4_image`：UEFI El Torito ISO，两次构建字节一致，ISO 内无 Linux
  解释器/rootfs 标记，SBOM 签名。

## fxpkg v2

- 格式：`FXPKG2`，清单字段 `name/version/arch/abi/depends/file/fx-marker`。
- 签名：RSA-2048/SHA-256；仓库索引 `FXREPO2` 单独签名。
- 事务：安装前备份目标文件，失败时回滚；依赖按深度递归安装。
- 包校验：
  - `arch=x86_64-fx` 且 `abi=1`；
  - 必须包含 `fx-marker`；
  - `safe_rel` 拒绝绝对路径、空段、`.`、`..`；
  - 每个 payload SHA-256 校验；
  - ELF `PT_INTERP` 命中 `ld-linux`/`ld-musl` 时拒绝
    `linux-interpreter`。
- 通道：`stable`（`/repo`）与 `testing`（`/repo-test`）。
  `testing` 仅用于负向夹具，不进入默认镜像；通过独立 ext2 测试盘挂载，
  避免把 Linux 测试二进制放进发行镜像。

## 安装器与镜像

- `tools/fxinstall.py` 生成 `build/freax-install.img`：
  - MBR 分区 1：现有 FAT32 引导分区（Freax Bootloader/kernel/initramfs）；
  - MBR 分区 2：LBA 524288，ext4 根，`mke2fs -t ext4`；
  - 根内写入 `/etc/freax-release`、`/etc/passwd`、`/etc/group`、
    `/etc/hostname`、`/etc/network.conf`、`/etc/fxpkg/repo.conf`、
    `/bin/fxinit`、`/bin/sh`、`/bin/fxpkg2`、`/repo` 包集合；
  - `build/freax-install.sbom.json` 列出根文件与包 SHA-256，RSA 签名。
- `tools/mkiso.py` 生成 `build/freax.iso`：
  - UEFI El Torito，FAT ESP 作为 EFI 启动镜像；
  - `SOURCE_DATE_EPOCH=1767225600` 与固定文件时间，两次构建 SHA-256 一致；
  - `build/freax.iso.sbom.json` 记录 ISO/ESP/包哈希并 RSA 签名。
- QEMU 证据：
  - 安装盘启动后读取 `/mnt/etc/freax-release`、`/mnt/etc/passwd`；
  - `fxpkg2 --root /mnt --repo /repo install greet` 写入 ext4 根；
  - ISO 启动日志含 `Freax Bootloader`、`firmware: UEFI`、`boot complete`。

## 产物哈希

```text
abff120b3fa889be6df37429768f8376525c7762f5e70e9cacfddba99d8d8b1d  build/freax.iso
5b2b374d707a41fa412b0a0e419e8f04ecf4721a0a15631ab9092860abc865be  build/freax-install.img
416b26085e9e3c822a6a753f006ab52dc7f5a2db9b3b7e1cdc63af627ace137e  build/freax-install.sbom.json
575f02915af3e6ee561bf96682c666b82d8604530a5c1baa1d9e405c80a31592  build/freax.iso.sbom.json
```

产物位于 `build/`，不进入源码快照。快照 `019-m4` 记录源码与门禁脚本；
`tasks/LAST-KNOWN-GOOD` 指向 019-m4。

## 未做与边界

- 安装器本轮使用 MBR；GPT 引导未作为本轮门禁项。
- ext2 驱动新增稀疏块读取（洞按零填充），用于装载 ext4 根中的
  稀疏用户态 ELF。
- ext4 根挂载在 `/mnt`；安装器配置 `init=/mnt/bin/sh`，启动后
  用户态 shell 直接从 ext4 根装载，仍需显式 `/mnt` 访问根内文件。
- ISO 为 UEFI El Torito；BIOS 光盘引导未覆盖。
- 72 小时 soak 仍不阻塞，未在 M4 内重启。

以上边界不改变 M4 门禁结果；M5 从 TCC/自举开始，不跳过 M4。
