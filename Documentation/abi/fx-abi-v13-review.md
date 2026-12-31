# FX ABI v13 review

更新：2026-12-02。FX ABI v13 / ABI 1.13，235 calls，235 dispatch。

| 项目 | 结果 | 证据 |
|---|---|---|
| 调用数 | 235 | `Documentation/abi/fx-abi-calls-v13.json` |
| dispatch | 235/235 | `python3 tools/abi_calls.py --check Documentation/abi/fx-abi-calls-v13.json` |
| 矩阵 | 235 行，0 mismatch | `Documentation/abi/fx-abi-v13-matrix.md` |
| v12→v13 | 追加 `FX_input` 与输入事件结构 | `Documentation/abi/fx-abi-v12-v13-diff.md` |

## 新增

| 号 | 调用/类型 | 语义 |
|---:|---|---|
| 0x705 | `FX_input` | 轮询鼠标/键盘事件；返回 1 有事件，0 无 |
| — | `struct freax_input_event` | type/seq/dx/dy/wheel/buttons/key |

## 边界

- 鼠标事件来自 xHCI HID 队列；键盘来自 PS/2/注入队列。
- 事件队列有界；高频移动可能丢事件，桌面只做相对光标。
- 不提供 `/dev/input`，不承诺多点触控/滚轮平滑。
