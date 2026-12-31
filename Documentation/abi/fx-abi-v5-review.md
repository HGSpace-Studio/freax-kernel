# FX ABI v5 review

更新：2026-11-30。FX ABI v5 / ABI 1.5，225 calls，225 dispatch。

## 机器可查项

| 项目 | 结果 | 证据 |
|---|---|---|
| 调用数 | 225 | `Documentation/abi/fx-abi-calls-v5.json` |
| dispatch | 225/225 | `python3 tools/abi_calls.py --check Documentation/abi/fx-abi-calls-v4.json` |
| 调用矩阵 | 225 行，0 no-test-reference，0 mismatch | `Documentation/abi/fx-abi-v5-matrix.md` |
| v4→v5 差异 | 只追加 1 个调用；v4 的 224 个编号/结构未变 | `Documentation/abi/fx-abi-v4-v5-diff.md` |
| 用户态验收 | `posixabi1..17` PASS | `tests/posixabi.py` |
| 结构快照 | ABI 1.5 | `Documentation/abi/fx-abi-v5.json` |

## 新增调用

| 号 | 调用 | 语义 |
|---:|---|---|
| 0x701 | `FX_tty_raw` | 当前任务终端原始输入开关；返回旧状态 |

## 用途与边界

- 原始模式只影响当前任务的 fd0 读取，不改变其他任务的 shell 行输入。
- 原始模式下 `read(0, buf, n)` 每次最多返回 1 字节，不等待换行、不转换 CR。
- Kilo 编辑器与终端小游戏使用该调用实现即时按键；退出时恢复。
- 尚未提供 termios 结构、信号字符控制或窗口大小变化信号。
