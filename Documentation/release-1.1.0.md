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

## 验证

- `tests/stardust_ui.py` PASS
- `tests/desktop_recovery.py` PASS
- `tests/native_apps.py` PASS
- `tests/version_check.py` PASS（1.1.0）
- `tests/acpi_shutdown.py` PASS
