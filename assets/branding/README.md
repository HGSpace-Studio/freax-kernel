# Freax 品牌标识

## 主色

| 名称 | 色值 | 用途 |
|---|---|---|
| Freax Ivory | `#F3EEE4` | 完整 F、字标主体、深色底文字 |
| Freax Ink | `#11161F` | 图标底板、浅色底主体 |
| Freax Vermilion | `#E5483B` | 半个 X（折角）、X 字标、强调 |

无渐变、无绿色、无金属描边。整体保持纯色扁平。

## 图形含义

新标识由「完整的 F」与「半个 X」叠合而成，没有外圈或圆形印章：
- 米白色 F 是完整的字母结构，采用等宽圆头斜切笔画（Manjaro 式斜条 + 圆润收笔）。
- 朱红色折角是 X 的右半边（`>` 形，严格 45° 对称），位于 F 的右下方并在上层：上端只轻压 F 中横的圆头端点，几乎不侵入 F 内部，整体保持简洁、自然、好记。
- 交叠处不描边、不改色；斜切后视觉包围盒上下左右留白平衡；缩到 16 px 仍能读出 F 和折角。
- 字标 `FREAX` 用粗体无衬线，`X` 使用同款朱红；启动画面为纯黑底并用该标记配合圆点环进度，崩溃界面为纯黑底。

词源固定为 `Free（免费）+ Freak（怪人/极客）+ X（Unix 的暗指）`。

Unix 是 The Open Group 的商标；Freax 不是 UNIX，也不隶属于 UNIX 商标。

## 版本

| 文件 | 用途 |
|---|---|
| `freax-mark.svg` / `freax-mark-1024.png` | 主图标：墨色圆角底板 + F + 半个 X |
| `freax-mark-light.svg` / `freax-mark-light-1024.png` | 透明底彩色标记（深色背景、启动画面、黑屏） |
| `freax-mark-mono.svg` / `freax-mark-mono-1024.png` | 透明底单色墨稿（白底文档、丝印） |
| `freax-lockup-horizontal.svg` / `freax-lockup-horizontal-1600.png` | 横版组合标 |
| `freax-lockup-stacked.svg` / `freax-lockup-stacked-1024.png` | 竖版组合标 |
| `freax-icon-16.svg` / `freax-icon-16.png` / `freax-icon-128.png` | 小尺寸图标、favicon、任务栏 |
| `freax-ascii.txt` | 终端 ASCII 标 |
| `src/` | 品牌标记与组合标的 SVG 源文件 |

## 使用规则

- 主图标四角保持 112/512 圆角比例，外侧至少保留 1/16 画布留白。
- 深色背景使用透明底彩色标记；浅色背景使用单色墨稿或带墨色底板的主图标。
- 小于 24 px 使用 `freax-icon-16.svg`。
- 角色位置固定为：完整 F 在左、半个 X 在右下且位于上层；不要加外环或圆框，不要把折角改成完整 X，也不要增加交叠面积。
