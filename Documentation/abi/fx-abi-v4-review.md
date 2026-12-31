# FX ABI v4 review

更新：2026-11-30。FX ABI v4 / ABI 1.4，224 calls，224 dispatch。

## 机器可查项

| 项目 | 结果 | 证据 |
|---|---|---|
| 调用数 | 224 | `Documentation/abi/fx-abi-calls-v4.json` |
| dispatch | 224/224 | `python3 tools/abi_calls.py --check Documentation/abi/fx-abi-calls-v3.json` |
| 调用矩阵 | 224 行，0 no-test-reference，0 mismatch | `Documentation/abi/fx-abi-v4-matrix.md` |
| v3→v4 差异 | 只追加 8 个调用；v3 的 216 个编号/结构未变 | `Documentation/abi/fx-abi-v3-v4-diff.md` |
| 用户态验收 | `posixabi1..16` PASS | `tests/posixabi.py` |
| 结构快照 | ABI 1.4 | `Documentation/abi/fx-abi-v4.json` |

## 新增调用

| 号 | 调用 | 语义 |
|---:|---|---|
| 0x016 | `FX_fstat` | 通过 fd 读取 `freax_stat` |
| 0x12E | `FX_utimensat` | dirfd 相对设置 atime/mtime；支持 NOW/OMIT |
| 0x12F | `FX_futimens` | 通过 fd 设置 atime/mtime |
| 0x34A | `FX_getgroups` | 返回有效 gid 组（当前 1 个） |
| 0x34B | `FX_setgroups` | size=0 成功；当前不接受附加组 |
| 0x60E | `FX_sethostname` | root 设置 nodename |
| 0x60F | `FX_gethostname` | 读取 nodename |
| 0x610 | `FX_clock_settime` | root 设置 REALTIME 秒 |

## 边界

- 时间戳目前落在 ramfs 与 ext2/ext3；ext4 只读、FAT/exFAT/ISO 返回只读或 ENOTSUP。
- `FX_setgroups` 不保存附加组，仅接受空组列表。
- `FX_sethostname` 只修改内核 nodename，不改 DNS 或网络主机名。
- `FX_clock_settime` 调整墙钟基准，不写 RTC。
- 最终镜像 516829bf 已跑 strict A 50+50、B 50+50 PASS，c_boot 4/4 PASS。
