# FX ABI v11 review

更新：2026-12-01。FX ABI v11 / ABI 1.11，232 calls，232 dispatch。

| 项目 | 结果 | 证据 |
|---|---|---|
| 调用数 | 232 | `Documentation/abi/fx-abi-calls-v11.json` |
| dispatch | 232/232 | `python3 tools/abi_calls.py --check Documentation/abi/fx-abi-calls-v11.json` |
| 矩阵 | 232 行，0 mismatch | `Documentation/abi/fx-abi-v11-matrix.md` |
| v10→v11 | 仅追加 `FX_gfx_hold` | `Documentation/abi/fx-abi-v10-v11-diff.md` |

## 新增

| 号 | 调用 | 语义 |
|---:|---|---|
| 0x704 | `FX_gfx_hold` | 0/1 抑制或恢复内核控制台写帧缓冲；串口不受影响 |

## 边界

- 仅抑制控制台像素输出，不禁止其他任务 `FX_fb_blit`；FDP 仍依赖单一用户合成器。
- 不改变 ABI 1.2–1.10 的调用编号或结构。
