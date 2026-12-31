# M0 外部复现指南

本文描述如何从仓库外的快照 `000-baseline` 和仓库外的快照目录重建 Freax，
并记录本次 0.1.4 基线的可核对信息。流程不使用 Git。

## 1. 快照

源码树：

```text
/home/happygray110/Code/Freax
```

快照根：

```text
/home/happygray110/Code/freax-snapshots
```

基线快照：

```text
/home/happygray110/Code/freax-snapshots/000-baseline
/home/happygray110/Code/freax-snapshots/000-baseline.sha256
```

快照排除 `build/`、`artifacts/`、`freax.img`、`other/`、`.git/`。清单
`000-baseline.sha256` 对快照内全部 409 个文件逐一记录 SHA256。

## 2. 宿主依赖

本次记录使用的环境：

| 项 | 版本/路径 |
|---|---|
| 宿主内核 | 7.3.4-1-cachyos |
| 架构 | x86_64 |
| QEMU | 11.1.3 |
| Ninja | 1.13.2 |
| Python | 3.14.10 |
| NASM | 3.02 |
| 交叉 GCC | `~/.local/x86_64-elf/bin/x86_64-elf-gcc` 14.3.0 |
| OVMF | `/usr/share/OVMF/x64/OVMF.4m.fd` |

另需 `mtools`、`e2fsprogs`、`dosfstools`、`rsync`、`diff`、`sha256sum` 和
`qemu-system-x86_64`。`/dev/kvm` 可读写时，门禁优先使用 KVM；否则记录
`accel=tcg`。

## 3. 构建

```bash
cd /home/happygray110/Code/Freax
python3 tools/fxgen.py
ninja
ninja check
```

主构建是 Ninja。`make` 仅保留为兼容入口，且已移除对 Git 的调用。
`ninja` 在无改动时返回 0 秒；完整干净构建约 14 秒。

## 4. 本地 CI

```bash
python3 tests/m0_ci.py --snapshot 000-baseline
```

CI 依次执行构建、静态门禁、ABI 检查、UEFI/BIOS、ktest、L2 至 L9、
原生应用和 4 核用户进程测试。证据写入
`artifacts/m0-ci/<run-id>/`，包含 `meta.json`、`serial.log`、`exitcode`、
`summary.json`、`sha256.txt`。

## 5. 本次产物哈希

完整记录见 `artifacts/m0/build-baseline.json`：

| 产物 | SHA256 |
|---|---|
| `build/freax.elf` | `17cef0e7778e7cc2d6de4f40293d3cff2909449748f6e52e81071e1ce396641f` |
| `freax.img` | `17a526450b8ad79115b63ea78d94b6c531e1b89cd3a447950e725dd94ec58060` |
| `bootloader/build/BOOTX64.EFI` | `065dc65832fa118e01991331167dc62190b87d9d19fe0229e212527b30a8b707` |
| `bootloader/build/stage1.bin` | `c386180f846d7d039b6abcc42913d47acf7f287db57dd5fc94c6d71c73711839` |
| `bootloader/build/stage2.bin` | `275e7c2aaba28756d7bebd78d380713b7ec973df432a93d1eadb4e593fedb713` |
| `Documentation/abi/fx-abi-v1.json` | `2b9ee43cc62bbaf985072a18dea14e1d1f86adf0cbba67c0afd7e66dca1daa77` |

源码树标识（不含文档、生成文件、构建产物）：

```text
af4d21ef436d65457656d4f1923ef157bb2412ef5029fe2482c3ce0fda8e89a4
```

## 6. 可复现状态

本次已从空 `build/` 干净重建成功，并记录同机产物哈希。跨机器逐字节一致
尚未证明，原因是镜像包含编译日期/时间，调试信息包含构建路径。该项保留为
M0 已知差距，不能把“同机重建成功”写成“可复现构建已达成”。

验证方法：

```bash
python3 tests/m0_ci.py --snapshot 000-baseline
python3 tools/abi_snapshot.py --check Documentation/abi/fx-abi-v1.json
```

## 7. 长稳

```bash
DURATION=259200 CORES=4 bash tests/soak/72h.sh
```

运行手册见 `Documentation/m0-72h-soak.md`。72 小时未完成前，
`tasks/LAST-KNOWN-GOOD` 不更新。
