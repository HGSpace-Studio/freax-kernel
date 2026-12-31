# StardustUI 与 Fluent 混合界面

Freax 已接入工作室成员开发的 **StardustUI**（源码位于 `third_party/stardustui/`）。StardustUI 原生平台层面向 XJ380 / Windows / Linux(SDL)，Freax 侧提供原生 FR2D/FX11 运行时移植层，并与现有 Windows 11 Fluent 控件混合使用。

## 结构

- `third_party/stardustui/`：StardustUI 源码、主题 JSON、组件、文档与许可证（按原 LICENSE 保留）。
- `usr/lib/stardust.h` / `usr/lib/stardust.c`：Freax 原生 C 运行时移植层：
  - `sd_theme` 对应 StardustUI 的 Material 3 颜色令牌（primary/surface/outline/error 等），默认与 Freax 品牌色一致：墨色 `#11161F`、象牙白 `#F3EEE4`、朱红 `#E5483B`。
  - `sd_style` / `sd_style_rules` 对应 StardustUI 的 Sytel 样式规则，支持 base / hover / press 合并与解析。
  - 组件：`sd_card`、`sd_button`、`sd_button_styled`、`sd_chip`、`sd_badge`、`sd_toggle`、`sd_checkbox`、`sd_radio`、`sd_textbox`、`sd_scrollbar`、`sd_progress`、`sd_swatch`、`sd_divider`。
- Flutter 风格 Material 3 扩展：`sd_pill_button`（Filled/Tonal/Outlined/Text）、`sd_fab`、`sd_appbar`、`sd_list_tile`、`sd_snackbar`、`sd_lerp_color` 色彩插值与按下位移反馈；`/bin/fxstardust` 已切换为 Material 3 胶囊按钮、FAB、Snackbar 与统一排版。
  - 全部使用 FR2D 绘制，纯色扁平、圆角 10–16，不引入渐变。
- `usr/fxcontrol.c` 控制中心侧栏卡片使用 `sd_card`，与 Fluent/控制中心混合；
- `usr/fxstardust.c`：`/bin/fxstardust` 设计实验室应用，展示 StardustUI 组件与 `fxui_fluent_header/tabs/button` 混用于同一 FXUI 窗口，支持主题切换、复选框/单选框/开关/输入框/进度/滚动条交互。
- 主题 JSON：`sd_theme_load_json()` 解析 StardustUI `colors` 主题文件；内置 `usr/share/stardust/stardust.theme.json`，`/bin/fxstardust` 启动时加载并输出 `STARDUST THEME loaded=1`。
- 主题系统：`usr/lib/theme.c` 默认主题为 `Stardust` 深色，主强调色品牌朱红 `#E5483B`；`usr/desktop.c` 的任务栏、X11/FXUI 窗口圆角 chrome、开始菜单、锁屏与壁纸标记同步重设计；桌面快捷方式 v4 会在 `/home/root/Desktop` 自动生成（StardustUI、控制中心、软件商店、Wonder、便笺、设置、Office、日历、Minecraft、Chess、QQ），并修复 home 未挂载时 `/home/root` 缺失导致快捷方式无法显示的问题。
- Fluent 应用继续使用 `fxui_fluent_*`；新应用可直接调用 `sd_*` 组件或混用两套控件，共享 `struct fxui_context` 的输入、脏矩形与 FX11 合成路径。

## 测试

```sh
python3 tests/stardust_ui.py
```

测试启动 Freax 桌面并运行 `/bin/fxstardust`，检查串口 `STARDUST WINDOW READY` 标记与真实 QMP 截图，确认 StardustUI 运行时在 Freax 上可用。
