# FX ABI v9 review

更新：2026-12-01。FX ABI v9 / ABI 1.9，230 calls，230 dispatch。

## 机器可查项

| 项目 | 结果 | 证据 |
|---|---|---|
| 调用数 | 230 | `Documentation/abi/fx-abi-calls-v9.json` |
| dispatch | 230/230 | `python3 tools/abi_calls.py --check Documentation/abi/fx-abi-calls-v9.json` |
| 调用矩阵 | 230 行，0 no-test-reference，0 mismatch | `Documentation/abi/fx-abi-v9-matrix.md` |
| v8→v9 差异 | 仅新增 rlimit 常量；旧编号与结构未变 | `Documentation/abi/fx-abi-v8-v9-diff.md` |
| 用户态验收 | posixabi1..18、rlimittest、native_extra9、overlay PASS | `artifacts/posixabi/` |

## 新增常量

| 常量 | 值 | 语义 |
|---|---:|---|
| `FX_RLIMIT_NPROC` | 6 | 同一 uid 的用户任务上限 |
| `FX_RLIMIT_AS` | 9 | 地址空间映射上限（字节） |
| `FX_RLIMIT_INFINITY` | 2^64-1 | 无限上限 |

## 边界

- ABI 调用编号保持 230，未新增系统调用；`FX_getrlimit` / `FX_setrlimit` /
  `FX_prlimit64` 复用已有编号，扩大资源类型。
- AS 按已映射页数近似；未触碰的虚拟区间不逐页记账。
- NOFILE 仍受 fd 表 32 上限约束。
