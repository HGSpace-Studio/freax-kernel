# FX ABI v3 review

更新：2026-11-29。FX ABI v3 / ABI 1.3，216 calls，216 dispatch。

## 机器可查项

| 项目 | 结果 | 证据 |
|---|---|---|
| 调用数 | 216 | `Documentation/abi/fx-abi-calls-v3.json` |
| dispatch | 216/216 | `python3 tools/abi_calls.py --check Documentation/abi/fx-abi-calls-v2.json` |
| 调用矩阵 | 216 行，0 no-test-reference，0 mismatch | `Documentation/abi/fx-abi-v3-matrix.md` |
| v2→v3 差异 | 只追加 14 个调用；v2 的 202 个编号/结构未变 | `Documentation/abi/fx-abi-v2-v3-diff.md` |
| 用户态验收 | `posixabi1..15` PASS | `tests/posixabi.py` |
| 结构快照 | ABI 1.3 | `Documentation/abi/fx-abi-v3.json` |

## 新增调用

| 号 | 调用 | 语义 |
|---:|---|---|
| 0x126 | `FX_faccessat` | `dirfd` 相对访问检查；flags 仅 0 |
| 0x127 | `FX_truncate` | 路径截断 |
| 0x128 | `FX_linkat` | 两个 `dirfd` 相对硬链接；flags 仅 0 |
| 0x129 | `FX_symlinkat` | `dirfd` 相对符号链接 |
| 0x12A | `FX_fchdir` | 目录 fd 切换 cwd |
| 0x12B | `FX_copy_file_range` | 同文件系统页缓冲复制，可带输入/输出偏移 |
| 0x12C | `FX_sync_file_range` | 校验 fd 后 fsync；flags 0..7 |
| 0x12D | `FX_close_range` | 关闭 [first,last]；flags 仅 0 |
| 0x20A | `FX_posix_fadvise` | 校验 fd/advice；当前为提示性 no-op |
| 0x349 | `FX_sched_getaffinity` | 返回最多 64 个在线 CPU 的位图 |
| 0x60C | `FX_getrandom` | `FX_GRND_NONBLOCK`；不阻塞 |
| 0x60D | `FX_getentropy` | 1..256 字节，成功返回 0 |
| 0x014 | `FX_preadv` | 最多 16 个 iovec 的定位读 |
| 0x015 | `FX_pwritev` | 最多 16 个 iovec 的定位写 |

## 边界

- ABI 1.2 的 202 个调用编号、参数和结构保持不变；本版本是加法式升级。
- `FX_sched_getaffinity` 不支持亲和性设置，只反映在线 CPU 位图。
- `FX_posix_fadvise` 只做参数校验，没有页面预读/丢弃策略。
- `FX_copy_file_range` 不实现跨文件系统服务端复制或同一文件重叠区间的特殊语义。
- 尚未重新跑 50 冷 + 50 暖 strict A/B；本审查只覆盖调用表、dispatch、用户态语义测试。
