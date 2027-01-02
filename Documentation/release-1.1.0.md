# Freax 1.1.0 发布说明

Freax 1.1.0 聚焦 UI 细节打磨、内核稳定性与自动恢复，FX ABI 保持 1.17。

## UI 细节

- StardustUI：侧栏标题/副标题/徽章间距重排；Material 3 单选框改为 2px 环 + 5/10 圆点；复选框勾选线加粗 2px；
  Card E 的 FAB 与滚动条不再重叠；主题色板第三块改为 `primary_container` 提升对比；Filled/Tonal/Outlined 均累计点击；
  底部 Snackbar 版本号动态读取 `FREAX_VERSION_STRING`。
- 控制中心：页脚 `StardustUI × Fluent · <version>` 右对齐并按文本宽度定位；内核版本回退使用版本宏。
- 版本号统一 1.1.0（version.h、uname、脚本、控制中心、fxstardust、README）。

## 内核稳定性

- **panic 自动重启**：内核黑屏展示 15 秒倒计时（TSC 可用时），随后 ACPI reset / 0x64 reset / 三重故障复位，
  从引导阶段重新启动，避免机器永久停在黑屏。
- **TLB shootdown 加固**：等待期间每 50ms 重发 TLB IPI，3 秒慢 ack 告警，30 秒硬超时前复查迟到 ack。
- **ACPI S5 修复**：修正 uACPI SLP_TYP 移位方向，VirtualBox QEMU 均可正常关机。
- 桌面快捷方式 fallback 与 home 挂载后重载保持有效。
- **桌面帧截止时间漂移修复**：活动 FX11 客户端按 2ms 轮询时只在实际到达帧截止时间后才推进 `next`，修复客户端停帧/关闭后 `next` 超前累积导致桌面长时间睡眠无响应的问题；图标悬停即时刷新局部脏区，禁用越界图标坐标。

## 验证

- `tests/stardust_ui.py` PASS
- `tests/desktop_recovery.py` PASS
- `tests/native_apps.py` PASS
- `tests/version_check.py` PASS（1.1.0）
- `tests/acpi_shutdown.py` PASS

## 桌面打扫与压测验收

- 桌面图标区（Windows 7/10 风格）：透明图标无永久底板，仅悬停/选中显示圆角高亮，白底蓝箭头快捷方式角标，默认左对齐网格并新增右键“自动排列图标”；
- 示例文档从 Desktop 移到 Documents，桌面只保留应用快捷方式和内置文件/终端入口；
- 新增 `tests/desktop_cleanup.py` 干净桌面截图门禁；`tests/desktop_render_flood.py` 压测 PASS（客户端关闭后菜单 0.02s 响应、正常关闭）；
- `tests/desktop_hover.py` PASS（计算器悬停/输入响应 menu=0.01s）；`tests/icons_ui.py` PASS（透明桌面图标/深色 Files/开始菜单/计算器）；
- 截图：`artifacts/desktop-clean/desktop.png`（1920x1200）。

## 内核监控层与最终 VirtualBox 验收

- 新增 `/proc/health`：输出 state/version/uptime/cpus/tasks/memory/block_devices/mounts/tlb_confirmed/tlb_retries/tlb_slow/tlb_timeouts/irqsoff/panics；
- `fastfetch` 新增 `Health` 行（`ok retries=0 slow=0`）；
- TLB shootdown 计数器导出（retries/slow/timeouts）；
- VirtualBox 7.2 最终验收：`Freax-1.1.0-512d5a01.vdi` 启动到桌面、home 自动挂载、快捷方式重载、ACPI 电源键关机 poweroff、UART1 off，SATA QQ/Minecraft 数据盘保留；截图 `artifacts/vbox-1.0.0/desktop-final.png`。

## 2027-01-02：VirtualBox QQ/Minecraft 与桌面打磨

- **VirtualBox AHCI 修复**：`drivers/block/ahci.c` 增加 SATA COMRESET/DET 等待与引擎启停顺序，
  并把 `PxCI` 清除作为唯一完成条件（避免 VBox 在命令完成瞬间误判错误）。VBox 上 SATA 端口 0/1
  从“60 秒后仅识别单盘/经常缺失”变为启动 0.3 秒内双盘挂载（`/mnt` Minecraft、`/mnt2` QQ），
  热点扫描只重试未完成端口。
- **桌面稳定性与打磨**：修复活动 FX11 客户端 2ms 轮询造成的 `next` 帧截止时间漂移（此前客户端
  空闲/关闭后桌面会长时间休眠冻结）；桌面图标改为透明无底板、1920×1200 单列左对齐网格、
  悬停/选中高亮、白底蓝箭头角标，右键新增“自动排列图标”。新增可交互 Web Demo
  `demo/desktop-1.1.0/`（开始菜单磁贴、可拖动窗口、桌面右键菜单、可交互终端/应用与实机截图）。
- **VBox Minecraft 修复**：更新 Minecraft 数据盘内的 `libglfw.so`（对应 `runtime/minecraft/glfw_compat.c`，
  与 QEMU VirGL 版本一致，包含 `MESA_NO_ERROR` 与渲染缩放）并配置 `/mc/render_scale=4`，
  VBox 下 Minecraft 26.1 不再在 `libgallium` 上下文创建时崩溃，进入 Mojang 加载界面并可运行；
  QQ 数据盘启动即可见。
- **无线网卡**：新增 Intel Wireless-AC 8265（0x24fd）模型与 `iwlwifi-8265-36.ucode` 固件，
  `wifi_firmware_load()` 支持 `/lib/firmware` 与持久化 home `/home/lib/firmware`；
  Intel 8260 完整扫描/关联/WPA2/数据面驱动保留。
- **稳定性**：修复 TLB shootdown 发布/确认竞态（先写入请求字段并发布，再递增 generation；
  AP 先取 generation 再应用并仅确认该代）；创建 Mesa 着色器缓存目录并限制路径解析失败日志刷屏。
- **最终镜像**：`freax.img 3a013323` / `freax-tty.img cc24abf5`；回归
  `desktop_cleanup`、`icons_ui`、`virgl_3d`、`wifi_hw`、`tlb_shootdown`（240 次 shootdown/4 CPU）PASS。

## 2027-01-02：Freax 1.1.0 发布视频

- 成片：`video/freax-1.1.0-release/freax-1.1.0-release-1080p30.mp4`（1920×1080 / 30fps / H.264 + AAC / 4:37.9），封面 `out/cover.png`。
- 内容：全部录屏来自 Freax 1.1.0 镜像（QEMU/KVM 1920×1200 逐帧采集；VirtualBox 7.2 实测截图），覆盖新桌面与开始菜单、Files/Settings/Store、Office DOCX/XLSX、PDF/Photos/SVG、Calculator/Chess、Wonder、代码规模、FINUX ABI、VirGL 3D 与 Minecraft 26.1（边录屏边跑 66–82 fps）、VirtualBox 修复、TLB 稳定性加固、fastfetch、硬件与无线。
- 配音：zh-CN-XiaoxiaoNeural（中文神经语音，EQ/压缩）；中英双语硬字幕；配乐 TheFatRat, NEFFEX – Back One Day (Outro Song)。
- 发布：B站 BV1B3mMz9EGp；`dist/freax-1.1.0-release-1080p30.mp4`、`dist/freax-1.1.0-release-cover.png`、`dist/freax-1.1.0-release-publish.txt`。
- 全片只介绍 Freax，不包含其他系统或工作室。

## 2027-01-02：默认壁纸重做为 2D 极简色块 Colorfield

- 替换原 3D Aurora 玻璃/金属环默认壁纸为纯 2D 平面几何色块 **Colorfield**（1920×1200，约 22 KB PNG）：
  墨蓝留白 + 暖骨白 / 板岩蓝 / 深青 + 陶土红圆与珊瑚色方块；无渐变、阴影、光照、3D 或文字。
- `tools/make_default_wallpaper.py` 改为 2× 超采样扁平生成器，输出 `assets/wallpapers/freax-colorfield-1.1.0.png`；
  `tools/mkimage.py` 将壁纸装入 `/usr/share/wallpapers/freax-colorfield.png`，并作为
  `/home/root/Pictures/Freax-Signal.png` 样本；`usr/desktop.c` 默认加载路径与壁纸选择器 01 号缩略图配色同步更新；
  `demo/desktop-1.1.0/` 使用新壁纸并更新实机截图。
- 验证：`tests/desktop_cleanup.py` PASS、`tests/icons_ui.py` PASS（desktop=1 files=1 start=1 calc=1）、
  `tests/desktop_hover.py` PASS（launch=0.74s menu=0.01s cursor=1 close=1）；实机截屏
  `artifacts/desktop-clean/desktop.png`。
- 镜像：`freax.img` MD5 `2379e853` / SHA-256 `13b15e58…`；`freax-tty.img` MD5 `69db5485` / SHA-256 `e76f483e…`。

## 2027-01-02：最小化动画与系统错误提示音

- **最小化动画**：标题栏最小化、任务栏点击/菜单、键盘最小化与“显示桌面”先用当前桌面画面快照窗口，再在 260 ms 内以缓动曲线向对应任务栏按钮缩放并渐隐；内置 Files/CMD 与 FX11/X11 客户端统一；纯 2D 最近邻采样，结束后重绘完整桌面。`demo/desktop-1.1.0/index.html` 同步 260 ms 缩小渐隐动画。
- **错误提示音**：新增原创下行双音钟声（E5→C5，16-bit 立体声 22.05 kHz，0.72 s，约 0.46 FS 峰值），由 `tools/gen_error_sound.py` 生成 `usr/lib/sounds_error.c`，不复制任何厂商录音；应用崩溃、黑屏恢复屏与联网失败提示时经短生命周期子进程异步提交音频队列（900 ms 去抖），启动/关机提示音保持不变。
- **验证**：`tests/minimize_anim.py` PASS（files=1 calc=1 animated=1，含中间缩放帧与最终桌面差分）；`tests/error_sound.py` PASS（markers=1 t=2.62s dur=0.69s peak=15072 E5/C5=4127/4015）；`desktop_recovery`、`boot_chime`、`desktop_cleanup`、`desktop_hover`、`icons_ui`、`desktop_render_flood` PASS。
- 镜像：`freax.img` MD5 `66574602` / SHA-256 `ebf6d0d53a5c7753e044bdb7866fd4475de814553dd50ca21a2c2357b887e93c`；`freax-tty.img` MD5 `761693ee` / SHA-256 `057bb46c64ed47dfafc602df5f785b3244565b7f505d2a7cd4cf2cdc6c2c7455`。

## 2027-01-02：Stardust Shell 桌面辨识度与 Freax 标志壁纸

- **默认壁纸**：升级为 **Freax 标志 Colorfield**（1920×1200，约 54 KB PNG）——墨色 `#11161F` 承托官方 Freax F+半 X 标志与 FREAX 字标，右侧保留暖骨白 / 板岩蓝 / 深青 / 陶土红圆 / 珊瑚方块的纯平 2D 色块；无 3D、渐变、阴影或版本号。`tools/make_default_wallpaper.py` 合成 `assets/branding/freax-lockup-stacked-1024.png`，输出 `assets/wallpapers/freax-colorfield-1.1.0.png`，仍装入 `/usr/share/wallpapers/freax-colorfield.png`。
- **Stardust Bar 任务栏**：改为纤细全宽墨色栏（不再使用悬浮长条与居中字标）：左侧珊瑚缺口、方形 Freax 启动按钮 + 星芒、骨白活动应用胶囊、珊瑚/青色/灰色指示条、无边框 Wi-Fi/音量图标、紧凑输入法芯片、右对齐时间/日期与星芒。
- **Stardust Launchpad 开始菜单**：珊瑚脊柱 + 墨色标题带；已固定磁贴改为与壁纸呼应的色块马赛克（骨白/墨/深青/陶土/板岩/沙金）+ 右上星芒印章 + 珊瑚选中环；右下新增实时 **Stardust Pulse** 卡片（`FX_sysinfo` 读取 CPU 数、内存占用与运行时间）；快速访问/电源列表重绘。修复开始菜单关闭后未整屏重绘导致菜单残留的问题（`start_close`/`start_activate` 触发全屏重绘）。
- **窗口与面板**：内置窗口与 FX11/X11 客户端统一为 18px 圆角、18px 墨色标题带、左侧珊瑚脊柱与三枚圆形按钮（关闭为珊瑚红）；右键菜单、图标/任务栏菜单增加珊瑚脊柱与圆角高亮；快速设置、运行框、任务概览与启动浮层统一配色与圆角。
- **Demo 同步**：`demo/desktop-1.1.0/index.html` 更新为 Stardust Bar / Launchpad 色块磁贴 / 圆角按钮 / 实时 Pulse 页脚与 Freax 标志壁纸，并刷新实机截图。
- **验证**：`desktop_cleanup` PASS、`icons_ui` PASS（desktop=1 files=1 start=1 calc=1）、`desktop_hover` PASS（0.70s menu=0.01s cursor=1 close=1）、`desktop_brand` PASS、`desktop_menu` PASS、`minimize_anim` PASS、`error_sound` PASS、`desktop_recovery` PASS、`boot_chime` PASS、`desktop_render_flood` PASS、`desktop_style` PASS；实机截图 `artifacts/stardust-shell/*.png`。
- 镜像：`freax.img` MD5 `7aed9aa8` / SHA-256 `e1939201e1eaf3c84e80b9a04ee60e47369922c95394ddbf966426f95b361399`；`freax-tty.img` MD5 `c7b93265` / SHA-256 `df9743b59d530df23757b0b956348ac01983ac923f57454d36d7a5e41ab52fae`。

## 2027-01-02：Freax Starlight 蓝光射线壁纸

- 默认壁纸更换为 **Freax Starlight**（1920×1200，约 498 KB PNG）：深靛蓝到钴蓝渐变底色，多束左下至右上的青白/蓝色光轨与暗色光带、暗角；右下角为官方 Freax F+半 X 标志、FREAX 字标（X 珊瑚红）、FREE · FREAK · X 副标及渐隐倒影；无 3D 物体。
- `tools/make_default_wallpaper.py` 改为纯 numpy/PIL 生成 `assets/wallpapers/freax-starlight-1.1.0.png`；`tools/mkimage.py` 装入 `/usr/share/wallpapers/freax-starlight.png` 并作为 `/home/root/Pictures/Freax-Signal.png` 样本；`usr/desktop.c` 默认加载路径与壁纸选择器 01 号缩略图配色更新；Demo 与实机截图同步。
- 验证：`desktop_cleanup` PASS、`icons_ui` PASS（desktop=1 files=1 start=1 calc=1）、`desktop_hover` PASS（launch=0.70s menu=0.01s cursor=1 close=1）、`minimize_anim` PASS、`error_sound` PASS。
- 镜像：`freax.img` MD5 `159640af` / SHA-256 `7c02358f5009b340f8c7459bebe06a17120dbbca15b5c775a17e3992feb31e1c`；`freax-tty.img` MD5 `f77c0c72` / SHA-256 `983d5995e7b5fcc8f0f0567e052a6cc8897575ebe2f12981e68cf4d49878db52`。

## 2027-01-02：浅色玻璃桌面（Mac + Windows 风味）

- 参考现代蓝色光轨玻璃桌面美术，Freax 桌面整体升级为浅色半透明玻璃风格（界面仅保留 Freax 品牌）：
  - **顶部玻璃菜单栏**：居中悬浮淡紫玻璃条，Freax 标志 + 文件/设置/终端/进程/关于（可点击打开 Files、Settings、Terminal、Task Manager 与 System Information），右侧实时显示 CPU 核数、内存占用百分比、NET ON/OFF 与时钟。
  - **底部斜切玻璃程序坞**：淡紫玻璃条右端斜切；左侧蓝色斜切 Freax 启动按钮；白色玻璃应用槽 + 蓝环焦点 + 运行/最小化状态点；右侧 Wi-Fi/音量与输入法胶囊；最小化动画目标同步新槽位。
  - **浅色玻璃开始菜单**：半透明淡紫玻璃面板与珊瑚脊柱；Freax 徽标标题带、搜索胶囊；浅蓝/浅紫应用磁贴与深蓝“所有应用”磁贴；快速访问、实时 Stardust Pulse 蓝卡；所有子页面、设置行与壁纸选择器改为浅色主题。
  - **窗口 chrome**：左置红黄绿三色交通灯（左关闭/中最小化/右最大化）、浅色玻璃标题栏、蓝色焦点边与 18px 圆角；FX11/X11 客户端统一下移至顶部菜单栏下方（`XCLIENT_TOP=96`，最大化尺寸 1888×1024）。
  - **浮层统一**：右键菜单、快速设置、运行框、任务概览与启动浮层改为浅色玻璃 + 深蓝/珊瑚强调。
- **Demo 同步**：`demo/desktop-1.1.0/index.html` 更新顶部菜单栏、斜切程序坞、浅色开始菜单与三色窗口按钮；实机截图刷新至 `artifacts/shell-1.1.0/` 与 `demo/desktop-1.1.0/screenshots/`。
- **验证**：`desktop_cleanup`、`icons_ui`、`desktop_mouse_gui`、`desktop_hover`、`desktop_brand`、`desktop_menu`、`minimize_anim`、`error_sound`、`desktop_recovery`、`desktop_render_flood`、`desktop_style`、`desktop_files_ui`、`desktop_resize`、`desktop_desktop_fs`、`desktop_wifi_flyout`、`fxnotes_mouse`、`terminal_ime`、`desktop_x11`、`linux_x11`、`render_smooth` PASS。
- **镜像**：`freax.img` MD5 `da5376d1` / SHA-256 `e20aec299999a9f41d9400c1217c17caffe8c23636de42b6ba139479d975dc8b`；`freax-tty.img` MD5 `6533dbec` / SHA-256 `3fc99c797f04a3dcbf854f3ab8442f316077592a1e8849519483451412d399cf`。

## 2027-01-02：顶部控制中心、自动隐藏任务栏、九点全部应用与右键美化

- **顶部玻璃控制栏**：Freax 标志改为开始按钮（开始菜单从顶栏向下展开）；新增九点“全部应用”按钮，点击弹出四列下拉面板列出 `run_apps` 全部 46 个已安装应用（图标+本地化名称，点击直接启动）；保留文件/设置/终端/进程/关于菜单，并把 Wi-Fi/音量胶囊、输入法芯片与实时 CPU 核数/MEM%/NET/时钟集中到右侧。
- **自动隐藏半透明任务栏**：底部默认隐藏（`dock_vis=0`），鼠标移到屏幕底部热区后平滑滑出；全宽半透明淡紫玻璃条 + 顶部高光，只显示当前已打开应用的 LOGO（不再固定文件/编辑/终端）；点击聚焦中应用触发最小化，点击最小化/后台应用恢复并聚焦；保留右键最小化/恢复/关闭菜单与蓝色/绿色/灰色状态条。
- **最小化动画**：目标改为新任务栏居中应用槽位（隐藏时同样收缩到底部对应位置），采用曲线加速下落 + 平滑缩小 + 末段渐隐，类似现代 Linux 桌面的收缩效果。
- **右键菜单美化**：桌面/图标/文件/编辑器/任务栏菜单统一多层阴影、白色描边、顶部玻璃高光、珊瑚脊柱、圆角图标芯片与蓝色悬停条；危险操作保持红色。
- **交互 Demo**：`demo/desktop-1.1.0/index.html` 同步顶栏开始/九点全部应用下拉、默认隐藏半透明任务栏（贴近底部滑出、仅显示打开应用）、曲线最小化与右键玻璃美化；实机截图刷新到 `artifacts/shell-v3/` 与 `demo/desktop-1.1.0/screenshots/`。
- **验证**：新增 `tests/desktop_top_shell.py` PASS（top=1 drawer=1 autohide=1 dock=1 menu=1）；`desktop_cleanup`、`icons_ui`、`desktop_mouse_gui`、`desktop_hover`、`desktop_brand`、`desktop_resize`、`minimize_anim`、`desktop_menu`、`desktop_render_flood`、`desktop_desktop_fs`、`desktop_wifi_flyout`、`fxnotes_mouse`、`desktop_x11`、`linux_x11`、`render_smooth`、`error_sound` PASS。
- **镜像**：`freax.img` MD5 `3bbb5d1c` / SHA-256 `419eb620a6bec5239d8fd4f65a1fda45414774af47a0f95dc0b27c2a437f660d`；`freax-tty.img` MD5 `fe09af2f` / SHA-256 `85e4e6385df1d7e67c85680c4f5527dfab46e9f3af09703253da8f2b936415f2`。

## 2027-01-02：窗口控制键改回 Windows 三大金刚键

- 取消左置红黄绿交通灯，内置窗口与 FX11/X11 客户端统一改为右上角 Windows 风格最小化（—）/最大化（□）/关闭（✕）三键：36×30 圆角透明按钮，悬停白色高亮/蓝色图标，关闭悬停红底白字；标题栏图标与标题回到左侧并带按钮区裁剪，保留浅色玻璃标题栏、18px 圆角与蓝色焦点边。
- Demo 与实机截图同步更新。
- 验证：`minimize_anim`、`desktop_mouse_gui`、`desktop_top_shell`、`desktop_resize`、`desktop_x11`、`linux_x11`、`render_smooth` PASS；新增 `tests/desktop_top_shell.py` 门禁保留。
- 镜像：`freax.img` MD5 `b89304ab` / SHA-256 `d2e6e7bf7a7c8864f9d18f42a2e60186abbc9dffdc40677d0b0657023ab306f7`；`freax-tty.img` MD5 `af430a54` / SHA-256 `071c0179f8a91baa7a2b7e26d60ac80bc38622a166a09e09242634b6cd55de5a`。

## 2027-01-02：桌面图标网格下移到顶部控制栏下方

- 桌面图标网格起始 Y 从 12 调整到顶部控制栏底部下方（`MB_Y + MB_H + 10`），并限制拖动/恢复位置不得高于该线；列内行距从 86 收紧到 82，保证 1920×1200 下 13 个快捷方式仍完整排在单列内不换行。
- 交互 Demo 同步图标网格起点、行距与拖动下限；实机截图与 Demo 截图刷新。
- 验证：`desktop_cleanup`、`icons_ui`（desktop=1 files=1 start=1 calc=1）、`desktop_top_shell`（top=1 drawer=1 autohide=1 dock=1 menu=1）PASS。
- 镜像：`freax.img` MD5 `07728630` / SHA-256 `dd84bba2782ab77ea765685f99bd748c3248e3200a8d54c06454a9a532e14b23`；`freax-tty.img` MD5 `c8411bb4` / SHA-256 `6b36d9d80248d70a5ac63baa7c871bc660e80d84cd852b25af3ecb5d12e150c8`。

## 2027-01-02：FreaxOffice 2.0 办公套件能力升级

- **定位**：不宣称一夜达到 LibreOffice 三十年积累的全部能力（完整 ODF/OOXML 规范、图表/图片/批注/修订、拼写检查、宏、协作与扩展体系仍属于后续路线）；本次把 FreaxOffice 提升到“日常办公三件套核心可用级”：Writer / Calc / Impress 具有统一的 Ribbon UI、常用编辑操作、原生 OOXML 读写与 HTML 导出。
- **UI**：统一 4 标签 Fluent Ribbon（文件/开始/插入/视图），分组提供保存、导出 HTML、编辑/完成、标题、项目符号、对齐、撤销/重做、剪贴板、行列操作、工作表管理、页码与缩放；状态栏显示页数、缩放、字符数/单元格/幻灯片信息。
- **Writer**：解析并保存 DOCX 段落对齐（`w:jc`）与项目符号（`w:numPr`，保存附带 `word/numbering.xml` 与关系文件）；渲染支持居中/右对齐与项目符号；编辑源支持 `#` 标题、`- ` 列表、`[c] ` 居中、`[r] ` 右对齐并通过工具栏切换；状态栏实时统计字符数。
- **Calc**：新增 4 级撤销/重做（快照当前工作簿状态，Ctrl+Z/Ctrl+Y）、单元格复制/剪切/粘贴（Ctrl+C/X/V）、插入行/删除行、新建/删除工作表、Delete 清除单元格；保留固定点公式引擎（SUM/AVERAGE/MAX/MIN/COUNT/IF 与四则运算）与 XLSX/CSV 读写。
- **Impress**：保留幻灯片缩略图/编辑/PPTX 原包往返；放映新增 B 黑屏、W 白屏、Home/End 首尾页与状态提示。
- **互操作**：新增“导出 HTML”（Ctrl+E 或 `--export-html <out>`），Writer 输出标题/段落/对齐/列表，Calc 输出全部工作表表格，Impress 输出分节幻灯片；新增 `tests/office_export.py` 验证三格式导出；既有 `fxoffice_window`、`office_formula`、`productivity_apps`（含 DOCX/XLSX/PPTX 往返）全部 PASS。
- **镜像**：`freax.img` MD5 `e3fb3440` / SHA-256 `767094a846949475b823db47882d11d6b75f797da7d8dd8b464eca5fa756de2a`；`freax-tty.img` MD5 `e4dd568c` / SHA-256 `d6c3d4f42f6ea68be536d5719964cf6ecd9955d9c708f2fe2222a7b90d559818`。
