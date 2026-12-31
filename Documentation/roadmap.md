# 路线图与差距清单（v0.1.8-dev；L1-L13 本地门禁通过）

对齐《FreaxKernel.txt》第二节的分阶段要求。当前 L1-L13 的本地门禁已通过；
L13 是 scoped 安全/稳定性出口，不等于原规格全部完成，剩余项以
`tasks/L10-L13.md` 和 `Documentation/m0-gate-report.md` 为准。下方早期阶段
“进行中/未完成”表格是开发时的历史快照，不应覆盖后续阶段的验收记录。

当前内核版本为 v0.1.8-dev。72 小时 soak、跨机可复现和 ABI v2 仍未完成。

## 已完成（阶段 0 验收项）

| 要求 | 状态 | 位置 |
|------|------|------|
| 引导器交接（freax_boot_info 校验） | 完成：magic/abi/header_size/total_size/checksum，失败输出实际值并停机 | arch/x86_64/boot/bootinfo.c |
| 早期串口 | 完成：COM1 115200 8N1，65536 次自旋超时 | arch/x86_64/kernel/serial.c |
| 早期控制台 | 完成：帧缓冲位域打包 + UTF-8 + VGA 文本双后端 | arch/x86_64/kernel/console.c |
| GDT/TSS | 完成：7+1 项 GDT（含 TSS 高 32 位），`ltr` 后 `rsp0` 可按需更新 | arch/x86_64/kernel/gdt.c |
| IDT/异常/panic | 完成：32 异常 + 16 IRQ，panic 屏含寄存器与帧指针回溯 | arch/x86_64/kernel/idt.c, kernel/panic.c |
| memblock | 完成：区间表、保留判定、可用性查询、dump | mm/memblock.c |
| buddy | 完成：order 0..10、三迁移类型、三 zone、合并与分裂 | mm/page_alloc.c |
| slab | 完成：12 档缓存、partial/full、大块分配 | mm/slab.c |
| 页表重建 | 完成：直接映射 + 内核高位，拆除恒等映射 | arch/x86_64/mm/paging.c |
| printk | 完成：级别、环形缓冲、控制台注册、panic 绕过锁 | kernel/printk/printk.c |
| 时钟 | 完成：PIT 通道 2 mode 0 校准 TSC（0x61 OUT2 判到期，带超时上限，3 次取中位），CPUID 0x15/0x16 回退，1000 Hz tick、IRQ0 | kernel/timer/time.c |
| 构建系统 | 完成：Kconfig 子集 + Makefile，`=y/=n` 由 autoconf.h 体现 | Kconfig, scripts/kconfig.py |
| 验收：3 秒内 banner/内存/核数/ABI | 完成：实测内核侧 < 2.2 秒输出全部摘要 | artifacts/*/serial.log |

## 阶段 0.5（地基加固）已完成

| 任务 | 交付 | 证据 |
|------|------|------|
| T-001 时钟 | 溢出修复（先除后乘）、基线取 `_start`、RTC 墙钟、1 Hz 心跳 | `tests/time/check_uptime.py` 5/5，比值 0.997–1.002 |
| T-002 printk | 环形缓冲与快照在锁内、控制台写在锁外、console trylock、丢弃计数 | ktest `max_irqoff_ns=44`、`tick_loss=0.1%` |
| T-003 P1 十项 | map_kernel 取 tag、memblock 溢出 panic、slab 毒化、tag 遍历、zone、VGA、栈金丝雀等 | `tests/run_ktest.sh` 34/34 |
| T-004 make check | 9 条静态规则 | `make check` 0 error |

已知限制：T-002 的抖动指标在单核 QEMU TCG 上以 IRQ-off 时长与 tick 丢失率代理，
尚未在 4 核环境验证 SMP 指标。

## 阶段 1 进行中（v0.1.1-dev）

| 模块 | 状态 | 证据 |
|------|------|------|
| 上下文切换 | 完成（`kernel/sched/switch.S`，rsp 必须在 offset 0 的编译期断言） | ktest `sched_switches` |
| 任务模型 | 完成（task/pid/父子链/状态机，16 KiB 内核栈 + 底部金丝雀） | ktest `sched_create`/`sched_task_count` |
| 抢占 | 完成（IRQ 退出点 `sched_preempt_point`；运行中任务按 tick 计费 `vruntime`，粒度 4096 触发抢占） | 纯自旋任务下心跳抖动 1 ms；`check_preempt` PASS |
| 就绪队列 | 完成（按 vruntime 排序的简易公平调度） | 权重 1:2:4 实测 131/282/586‰，误差 14‰（阈值 100‰） |
| 阻塞/唤醒 | 完成（`sched_block`/`sched_wake`） | 尚未有使用方 |
| idle | 完成（run queue 空时回到 idle） | 心跳间隔稳定 1.00 s |
| LAPIC/IOAPIC | 完成（MADT→LAPIC/IOAPIC，APIC Timer 取代 PIT，向量 0x40；`apic=off` 回退 8259+PIT） | `check_tick` pit_irq=0；`irqlat` p99=1~6 µs（KVM）；回退用例 `check_tick_fallback` |
| per-CPU / GS 基址 | 完成（`.percpu` 段 + `%gs:0` 自指针，调度器与锁统计已 per-CPU） | `check_percpu` layout/isolation PASS；`check_percpu_irq` PASS |
| AP 启动 | 完成（INIT-SIPI-SIPI + 0x20000 长模式桩，AP 各自 LAPIC/GS/APIC Timer） | `check_ticks --expect 4/8` 各核 tick>0；"4 CPUs online" |
| lockdep | 完成（锁类表 + 有向边 + DFS 环检测，ABBA 正例 panic；`CONFIG_LOCKDEP=n` 零开销） | `lockdep_abba` panic 路径完整；`overhead` 关闭态无 lockdep 符号；`make test` 零误报 |
| RCU 最小集 | 完成（读侧仅禁抢占，静止点来自调度切换与 tick，回调在 rcu kthread 执行） | `rcu_grace` 回调晚于读侧退出；`rcu_stress` 1000 回调零丢失；`rcu_sync` 10 GP/100ms |

## 阶段 1 早期版本已部分实现

- 自旋锁 / 读写锁（含 IRQ 保存）。
- 时钟中断与 tick 计数。
- panic 回溯（帧指针）。
- CPU 特性探测（CPUID），内存上限由多源推导。

## 阶段 1 未完成（下一步优先级从高到低）

1. lockdep 等价物、RCU 最小集。（LAPIC/IOAPIC/APIC Timer 在 N-022，per-CPU 在 N-023，AP 启动在 N-024）
2. 任务结构与上下文切换、CFS/RT 调度、idle 线程。
3. SYSCALL/SYSRET 入口、uaccess、进程 fork/exec/exit/wait。
4. hrtimer / softirq / workqueue。
5. `Documentation/` 按子系统补齐（当前已有 4 篇）。

## 阶段 2 进行中

| 模块 | 状态 | 证据 |
|------|------|------|
| 每任务 CR3 | 完成（`mm_struct` + 共享内核半区 + 惰性 CR3 + 每任务页表） | ktest `mm_create/mm_share/mm_switch/mm_isolation/mm_lazy_cr3` 全 PASS |
| fork/COW、exec、exit/wait、缺页、信号 | 未开始 | — |

## 阶段 5（L5）：网络 — 完成

| 项 | 状态 |
|---|---|
| PCI 枚举（0xCF8/0xCFC，BAR 解析与运行时分配） | 完成 |
| `drivers/net/virtio_net.c`（legacy virtio 1.0，RX/TX 队列） | 完成 |
| `netdev` 注册表 / 以太网收发 / 长度契约 | 完成 |
| ARP 请求应答 + 16 条邻居表 | 完成 |
| IPv4（校验和、分片丢弃、广播接收） | 完成 |
| ICMP echo（请求/应答） | 完成 |
| UDP + 端口表 + DHCP 客户端探测 | 完成 |
| TCP（三次握手、停止等待重传、收发、FIN） | 完成 |
| socket 系统调用（socket/bind/connect/listen/accept/send/recv/sendto/recvfrom/netinfo/ping） | 完成 |
| 用户态 `/bin/nettest`、shell `netinfo`/`ping` | 完成 |

门禁：`tests/level_L5.sh` 12/12 PASS。实测链路：
`net: virtio-net mac=52:54:00:12:34:56` → `arp: who-has 10.0.2.2 tell 10.0.2.15`
→ `arp: reply 52:55:0a:00:02:02 10.0.2.2` → `icmp: 10.0.2.2 seq=0 reply`
→ `udp: dhcp offer 10.0.2.15` → `nettest: tcp echo ... / udp echo ... / PASS`。

本轮修掉的网络缺陷（每条都是实测定位）：
- virtio-net 的每个缓冲区必须带 10 字节 `virtio_net_hdr` 前缀，直接塞裸以太网帧时
  设备把帧头当属性头解析，报文全废（TX 看起来成功、RX 一个包都不来）。
- RX 队列的 `avail->idx` 必须在 `DRIVER_OK` 之后再 notify，否则设备忽略。
- IPv4/ICMP/UDP/TCP 校验和写成了主机字节序，必须 `net_htons()` 后再写入。
- `lookup` 之外的第二类：无。
- `ipv4_input` 原先丢弃目的地址为广播的报文，DHCP OFFER 收不到。
- BAR0 未被固件分配的 PCI 设备（热插拔）需要自己写 BAR：新增 `pci_bar_size()` /
  `pci_assign_io_bar()` / `pci_bar_in_use()`。

## 阶段 6（L6）：热插拔与外部存储 — 完成（轮询式）

| 项 | 状态 |
|---|---|
| `drivers/block/virtio_blk.c`（legacy virtio-blk，请求链 3 描述符） | 完成 |
| PCI 设备扫描线程（2 s 周期，ATA + virtio-blk） | 完成 |
| 热插拔后自动分配 BAR、注册 `vda`、读扇区 0 校验签名 | 完成 |

门禁：`tests/level_L6.sh` 5/5 PASS。用 QMP `device_add virtio-blk-pci` 热插拔一块
16 MiB 镜像，串口出现 `blk: hotplug vda 32768 sectors sig=4652454158484f54`
（签名即 `FREAXHOT`），随后 `blk: vda 32768 sectors (16 MiB)` 注册到块层。

限制：热插拔检测是轮询，不解析 ACPI 热插拔事件；ext2 目前只支持单实例挂载，
新盘只能按块设备访问，不能同时挂第二个 ext2。

## 阶段 7（L7）：安全 — 完成（基础部分）

| 项 | 状态 |
|---|---|
| 每个任务 `uid`/`gid`，fork 继承、exec 保留 | 完成 |
| `FX_getuid` / `FX_getgid` / `FX_setuid` / `FX_setgid` | 完成 |
| 写路径权限检查（创建/写/删除/建目录需要 root） | 完成 |
| 审计环形缓冲 + `FX_audit` + shell `audit` | 完成 |
| inode mode（ramfs）：cpio 按归档权限位落地，`FX_chmod`/`/bin/chmod` | 完成 |
| 读路径按 mode 判定（非 root 需要 other 读位），拒绝写审计 | 完成 |

门禁：`tests/level_L7.sh` 10/10 PASS。实测：`setuid 1000` 后 `cp`/`mkdir` 被拒、
`setuid 0` 返回 EPERM、审计里能看到 `write denied` / `mkdir denied`。
修复过程中发现并修掉一个真实提权缺陷：fork 出来的子任务 `uid` 被清零，
非特权进程 fork 后即变回 root。

已实现：ramfs inode 带 mode/uid/gid，cpio 按归档权限位落地，`chmod` 可改，
非 root 读需要 other 读位（实测 `chmod 000` 后 root 仍可读、uid 1000 被拒并记审计）。
ext2 与 procfs 已接入同一套读权限判定（`vfs_ops.mode`）：ext2 从 inode 取 mode，
procfs 恒为 0444。限制：还没有 chown/setuid 位语义，ext2 的写路径仍是 root-only。

## 阶段 8（L8）：资源控制与 procfs — 第一块完成

| 项 | 状态 |
|---|---|
| 每 mm 用户页记账（`mm->nr_pages`，映射/COW/exec 全路径一致） | 完成 |
| 内存上限 `mm->max_pages`，`FX_map` 预检 + `mm_map_page` 硬上限 | 完成 |
| fork 继承上限、exec 保留上限 | 完成 |
| `FX_cgroup(op, value)`：设上限 / 查用量 / 查上限 | 完成 |
| procfs：`/proc/{uptime,meminfo,tasks,version,audit}` | 完成 |
| PS/2 键盘（IRQ1、set-1 扫描码、Shift/Caps、回车/退格/Tab） | 完成 |
| 终端输入双路：键盘环形缓冲 + 串口轮询 | 完成 |
| 用户态 `/bin/memtest`、shell `cgroup` | 完成 |

门禁：`tests/level_L8.sh` 12/12 PASS。实测：`cgroup 4` 后 `memtest 32` 返回
`map 32 MiB refused (-12)`，`memtest 2` 正常；`cgroup 0` 复位后 32 MiB 可映射。
发现并修复两个继承缺陷：fork 未复制 `max_pages`、exec 新建 mm 后上限丢失
（表现为限制"设了但不生效"，只有同进程内才生效）。

### 阶段 8 第二块（CPU 限额 / ACPI 电源 / 等待队列）

| 项 | 状态 | 证据 |
|---|---|---|
| 每 mm 页记账 + 内存上限 | 完成 | `FX_cgroup`、fork/exec 继承 |
| **CPU 限额** | 完成：`cpu_quota_pct` + 100ms 周期记账，超限在 `sched_tick` 入 sleeper 链节流；fork 继承；`FX_cgroup(3/4/5)`；shell `cpu [pct]` | `cpu 25` 后 `/bin/cpuburn 200000000` 606ms → 2435ms（4.0x），复位后 607ms |
| **ACPI 电源** | 完成：RSDP→XSDT/RSDT→FADT→PM1a_CNT，S5 关机与 reset；`FX_shutdown`(0x402)/`FX_reboot`(0x403)；shell `poweroff`/`reboot` | QEMU 实测 `poweroff` 后 0.6s 断电退出 |
| **等待队列** | 完成：`kernel/sched/wait.c`，`wait_prepare_block` 在 wq 锁内入队+置 BLOCKED（防丢唤醒），锁序 obj→wq→sched | 管道与 tty 阻塞读改为唤醒式，开机空闲调度切换 ~1000/s → ~250/s |
| procfs | 完成：`/proc/{uptime,meminfo,tasks,version,audit}` | `tests/level_L8.sh` |
| PS/2 键盘 + 串口双路输入 | 完成：键盘 IRQ1、串口 RX IRQ 经 `console_input_wait` 唤醒阻塞读 | `tests/tty.sh` 10/10 |

架构修复（同一轮）：
- **exec CR3 竞态**：ELF 加载改走直接映射，`t->mm/t->cr3` 与 CR3 切换在
  irq_save 临界区内原子提交，消除"exec 期间被抢占 → 用户态带着已销毁地址空间"
  的间歇性 segfault（150 轮压测零复现）。
- **帧缓冲丢字符**：改为先滚屏再画字，光标停在 `fb_cy == fb_rows` 时不再把字符
  画进帧缓冲之外；init 的 handoff 输出提前到 fork 之前，消除与子进程横幅的竞态。
- `sched_kill` 改用 `task_wake_locked`（保持 sleeper 链不变量）；
  `sched_sleep_ms`/`sched_wait` 增加 percpu 就绪守卫；idle 循环补 `sti()`。
- 字体改为宿主机真实 PSF 字体（`scripts/gen_font.py`，ter-v16b 8x16，1x 缩放）。

## 阶段 8/9 剩余项

阶段 2（VFS/page cache/mmap/COW）、阶段 3（块层/ext2/initramfs）、阶段 4（用户态
libc/shell/coreutils/包管理）、阶段 5（网络）、阶段 6（热插拔）、阶段 7（安全基础）
均已有对应门禁。尚未实现的是：

| 待办 | 现状 | 计划 |
|---|---|---|
| ~~cgroup CPU 限额与统计~~ | 完成：`cpu_quota_pct` + 100ms 周期记账，超限在 `sched_tick` 入 sleeper 链节流；`FX_cgroup(3/4/5)`；实测 25% 配额把 606ms 拉长到 2435ms | — |
| ~~ACPI 表解析 / 关机~~ | 完成：RSDP→XSDT/RSDT→FADT→PM1a_CNT，S5 实测 0.6s 断电；`FX_shutdown`/`FX_reboot`；shell `poweroff`/`reboot` | 解析 DSDT `_S5` 取真实 SLP_TYP |
| ~~procfs~~ | 完成：`/proc/{uptime,meminfo,tasks,version,audit}` | — |
| ~~按 inode mode 的完整权限模型~~ | 完成：vfs_node 带 mode/uid/gid；open/create/mkdir/unlink/chdir/readdir/exec 逐位判定；`FX_chown`；`permtest` + L9 | — |
| ~~eBPF~~ | 完成（classic BPF 子集）：`FX_filter` 挂到套接字，收包路径过滤；`filtertest` + L9 | 扩展 ALU/JMP 指令与 map |
| ~~PID namespace~~ | 完成：`pid_ns` local/global 映射，`FX_unshare(CLONE_NEWPID)`，`getpid/getppid/kill/wait` 翻译；`pidnstest` + L9 | — |
| ~~mount namespace~~ | 完成：挂载表移入 `struct mnt_ns`（引用计数、fork 共享、`FX_unshare(CLONE_NEWNS)` 复制）；`mntnstest` 在新 ns 内挂载/卸载，shell 侧不可见；L9 9.33/9.34 | 传播标志（MS_SHARED/SLAVE） |
| ~~第二个 ext2 实例挂载~~ | 完成：`struct ext2_fs` 实例化，page cache 键带实例号；`FX_mount`/`FX_umount`；同一设备可挂 3 处（L9） | 按设备名自动多挂 |
| ~~sysfs 设备模型~~ | 完成：`/sys/{block,class/net,bus/pci/devices,devices/pci0000:00}`，只读合成节点；块设备 `size`/`dev`，网卡 `address`/`mtu`/`operstate`/`statistics/*`，PCI `vendor`/`device`/`class`/`irq`；L9 9.28~9.32 | 可写属性与驱动绑定 |
| ~~内核侧 irqsoff 追踪~~ | 完成：`irq_save`/`irq_restore` 挂钩，按 CPU 记录最长关中断区间与返回地址；`irqsoff=1` 启动自检，`/proc/irqsoff` 导出；L1 1.8 | 记录完整调用栈而非单地址 |
| ~~内核模块加载（最小集）~~ | 完成：root-only `FX_init_module`/`FX_delete_module`，ET_REL x86_64 加载、受限内核符号导出、重定位边界与溢出检查；`/proc/modules`、`insmod`/`rmmod`/`lsmod`；L9 9.35~9.39 | 模块签名、W^X、回调引用计数与依赖管理未实现；不能加载不可信模块 |

## 阶段 9（L9）：多租户与隔离

`tests/level_L9.sh` 37 项全绿，覆盖：

| 能力 | 判据 |
|---|---|
| 权限模型 | 0600 拒读、0444 拒写、0700 拒穿越、0644 拒执行、非属主拒绝 chmod、非 root 拒绝 chown、0755 目录拒建、0777 允许、stat 报真实 mode/uid/gid |
| classic BPF 过滤 | drop-unless-K 程序滤掉 DROP 回包、accept-all 程序放行、ALU 程序与 detach |
| ext2 多实例 | 自动挂到 /mnt，同一设备再挂 /mnt2、/mnt3，三处各自可读，umount 后路径消失 |
| PID namespace | namespace 内 pid=1、ppid=0，namespace 外仍见全局 pid，未知标志被拒 |
| sysfs | 顶层 block/bus/class/devices；块设备容量；PCI class；网卡 MAC 与 statistics 目录 |
| mount namespace | `FX_unshare(CLONE_NEWNS)` 后挂载/卸载只作用于本进程，shell 的挂载表不受影响 |
| 模块最小集 | ET_REL 的 `-mcmodel=large` 装载与卸载、`/proc/modules` 列表、非 root 拒绝、用户指针/ELF/重定位越界拒绝及重复加载/卸载 |

## 引导器差距

| 文档要求 | v0.1.0 状态 |
|----------|-------------|
| UEFI x86_64 启动 | 完成（自研 PE32+，无 gnu-efi） |
| BIOS Legacy 启动 | 完成（MBR + stage1 + stage2，A20/LBA48/E820/页表/长模式） |
| 从 FAT32/ext2 读内核（BIOS） | 部分：内核位于保留 LBA 区；FAT32 读取仅 UEFI 路径 |
| GOP 图形菜单/主题/倒计时 | 部分：GOP 菜单、倒计时、进度条、ASCII 默认主题；无 PNG 主题 |
| 多内核选择/编辑/命令行 | 部分：多 menuentry 选择；编辑模式与命令行模式未实现 |
| SATA/NVMe/USB/光盘 | 部分：ATA PIO（IDE/AHCI 兼容）；USB/CD 未实现 |
| Secure Boot 检测与拒绝 | 未实现 |
| EFI 变量写入 BootOrder | 未实现（依赖可移动路径 EFI/BOOT/BOOTX64.EFI） |
| initrd 装载 | UEFI 路径可读文件并传 tag；BIOS 路径未接 |
| 引导计数与 recovery 回退 | 未实现 |

## 已知缺陷

| 编号 | 缺陷 | 计划 |
|------|------|------|
| TD-01 | `sleeper_head` 曾是全局单链表，SMP 后两个 CPU 会同时操作同一睡队 | 已修（N-023 改为 per-CPU 睡队；跨核唤醒见 TD-05） |
| TD-02 | BIOS 引导器不解析 freax.cfg，测试参数无法传到内核 | N-020 D2 |
| TD-03 | UEFI 菜单曾用假时钟累加，倒计时被拉长 | 已修（N-020 D1，TSC 校准，实测 5043–5049ms） |
| TD-04 | `check_fairness` 曾间歇性丢失 `[fair]` 结果行（约 3/8） | 已修（N-023：`console_emit` 写串口期间 `preempt_disable()`，持锁者不再被切走；`check_fairness` 连跑 16 次全绿） |
| TD-05 | `sleeper_head` 已 per-CPU，但阻塞/唤醒仍假定同核 | N-024 起需要跨核唤醒路径，否则 AP 上的任务可能永不醒 |
| TD-06 | `irqlat` 的 p99 在 TCG 下贴近噪声底：同一份 N-022 代码空载实测 202–212 µs、带 shell 负载 36–59 µs，交付时曾测得 35 µs | **已定位并解决（测量环境）**。判据不变（50 µs）。第四轮证据链：① 宿主直接用 `clock_nanosleep(TIMER_ABSTIME)` 测 1 ms 唤醒，p50 迟到 56.5 µs；② 该进程 `PR_SET_TIMERSLACK=1ns` 后 p50 降到 6.5 µs，确认 50 µs 地板就是 Linux 默认 timer slack；③ 同一镜像 KVM 下 p99=1–6 µs；④ 改动前基线提交在 TCG 下复现 68–79 µs。故 `irqlat.py` / `1h.sh` 改为自动选择 KVM（无 `/dev/kvm` 时回退 TCG），输出带 `accel=` 字段 |
| TD-07 | 被唤醒的任务会带着 IF=0 继续运行，导致整机停表（单个纯计算线程即可冻结系统） | 已修（N-023：`sched_switch` 用 `pushfq/popfq` 把 RFLAGS 纳入任务上下文，`task_initial_frame` 同步 8 槽布局） |
| TD-09 | TCG 下 guest 时钟相对墙钟偏慢：soak 跑满 3600 s 墙钟，guest uptime 只有 2423 s（tick 相对 guest 时间仍准，2.415e6/2423 s ≈ 1000 Hz） | 长跑判据按 guest uptime 换算，不要用墙钟折算 tick |
| TD-08 | 唤醒延迟被钉在 1/HZ：`sched_block()` 只置 BLOCKED 与出队，从不调用 `schedule()` | 已修（N-027：`sched_block()` 末尾调度；唤醒延迟 worst 54 us / avg 2 us） |


1. 内核 text 以 2 MiB 页映射为可写，缺少 W^X 分离（需 4 KiB 页表）。
2. 页数组按每页 64 字节计算，2 GiB 内存约占 32 MiB，后续压缩 `struct page`。
3. 无 SMP 锁序验证（lockdep 等价物）与 KASAN 等价物，仅有编译期断言。
4. BIOS 引导器未校验内核 ELF 与 `.freax.image` 的一致性（直接读取平铺镜像并扫描 magic）。
5. 帧缓冲控制台每个字符逐像素写入，刷屏较慢（BIOS 路径 1 秒约 30 行）。

## 修复记录（本次开发中定位并解决的真实缺陷）

| 症状 | 根因 |
|------|------|
| OVMF 拒绝加载 BOOTX64.EFI（Unsupported） | GNU ld 生成的 PE 布局不被接受，改用 lld-link |
| 切换 CR3 后立即三重故障 | 恒等映射只覆盖 1 GiB，固件运行在 2 GiB 处 |
| 内核打印到一半死锁 | panic 在持 printk 锁的上下文再次进入 printk |
| mm_get_info 写入野指针 | `boot_stack_top` 被放在栈数组之前，栈向下覆盖 .bss |
| 页表切换后栈写保护 | 2 MiB 页把 text 的只读属性扩散到整个镜像 |
| ltr 挂起 | TSS 描述符缺少高 32 位基址 |
| BIOS 引导无输出 | stage1 读描述符偏移错位 4 字节；DAP 指针覆盖地址寄存器 |
| BIOS 进入内核即 panic | 内存图切分未保留尾部区间，页数组覆盖内核 .bss |

## 阶段 2（N-031 ~ N-037）已完成

| 卡 | 内容 | 状态 |
|---|---|---|
| N-031 | 每任务 CR3、惰性切换 | 完成 |
| N-032 | fork + COW | 完成 |
| N-033 | exec（ramfs ELF） | 完成 |
| N-034 | exit / wait / 僵尸回收 | 完成 |
| N-035 | 缺页：COW / 按需清零 / SIGSEGV | 完成 |
| N-036 | 信号（SIGKILL / SIGSEGV / SIGCHLD） | 完成 |
| N-037 | L2 门禁 | 10/10 PASS |

报告：`artifacts/phase2/report.md`、`artifacts/L2/report.md`。
门禁：`make check` 0/0，`make test` 双固件 PASS，`tests/level_L2.sh` 10/10。

加固（第二轮）：
- syscall 入口栈改为 per-CPU 固定槽（%gs:16 / %gs:24），消除 SMP 抢占覆盖；
- 用户任务固定投递到 CPU0 队列，避免共享 TSS.RSP0 在跨核中断时错栈；
- sys_kill 只允许终止 TF_USER 且 pid > 1 的任务，非用户任务返回 EPERM；
- ELF 拒绝 ET_DYN（暂不做重定位）；
- 用户栈 VMA 扩到 16 页，按需缺页增长，实测 32 KiB 局部数组可正常使用。

剩余技术债：TD-11 BIOS 未传 initrd、TD-12 信号无用户 handler、
TD-13 fd 表未按进程复制、TD-14 共享 TSS 需改 per-CPU。

## 阶段 3 起步：块层 + ext2 只读

| 项 | 状态 |
|---|---|
| 块设备抽象 `blkdev` | 完成 |
| ATA PIO 驱动（LBA28/48，主通道主从） | 完成 |
| ext2 超级块解析 / 组描述符 / inode 表 | 完成 |
| ext2 目录遍历（12 个直接块） | 完成 |
| ext2 文件读取（直接 + 单/双/三级间接块） | 完成 |
| VFS 挂载表 + 路径解析 + ops 分派 | 完成 |
| ext2 注册到 VFS（/mnt），用户态可 open/read/stat | 完成 |
| page cache / writeback | 未实现 |
| ramfs 迁移为 VFS 节点 | 未实现 |
| ext2 写支持（块/inode 分配、目录项插入、间接块分配） | 完成 |

门禁：`tests/level_L3.sh` 15/15 PASS（含 e2fsck 一致性与宿主可读回）。

安全审查修复：
- ext2 三级间接块缺少 index 上界，越界读块缓冲；
- fs_read/fs_write 在持有 fd_lock 期间做 ATA PIO，导致毫秒级关中断，
  改为锁内只取 inode/pos，I/O 在锁外执行。

## 阶段 3 完成

- 块层、ATA PIO（读/写）、ext2 读写、page cache、VFS 挂载与路径解析全部打通。
- 内核写入的文件经 `e2fsck -fn` 校验为干净（rc=0），宿主 `debugfs` 可直接读出内容。
- 写路径修复的关键缺陷：superblock 整块重写会抹掉未建模字段（reserved GDT 等），
  改为读-改-写；`i_blocks` 按实际分配块数重算，而非按文件长度。

## 阶段 4 起步：freaxlibc

| 项 | 状态 |
|---|---|
| 系统调用封装（`fx_syscall1/3`） | 完成 |
| string 家族（mem*/str*/atoi） | 完成 |
| `vsnprintf` / `snprintf` / `printf` / `puts` | 完成 |
| 堆分配（`FX_map` 支撑的 bump 分配器） | 完成 |
| 自检程序 `/bin/libctest` | 完成，退出码 0 |
| 内核 PT_INTERP + auxv（AT_PHDR/AT_ENTRY/AT_BASE/AT_PAGESZ） | 完成 |
| ld.so 实现与 .so 加载 | 完成，`/bin/dyntest` 实测 `dyn: add=42 mul=42` 且退出码 0 |
| 用户态 shell（fsh：help/echo/cat/stat/ls/pid/sysinfo/sleep/exit 全内建） | 完成 |
| exec argv（栈构建 + start.S 传参） | 完成，`/bin/argtest` 实测 argc=3 |
| 独立 coreutils 二进制（cat/echo/stat/ls/mkdir/rm/cp/mv/wc/head） | 完成，经 `exec` 带 argv 运行 |
| 包管理 `fxpkg` | 完成：`list/info/install`，镜像内置 `greet` 包，安装后可直接运行 |
| `FX_mkdir` / `FX_unlink` 系统调用 | 完成 |

门禁：`tests/level_L4.sh` 18/18 PASS（含 4.16 动态链接、4.17 coreutils、4.18 包管理）。

shell 相关修复：`FX_read(0)` 在 `len==1` 时丢弃字节导致死循环；`\r` 未归一化为换行；
`serial_irq_enable()` 原先只在内核 shell 启动时调用，改到 `kmain` 统一启用。

已知限制：`free()` 是空实现，堆只增不减；`printf` 缓冲区 512 字节；
没有格式化浮点。

本轮修复的关键缺陷：
- `ELF_STACK_PAGE` 宏缺括号，argv 被写到栈页之外；
- `fsh` 调用 `run_external(argv)` 时传的是函数参数（fsh 自身 argc=0 时为 NULL），
  应为本地 `args`，导致 `strchr_(NULL)` 崩溃。这一条用二分（argtest 0..5 全部通过、
  从 shell 调用必崩）定位到「fsh 自身 argv 为 NULL」。

动态链接的四个真实缺陷（本轮全部定位并修复）：
- ld.so 用 `-fno-pic` 链接在 0x400000，内核却把它装到 0x8000000，
  所有绝对地址（字符串、GOT、函数指针）都落在主程序区域 —— 这是"无输出 + 退出码 1"的总根因。
  改为 `x86_64-elf-ld -Ttext-segment=0x8000000`，按实际装载地址链接，不再需要重定位。
- `load_interp` 映射时又叠加了一次 base（`base + p_vaddr`），改为按 `p_vaddr` 直接映射，
  复用 `map_segment`，并拒绝 `p_vaddr < ELF_INTERP_BASE` 的解释器。
- AT_PHDR 传的是解释器的 phdr，且用文件偏移 `e_phoff` 计算。改为从主程序的 PT_LOAD
  反推 phdr 的虚拟地址（新增 `phdr_vaddr`），解释器才能正确找到主程序的 PT_DYNAMIC。
- `lookup` 命中主程序的未定义符号（value=0）就返回，永远轮不到 .so；
  改为从后往前搜并跳过 `SHN_UNDEF`。库映射还必须带 `PROT_EXEC`，否则取指故障（err=15）。
- `.so` 固定映射在 0x30000000，避开 fxlibc 堆从 0x10000000 起的地盘。

抖动根因（已定位并修复）：`sched_wait()` 把「扫描僵尸子进程」和「把自己置为
TASK_BLOCKED」拆成了两个临界区，子进程恰好落在中间退出时 `wake_parent_locked()`
看到父进程仍是 RUNNING，唤醒直接丢失，父进程随后永久阻塞 —— 表现为 init 停在上层
自检（fork-stress/libc-test 之后无输出），shell 永远起不来。修复为单临界区检查+阻塞。
另外两处同源问题也一并修好：
- `TSS.rsp0` 与 syscall 入口的 per-CPU 内核栈只在 exec/fork 时设置一次，
  任务切换后不更新，中断/系统调用会压到别的任务的内核栈上。
  现在 `schedule()` 每次切换都调用 `syscall_set_user_context(next->kstack_top)`。
- `sched_exit()` 里 `trace_add()` 用了未初始化的 `mm` 指针。
修复后连续 50 次开机（含 6 路 CPU 负载）+ 11 次 L4 门禁 + 7 次 L3 门禁零失败，
门禁的重试兜底已移除。

排查记录：加 `exec-ok` / `dbg exit` 探针后失败率反而升高，原因是 32 次 fork 压测每次
退出都打印，串口输出量激增导致 QEMU chardev 反压，进一步拖慢启动。说明该问题与
串口吞吐/时序强相关，探针本身会改变现象（观察者效应）。已实现内存环形缓冲 trace（`trace=1` 启动参数，12 秒后一次性 dump）：
记录任务创建/退出/唤醒/未命中唤醒四类事件。
用该方式连测 5 次均正常（SHELL 出现），说明抓取本身仍有观察者效应，
尚未捕获失败样本。
