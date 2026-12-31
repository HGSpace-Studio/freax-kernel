# FX ABI v8 review

更新：2026-11-30。FX ABI v8 / ABI 1.8，230 calls，230 dispatch。

## 机器可查项

| 项目 | 结果 | 证据 |
|---|---|---|
| 调用数 | 230 | `Documentation/abi/fx-abi-calls-v8.json` |
| dispatch | 230/230 | `python3 tools/abi_calls.py --check Documentation/abi/fx-abi-calls-v8.json` |
| 调用矩阵 | 230 行，0 no-test-reference，0 mismatch | `Documentation/abi/fx-abi-v8-matrix.md` |
| v7→v8 差异 | 只追加 fchmodat2/sched_setaffinity；旧编号未变 | `Documentation/abi/fx-abi-v7-v8-diff.md` |
| 用户态验收 | posixabi1..18、native_extra9、overlay PASS | `artifacts/posixabi/` |

## 新增调用

| 号 | 调用 | 语义 |
|---:|---|---|
| 0x131 | `FX_fchmodat2` | 按 dirfd 修改文件权限；flags 仅接受 0 |
| 0x84C | `FX_sched_setaffinity` | 设置目标任务 CPU 亲和掩码，至少包含 CPU0 |

## 边界

- `fchmodat2` 当前不实现 `AT_SYMLINK_NOFOLLOW` 语义，带 flags 返回 `EINVAL`；
  仍遵循 VFS 权限检查。
- `sched_setaffinity` 只接受 8 字节（64 位）掩码并校验 CPU0；当前调度器按掩码
  选取可用 CPU，不改变实时优先级。
- 未提供 KASLR/SMAP 或 GPU；ABI 1.2 的 202 个调用编号保持不变。
