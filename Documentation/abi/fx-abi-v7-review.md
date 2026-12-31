# FX ABI v7 review

更新：2026-11-30。FX ABI v7 / ABI 1.7，228 calls，228 dispatch。

## 机器可查项

| 项目 | 结果 | 证据 |
|---|---|---|
| 调用数 | 228 | `Documentation/abi/fx-abi-calls-v7.json` |
| dispatch | 228/228 | `python3 tools/abi_calls.py --check Documentation/abi/fx-abi-calls-v5.json` |
| 调用矩阵 | 228 行，0 no-test-reference，0 mismatch | `Documentation/abi/fx-abi-v7-matrix.md` |
| v5→v7 差异 | 只追加 tty_raw/fb_info/fb_blit/overlay_mount；旧编号未变 | `Documentation/abi/fx-abi-v5-v7-diff.md` |
| 用户态验收 | posixabi1..17、native_extra8/9、overlay PASS | tests/ |

## 新增调用

| 号 | 调用 | 语义 |
|---:|---|---|
| 0x701 | `FX_tty_raw` | 当前任务原始终端输入 |
| 0x702 | `FX_fb_info` | framebuffer 宽/高/pitch/bpp |
| 0x703 | `FX_fb_blit` | 将用户 ARGB 像素块写入 framebuffer，越界拒绝 |
| 0x130 | `FX_overlay_mount` | lower + upper 只读合并到 target |

## 边界

- 原始终端只影响当前任务 fd0。
- fb_blit 限制 1M 像素，按 console 的像素格式转换；不做缩放/裁剪。
- overlayfs 当前只读合并与 upper shadow；写入/whiteout/opaque 后置。
- 未提供 KASLR/SMAP 或 GPU。
