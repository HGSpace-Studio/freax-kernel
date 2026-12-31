# Freax 0.4.0 发布说明

Freax 0.4.0 是一次以“桌面体验 + 崩溃自恢复 + 品牌统一”为核心的界面/系统更新，FX ABI 保持 1.17。

## 主要更新

- **StardustUI × Fluent 混合设计系统**
  - `third_party/stardustui/` 接入与 `usr/lib/stardust.h/.c` 原生移植层；
  - `sd_theme` / `sd_theme_load_json()` / `sd_style` / `sd_style_rules` 与组件库；
  - `usr/share/stardust/stardust.theme.json` 内置品牌主题；
  - `/bin/fxstardust` 设计实验室与 `Documentation/stardust-ui.md`；
  - 控制中心侧栏改用 Stardust 卡片。
- **桌面重设计**：默认主题 `Stardust`、朱红强调色、圆角任务栏与窗口 chrome、圆角开始菜单、锁屏标记、壁纸标记。
- **崩溃恢复闭环**：内核黑屏 `kernel FX-*`；用户态黑屏 `System FX-USER-*`；桌面守护自动重启修复 3 次失败后 6 秒倒计时强制重启，按键可立即重启。
- **新标识 / fastfetch / fxlogo**：新 Logo 全链路同步；`fastfetch` 增加 GPU/VirGL 信息；品牌可见文案清理。
- **错误码与社区**：94 个错误码、88 篇分组文章、[Freax-erro](https://github.com/HGSpace-Studio/Freax-erro) 反馈仓库。

## 验证记录

| 门禁 | 结果 |
|---|---|
| `tests/stardust_ui.py` | PASS（主题 JSON 加载、窗口就绪、真实截图） |
| `tests/desktop_recovery.py` | PASS（黑屏、自动重启修复、按键重启、自动强制重启） |
| `tests/native_apps.py` | PASS（含 fastfetch / fxlogo） |
| `tests/version_check.py` | PASS（/proc/version、fastfetch、fxlogo 均为 0.4.0） |
| `lockdep=abba` panic 截图 | 黑屏 `kernel FX-PANIC-9999` |

## 已知边界

- FINUX Linux ABI 仍非完整 Linux 6.4；实体机 GPU/WiFi、QQ 主窗口白屏与 Minecraft 稳定 60fps 尚未完成。
- VirGL 仍为内核探测层（`virgl=1 capset_version=1`），DRM render node + Mesa virgl 尚未接入。
