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
