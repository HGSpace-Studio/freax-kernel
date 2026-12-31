# 稳定性、多线程与恢复能力（0.3.31-dev）

更新时间：2026-12-17。本轮改动全部为 Freax 原生实现，没有引入 Linux 二进制兼容层，
也没有新增第三方源码；已有的 OpenGL/OpenAL/Java 等声明和其它开源许可证保持原样。
“抹掉开源项目痕迹”不做：许可证与版权声明必须保留；本轮新增代码均为自研/净室实现。

## 1. 多线程与调度

### 内核调度

- 唤醒奖励上限：`task_wake_locked()` 仍给刚唤醒任务少量 `vruntime` 奖励（保持交互延迟），
  但奖励最多为 `SCHED_SLEEP_BONUS = 2 * SCHED_GRANULARITY`（约 8 ms），避免长时间睡眠
  任务积攒无限信用后长时间压制 CPU 任务。权重调度与 4 ms 抢占粒度保持不变。
- 定时 futex 不再每 1 ms 轮询：`futex_wait_timeout()` 进入内核 sleeper 链并按截止时间
  阻塞，`futex_wake()` 仍可提前唤醒；超时或唤醒后都在 futex 队列锁内确认结果。
- 新增调度策略/优先级调用（ABI 1.17）：
  `FX_sched_setscheduler`、`FX_sched_getscheduler`、`FX_sched_getparam`、
  `FX_setpriority`、`FX_getpriority`。
  支持 `SCHED_OTHER`、`SCHED_BATCH`、`SCHED_IDLE`、`SCHED_FIFO`、`SCHED_RR` 的策略与
  参数查询。FIFO/RR 现在是独立的实时优先级类：`pick_next` 先选最高 `rt_priority` 的
  FIFO/RR 任务，RT 唤醒可抢占普通任务，RR 按 4 ms 时间片轮转，同优先级 FIFO 不互相
  时间片抢占。**诚实边界**：这是确定性优先级调度类，目标是低延迟，不是经过 WCET/
  形式化认证的航空级硬实时（中断、SMI、QEMU 宿主抖动仍会影响最坏延迟）。
- CPU 亲和性：`FX_sched_setaffinity`/`FX_sched_getaffinity` 现在保存每任务 64 位
  CPU 掩码并校验在线 CPU；调度 `pick_next` 与负载均衡都遵守掩码，fork/clone 继承。

### 用户态 pthread（fxthread）

- 内部全局锁从纯忙等改为“短暂自旋 + futex 等待”，避免单核上锁持有者被抢占后其它线程
  空转拖慢桌面；`pthread_spin_lock` 长时间竞争时让出 CPU。
- 新增 `pthread_cond_timedwait()` / `fxthread_cond_timedwait()`：基于 `FX_clock` 截止
  时间与 `FX_FUTEX_WAIT_TIMEOUT`，可被 signal/broadcast 提前唤醒，超时返回 `ETIMEDOUT`。
- `usr/lib/fxposix.c` 新增 POSIX `sched.h` 适配：`sched_setscheduler/getscheduler/
  getparam/setparam/yield`、`setpriority/getpriority/nice`。

### 文件系统修复

- 发现并修复 ramfs `/tmp` 上 `open(O_TRUNC)` 失败（`ftruncate` 返回 `ENOTSUP`）：
  `ramfs_vfs_ops` 增加 `.truncate`，`fs_fd_truncate()` 在 vfs op 不支持时回退到 ramfs
  inode。该缺陷会导致 `threadtest` 等依赖 `/tmp` 截断新建文件的程序失败。

## 1b. 多核用户任务并行（SMP 调度）

本轮把原先只在 BSP 上调度用户任务的限制改为真正多核：

- 每个 AP 启动自己的 GDT/TSS（`gdt_init_cpu`）、独立 idle 任务（`sched_ap_init`）、
  per-CPU 运行队列和 APIC 定时抢占；`ap_entry` 在 `sched_ready` 后进入调度 idle 循环。
- **TLB/CR3 修复**：内核线程/idle 切换时强制使用 `kernel_mm` CR3（此前 lazy mm 会让
  AP 保留 shell mm 的旧 TLB，fork COW 后 shell 写栈绕过 COW，导致 shell 崩溃和
  `mm_release_user` 释放损坏页表；已修复并回归）。
- **SMP 调度安全**：任务切换使用 `on_cpu` 保护，避免已入队但尚未完成切换的 prev 被
  其他 CPU 并发执行；`switch_prev` 清理由所有新用户/kthread 入口统一调用
  `sched_finish_switch()`；`sched_finish_switch` 加调度锁保护。
- **跨 CPU 迁移状态**：`t->syscall_regs` 改为 per-task（替换全局 `active_regs`），
  任务在系统调用中睡眠后迁移到另一 CPU 仍能正确返回信号帧；任务切换恢复
  `MSR_FS_BASE`；AP 上启用 CR0/CR4 的 SSE/FPU（OSFXSR/OSXMMEXCPT），并调用
  `syscall_init()` 配置 LSTAR/STAR/FMASK。
- **串口输入 SMP 锁**：串口 RX 环形缓冲原来由 BSP IRQ 与可能运行在 AP 的 shell 并发
  读写导致丢字/错字（命令被打乱）；`serial_rx_lock` 保护 IRQ/读/peek/drain。
- **负载均衡**：scheduler tick 把可运行用户/kernel 任务从较忙 CPU 迁移到最闲且允许
  该任务亲和掩码的 CPU（按“当前运行 + 就绪队列”计数，避免空闲 CPU 间反复 ping-pong）。
- 验证：
  - `tests/smp_parallel.py`（KVM，`-smp 4`，`fxsmp 4 200000000`）：4 个子进程分别运行在
    CPU 0/1/2/3，4 核耗时约 254 ms，对比 1 核约 892 ms，**speedup 3.51x**；单次运行会
    受宿主负载波动，测试要求使用 ≥3 个 CPU 且加速 ≥1.25x。
  - `tests/smp_user.py --cpus 4 --children 4` PASS；`tests/smp/check_ticks.py --expect 4
    --duration 25` PASS（4 CPU 每 tick 约 7.3k/7s）。
  - `tests/runtime17.py` 连续 3 次 PASS（含 CLONE/futex/robust/requeue、pthreadtest3、
    abi17test）；`tests/rt_sched.py` PASS（FIFO/RR 参数校验、普通 hog 竞争下
    FIFO 唤醒 `max_late_ms=0`，在 KVM 单 vCPU 测试）。
- **共享 mm 跨 CPU TLB shootdown（2026-12-18 补齐）**：`arch/x86_64/kernel/smp.c`
  的 `smp_tlb_flush*` 扩展为支持内核映射、用户 VA 范围和整 mm 重载三种模式，
  通过 APIC IPI 广播并在 `/proc/tlb` 暴露 confirmed 计数；`mm_fork` 的父进程
  COW 保护、`cow_break`、`mm_mprotect`、`mm_free_range`（munmap/brk shrink/madvise）
  都会对同一 mm 运行在其他 CPU 上的线程做 shootdown。无中断上下文也可调用：
  等待 `tlb_lock` 的自旋路径会协作处理在途 shootdown ACK，避免交叉死锁。
  `tests/tlb_shootdown.py`（4 vCPU）PASS：两个共享 mm 线程在 CPU0/CPU1 并发
  mprotect，共确认 240 次远程 shootdown；同测试还进行 12 轮“多线程进程中 fork +
  父线程/子进程同时写 COW 页”压力（`tlbtest: COW PASS rounds=12`），无 panic/挂起；
  `runtime17.py`、`rt_sched.py`、`smp_parallel.py`（3.53x）回归 PASS。

## 2. 异步音频队列

- 新增内核音频守护线程 `audiod` 与全局 PCM 队列（64 槽、最多 2 MiB、单批最大 256 KiB）；
  `drivers/audio/core.c` 负责合并同采样率块批量送 HDA/AC97，队列空时阻塞等待。
- 新增 ABI 1.17 调用：
  - `FX_audio_submit(buf, len, rate)`：复制入队后立即返回；队列满才阻塞。
  - `FX_audio_drain()`：等待队列和正在播放的批次全部完成。
  - `FX_audio_flush()`：丢弃尚未开始的排队数据（不打断已经在硬件上运行的当前批次）。
- 原有 `FX_audio_play` 同步语义保留，兼容旧程序；`fxplayer`、OpenAL 源播放子进程、
  桌面开机/关机提示音改用 submit + drain，停止时 flush。
- QEMU 实测 `tests/audio_async.py`：4×48,000 字节（1 秒 48 kHz 立体声）提交耗时
  0–1 ms，播放排空约 971–995 ms；HDA 与 AC97 均 PASS。`tests/boot_chime.py` 仍为
  2.59 s 连续、gap=0 ms；`tests/hda_audio.py`、`tests/openal.py` PASS。
- 限制：全局只有一条混音顺序队列，没有多流实时混音；flush 不中断当前硬件批次；
  批次之间仍会重启控制器，超长连续播放未做硬件环形缓冲无缝续写。

## 3. 应用崩溃守护与统一黑屏恢复

- `usr/desktop.c` 增加被启动应用的守护表（最多 16 个）：
  - 非零退出码视为崩溃，按 250 ms、500 ms 退避自动重启（日志 `desktop: auto repair attempt=N`），最多连续重启修复 2 次；
  - `exit 127`（无法 exec）直接进入恢复屏；
  - 正常退出（code 0）不重启。
- 第 3 次崩溃或无法启动时显示 **纯黑屏 System 崩溃页**：固定文案
  `Your system has encountered a problem :(`，错误码行以 `System ` 开头
  （如 `System FX-USER-6051`，exec 失败为 `System FX-USER-6055`），并显示应用路径、
  退出码与重启次数；显示 6 秒倒计时后自动强制重启，按任意键可立即重启。串口日志保留
  `desktop: app exited ...`、`desktop: app restart scheduled ...`、
  `desktop: app restarted ...`、`desktop: blue screen path=...`，并新增
  `desktop: crash screen System FX-USER-...`、`desktop: crash screen auto repair exhausted; auto reboot in_ms=6000`、
  `desktop: crash screen auto reboot`。
- 内核 panic 同样使用纯黑屏与固定文案，错误码行以 `kernel ` 开头
  （如 `kernel FX-CPU-2002`），由 `console_stop_page()` 绘制；寄存器、回溯与串口日志
  仍完整输出。历史 STOP 深色仪表盘保留为二维码增强方向。
- 新增 `desktop --launch <path>` 便于测试与恢复启动。
- 验收 `tests/desktop_recovery.py` PASS：`crashapp` 连续崩溃重启 2 次后进入黑屏
  `System FX-USER-6051`（exit=139 attempts=3），截图像素门禁确认纯黑底 + 红色错误码；
  按键重启通过；启动不存在的 `/bin/no-such-app` 立即显示 `System FX-USER-6055`
  （exit=127 attempts=1），不按键时等待 6 秒倒计时后自动强制重启并退出 QEMU。
  另以 `lockdep=abba` 触发内核 panic 截图确认黑屏 `kernel FX-PANIC-9999`。

## 4. 用户数据快照与回滚（类 Timeshift 思路）

- 新工具 `/bin/fxsnap`（`usr/fxsnap.c`），持久化在 `/home/root/.local/share/freax/snapshots/`：
  - `fxsnap create [name]`：复制 `/home/root` 下 `Documents`、`Desktop`、`Pictures`、
    `Music`、`Downloads`、`Projects`、`.config` 到快照；写 `manifest`（版本、文件数、字节数）。
  - `fxsnap list`：列出快照及文件数/字节数。
  - `fxsnap restore <name>`：先自动创建 `pre-restore-<时间戳秒>` 快照，再清空并恢复上述
    roots；恢复后新增文件被移除、旧文件内容和权限恢复。
  - `fxsnap delete <name>`：删除快照。
- 说明：这是文件级用户数据快照，不是块级/Btrfs/Timeshift 系统快照；根文件系统
  是每次启动重建的 ramfs，持久盘只有 ext2 `/home`，因此快照覆盖用户数据与配置。
  没有压缩、去重、加密；默认会复制 `Pictures/Wallpapers` 等媒体，需预留约两倍
  用户数据空间（含 pre-restore）。修复了删除目录时 readdir 索引偏移漏删的问题。
- 验收 `tests/fxsnap_rollback.py` PASS：写入 `alpha-version` → create s1 → 改成
  `changed` 并新增 `extra.txt` → restore s1 后 `alpha-version` 恢复、`extra.txt`
  不存在、`pre-restore-*` 存在；可写镜像冷重启后恢复结果与快照仍在。

## 5. ABI 1.17 与“Linux 6.4 水平”的边界

- `include/uapi/freax/syscall.h`：`FREAX_ABI_MINOR` 16 → 17，新增 8 个调用，总数
  249，全部有 dispatch；快照：
  `Documentation/abi/fx-abi-v17.json`、`fx-abi-v17.md`、
  `fx-abi-calls-v17.json`、`fx-abi-calls-v17.md`。旧的 v16 编号与结构保持不变。
- 验收 `tests/runtime17.py` PASS：`abi17test` 的策略/优先级/非法参数 + timedwait
  超时与线程 signal 提前唤醒；`pthreadtest3` 与 `threadtest`（clone/futex/robust/
  requeue）回归 PASS。
- **不能承诺“完整 Linux 6.4 ABI/API 水平”**：用户态仍不提供 Linux 系统调用号或
  Linux ELF 兼容层；Linux 6.4 有 400+ 系统调用及大量 ioctl/sysfs/netlink/驱动语义，
  不是本轮能补齐或验证的范围。本轮只增加了真实可用、带测试的调度/音频/恢复能力
  和 POSIX `sched.h` 封装。后续应继续按 `Documentation/abi-native.md` 的 N2–N5
  路线补齐 libc/工具链/运行时，而不是宣称兼容 Linux 6.4。

## 6. 回归状态（本轮实测）

- PASS：`audio_async.py`、`runtime17.py`、`fxsnap_rollback.py`、
  `desktop_recovery.py`、`hda_audio.py`、`boot_chime.py`、`openal.py`、
  `fxposix.py`、`desktop_mouse_gui.py`、`desktop_official.py`（apps=12）、
  `tests/sched/check_fairness.py`（1:2:4，max_err=8‰）。
- `tests/sched/check_preempt.py` 在当前无 KVM/TCG 环境未通过：测试自身等待 8 个
  5 秒心跳（约 40 秒 guest 时间）但脚本按 host 时间 37 秒截止，本次只记录到 5 个
  心跳；日志显示心跳间隔仍为 5 s、无 panic。该脚本未改阈值，需在 KVM 主机上复测。
- 新增 PASS：`smp_parallel.py`、`rt_sched.py`、`runtime17.py`（×3）、`smp_user.py 4`、
  `smp/check_ticks.py 4`、`posixabi14/18`、`desktop_mouse_gui.py`、`desktop_recovery.py`、
  `audio_async.py`、`fxsnap_rollback.py`。
- 未完成/未验证：**真机 2022+ 硬件验证**（没有物理样机，仍 HCL 0/3；本轮不伪造真机
  PASS）、**完整 Linux 6.4 API**（Linux 6.4 有 400+ 系统调用与大量 ioctl/netlink/
  驱动 ABI；Freax 仍是自有 FX 编号、无 Linux ELF/系统调用兼容层，本轮只推进了真实
  可测的调度/亲和/内核修复）、**认证级硬实时**（已实现 FIFO/RR 优先级类与低延迟
  唤醒，但没有 WCET/形式化/隔离核认证）。共享 mm 跨 CPU TLB shootdown 已补齐并由
  `tests/tlb_shootdown.py` 验证。
  真机 2022+ 驱动（I225/I226 igc、RTL8125 2.5GbE、真实 WiFi 固件、I2C-HID 触摸板、
  SoundWire/DSP、ACPI 电池温控）仍未获得可验证样机/QEMU 模型，不标记完成。

## 7. VirtualBox 7.2 headless 实测（2026-12-17，镜像 f422d028；2026-12-18 修正显示模式）

VM `Freax 0.3.31`（EFI64 / 3GB / 2 vCPU / IDE VDI / AC97 / 82540EM NAT / PS/2，
headless 不遮挡桌面，测试后 UART1-4 关闭、VM poweroff）：

- 渲染/自适应：VBoxSVGA 固件 GOP 最大可暴露 `7680x4320`，但 `gfxmode=auto`
  已改为按屏幕选择舒适桌面模式而非取 GOP 最大值（2026-12-18 修正，镜像 64d26f42）：
  实测 `graphics: 1920x1200`、`desktop: mode 1920x1200 ui 1920x1200 hz=120 tile=32`、
  `desktop: first frame 1920x1200`，截屏 1920x1200 与 UI 1:1；
  `artifacts/vbox-20261218/desktop-1920x1200.png`。启动菜单、
  Aurora Glass 桌面、开始菜单、任务栏/时钟/输入法指示、Files/设置/计算器/日历渲染正常。
  （2026-12-17 首次实测时 auto 曾误选 7680x4320→UI 2133x1200；现已修复并复测。）
- 交互/体验：VBox `keyboardputscancode` 实测 Meta 开始菜单、数字键启动 Settings、
  Alt+F4 关闭、Meta+R 终端、Meta+E Files、Ctrl+Alt+Esc 关闭内建窗口、Meta+Space
  运行框 `calc` 启动 Calculator，均出现 READY/PRESENTED/CLOSED 且无 panic/segfault
  （启动自检里的预期 segv-check 除外）。
- 语言/输入法：Settings 语言页 live 切换到 `en-US` 再切回 `zh-CN`，桌面日志
  `desktop: locale en-US` / `zh-CN`；终端 Ctrl+Space 输入 `nihao` 提交 `你好`；
  **实测发现并修复**：
  - `usr/fsh.c` 行编辑器把 UTF-8 字节当负值 `< 32` 丢弃 → 改为无符号判断，并支持
    `>file`/`>>file`/`<file` 紧邻重定向（同时修复 `tests/terminal_ime.py` 旧断言
    只匹配历史日志的假阳性，改为清空后验证 `cat` 输出）。
  - 桌面终端 `term_put` 丢弃 >126 字节、CJK 用 30px AA 字体溢出 18px 行高 → 接受
    UTF-8 字节，按码点用 `fr2d_text_aa_small` 绘制，并按实际绘制宽度放置光标；
    `echo 你好 >x` 后 `cat x` 在终端正确显示 `你好`。
- 持久化/电源：写入 `/home/root/x` 后 ACPI 电源键关机（日志 S5 请求/pm1a 路径），
  重新 headless 启动，终端 `cat x` 仍显示 `你好`；再次 ACPI 关机成功。
- 证据：`artifacts/vbox-20261217/`（boot/start-menu/settings/terminal-ime/files/
  calculator/calendar/language/persist 截屏与预览；UART 原始日志 `/tmp/freax-vbox-uart.log`
  仅测试期间启用，VM 现已 UART off/poweroff）。
- 说明：VBox 没有 QMP 鼠标注入接口，本轮桌面交互以 VBox 原生 scancode 键盘完成；
  QEMU 门禁继续覆盖鼠标点击、拖拽缩放和窗口命中。VBox 无物理 GPU 加速，显示走
  GOP 帧缓冲；修正后默认 1920x1200/UI 1:1；显式更高分辨率仍由桌面逻辑画布缩放。

### VirtualBox 最新镜像同步复测（2026-12-18，镜像 810c8b5d）
- 同步 `freax.img 810c8b5d` 到 VDI `Freax-0.3.31-810c8b5d.vdi`，headless 启动：
  `graphics: 1920x1200 32 bpp`、`desktop: mode 1920x1200 ui 1920x1200 hz=120 tile=32`、
  `desktop: first frame 1920x1200`，截屏 1920x1200 正常，无 panic；
  证据 `artifacts/vbox-20261218/desktop-810c8b5d.png`。
- 测后 ACPI 关机成功，`VMState=poweroff`，UART1-4 已恢复 off。


## VirtualBox 1.0.0 稳定性实测（2027-01-01）

- 虚拟机 `Freax 0.3.31`（EFI64 / 4096MB / 8 vCPU / VMSVGA / 82540EM / AC97），IDE 0:0 换挂新 VDI `Freax-1.0.0-10fe7e4d.vdi`，SATA 数据盘 `Freax-QQ-debug13.vdi`、`Freax-Minecraft-26.1-play-opt.vdi` 全程保留。
- 启动日志：`blk: ata0 524288 sectors`、`ext2: mounted ata0 at /home base=335872`、`desktop: seeded .desktop shortcuts`、`desktop: home available, icons reloaded`、`desktop: first frame 1920x1200`；屏幕确认新 Logo、深色 Stardust 桌面与桌面快捷方式显示。
- 修复 **ACPI S5 关机**：`drivers/acpi/runtime.cpp` 返回的 `sleep_a/sleep_b` 已左移 10 位，`arch/x86_64/kernel/acpi.c` 误再次 `<<10` 导致 `SLP_TYP` 溢出；改为右移还原后 `s5=5/5`，VirtualBox 7.2 headless 下发送 ACPI 电源键后 VM 正常进入 `poweroff`（`acpi: power button pressed` → `power: ACPI S5 request` → `poweroff pm1a=b004 s5=5/5`）。
- 测试后关闭 UART1 并断开串口文件（`uart1=off`）；QEMU 门禁 `tests/acpi_shutdown.py` PASS（`button=1 shell=1`）。
