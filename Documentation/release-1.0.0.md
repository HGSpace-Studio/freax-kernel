# Freax 1.0.0 发布说明（2027 新起点）

Freax 进入 2027 年，版本号正式升级到 **1.0.0**（内核 tag `freax-kernel-v1.0.0`），FX ABI 保持 1.17。

## 1.0.0 里程碑

- **StardustUI Flutter 风格 Material 3 运行时**：胶囊按钮（Filled/Tonal/Outlined/Text）、FAB、AppBar、ListTile、Snackbar、颜色插值与按下反馈；与 Fluent 控件共享 FXUI 窗口、输入模型与 FX11 合成路径。
- **桌面重设计**：默认深色 Stardust 主题、品牌朱红强调色、圆角悬浮任务栏、统一字体的 X11/FXUI 窗口 chrome、圆角开始菜单、锁屏与壁纸标记；桌面快捷方式 v4（StardustUI、控制中心、软件商店、Wonder、便笺、设置、Office、日历、Minecraft、Chess、QQ）。
- **统一黑屏崩溃与自恢复**：内核 `kernel FX-*` 与用户态 `System FX-USER-*` 纯黑屏固定文案；用户态应用先自动重启修复，失败后 6 秒倒计时强制重启，按键可立即重启。
- **品牌与许可**：完整 F + 右下半个 X 新标识全链路同步；`fastfetch` 新增 GPU/VirGL 行；系统与内核仓库统一 MIT License。
- **稳定性**：`FREAXHOME` 热插拔挂载重试与桌面图标自动重载；错误码目录 94 个代码 / 88 篇官网分组文章 + Freax-erro 社区仓库。

## 验证

| 项目 | 结果 |
|---|---|
| `tests/stardust_ui.py` | PASS |
| `tests/desktop_recovery.py` | PASS |
| `tests/native_apps.py` | PASS |
| `tests/version_check.py` | PASS（1.0.0） |

## 已知边界

FINUX 仍非完整 Linux 6.4；q35/IDE/AHCI 测试环境磁盘枚举与 `/home` 挂载待修复；VirGL 仍为内核探测层，DRM/Mesa 与 Minecraft 稳定 60fps、真机 GPU/WiFi、QQ 白屏仍未完成。
