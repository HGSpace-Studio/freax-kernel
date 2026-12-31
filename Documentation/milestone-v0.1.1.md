# Freax v0.1.1 里程碑规范（v0.1.0 → v0.1.1）

本文件是 v0.1.1 的唯一施工图。执行者按卡片顺序推进，不得跳卡、不得合并卡。

---

## 0. 给执行模型（DeepSeek V4.1 Flash 1017）的阅读说明

你的上下文有限，按以下顺序读，不要一次读完：

1. 永远先读 **第 1 节（范围）** 和 **第 9 节（禁止行为）**——这两节决定你会不会白干。
2. 只读 **当前这一张卡**，不要预习后面的卡。
3. 每张卡的第一句是「你现在在哪」，先确认起点状态再动手。
4. 每张卡的「验收」一节是可复制粘贴的命令。**跑不出退出码 0 就是没完成。**
5. 卡与卡之间不共享记忆。所有需要的上下文都写在本卡内，不要假设"我记得上一轮"。

三条铁律，任何情况下不得违反：

- **验收命令跑不通 = 未完成。** 不允许写"基本完成""已完成大部分"。
- **不允许为了通过而修改测试、放宽阈值、跳过用例、关闭功能。**
- **上下文快用完时，停下当前卡，写出进度报告，不要强行收尾。**

---

## 1. 范围界定

### v0.1.1 是什么

**阶段 1（并发内核）+ 阶段 2（进程与用户态）完成**，达到 L1 + L2 能力。

### v0.1.1 不是什么

| 不做 | 原因 |
|---|---|
| VFS / ext2 / page cache | 属阶段 3，v0.2.0 |
| 网络协议栈 | 属阶段 5 |
| libc / ld.so / shell 生态 | 属阶段 4，v0.2.0 |
| USB / PCI / 热插拔 | 属阶段 6 |
| cgroup / namespace / eBPF | 属阶段 8 |
| 真实硬件适配 | 只保证 QEMU，真机留到 L5 之后 |

### 与 v0.1.0 的关系

v0.1.0 是"能启动的骨架"。v0.1.1 是"能跑多进程的操作系统"。
两者之间不是增量修补，是**并发模型的引入**——这是全项目最难的一段。

---

## 2. 起点状态

v0.1.0 已交付（当前仓库 HEAD）：

```
内核 12135 行，74 个文件
make test  → UEFI PASS / BIOS PASS
make check → 0 error / 0 warning
时钟       → 5/5 通过（0.999–1.004）
内核自检   → 39/39
```

已有能力：

- [x] 引导 ABI 校验（magic/abi/size/checksum）
- [x] memblock / buddy / slab / 页表重建
- [x] IDT 32 异常 + 16 IRQ，panic 回溯
- [x] printk 环形缓冲 + 双控制台
- [x] 简单的轮转调度器 + 内核线程 + 协作式切换
- [x] ring3 系统调用（write/read/exit/getpid/yield/brk/mmap）
- [x] ramfs + cpio + initramfs
- [x] 串口 shell（13 条命令，**当前默认未启用**）

尚未具备：

- [ ] 多核（`-smp 4` 只上线 1 核）
- [ ] 抢占式调度（`pick_next()` 是 FIFO，`vruntime` 未参与选择）
- [ ] 真正的阻塞/唤醒（心跳线程用 TSC 忙等）
- [ ] 每任务 CR3（当前所有任务共享一张页表）
- [ ] fork / exec / wait
- [ ] COW、缺页处理、信号
- [ ] LAPIC / IOAPIC / AP 启动
- [ ] RCU、lockdep 等价物

---

## 3. 终点：能力矩阵

### L1 —— 并发内核

| # | 判据 | 验证方式 |
|---|---|---|
| 1.1 | `-smp 4` 时 4 个 CPU 全部上线 | 串口出现 `4 CPUs online` |
| 1.2 | 抢占式调度：高优先级任务唤醒延迟 < 100 µs | `tests/sched/preempt.py` |
| 1.3 | 自旋锁压力 4 核 × 10⁶ 次无死锁、无告警 | `tests/sched/lockstress` |
| 1.4 | lockdep 检出故意构造的 ABBA 死锁 | `tests/sched/lockdep` |
| 1.5 | 定时器中断延迟 p99 < 50 µs | `tests/sched/irqlat.py` |
| 1.6 | RCU 宽限期正确，读侧无锁，压力下无泄漏 | `tests/rcu/stress` |
| 1.7 | 连续运行 1 小时无 panic、无 halt | `tests/soak/1h.sh` |

### L2 —— 进程与用户态

| # | 判据 | 验证方式 |
|---|---|---|
| 2.1 | 两个用户进程互不可见对方地址空间 | `tests/mm/isolation` |
| 2.2 | 用户态访问内核地址触发 #PF 而非读到数据 | `tests/mm/uaccess` |
| 2.3 | fork 后 COW 正确（父写子不变，子写父不变） | `tests/proc/cow` |
| 2.4 | fork 1000 次，进程表 / 页表 / slab 零泄漏 | `tests/proc/forkstress` |
| 2.5 | exec 从 ramfs 加载 ELF，argv/envp/auxv 正确 | `tests/proc/exec` |
| 2.6 | exit 后僵尸被 wait 回收，孤儿挂到 init | `tests/proc/exit` |
| 2.7 | 缺页处理：按需分配 + 栈自动扩展 | `tests/mm/fault` |
| 2.8 | 信号：SIGSEGV 杀进程、SIGCHLD 唤醒 wait | `tests/proc/signal` |

---

## 4. 任务卡总览

| 卡 | 标题 | 依赖 | 预估 |
|---|---|---|---|
| N-021 | 调度器修正 | — | 2 天 |
| N-022 | LAPIC / IOAPIC / APIC Timer | N-021 | 3 天 |
| N-023 | per-CPU 与 GS 基址 | N-022 | 2 天 |
| N-024 | AP 启动（SMP） | N-023 | 4 天 |
| N-025 | lockdep 等价物 | N-023 | 4 天 |
| N-026 | RCU 最小集 | N-025 | 4 天 |
| N-027 | L1 门禁汇总 | N-021~026 | 3 天 |
| N-031 | 每任务 CR3 | N-027 | 3 天 |
| N-032 | fork + COW | N-031 | 5 天 |
| N-033 | exec | N-032 | 3 天 |
| N-034 | exit / wait / 僵尸回收 | N-033 | 3 天 |
| N-035 | 缺页处理 | N-032 | 4 天 |
| N-036 | 信号 | N-034 | 4 天 |
| N-037 | L2 门禁汇总 | N-031~036 | 3 天 |

**总预估 ≈ 45 个工作日。** 这是"跑通"的时间，不含反复调试。

---

## 5. 任务卡详情

### N-021 调度器修正

**你现在在哪：** v0.1.0 的调度器是 FIFO 轮转，`pick_next()` 用 `list_first_entry`，`account()` 算出的 `vruntime` 从未参与选择。心跳线程用 `time_sleep_ms()` 忙等。shell 因为忙等轮询串口被判定"饿死心跳"，于被默认关闭。

**目标：** 让调度器真正按 vruntime 选择，心跳与 shell 共存，shell 恢复默认启动。

**涉及文件：**
```
kernel/sched/core.c         pick_next / schedule / sched_yield
kernel/sched/switch.S       上下文切换
init/main.c                 heartbeat_main
kernel/shell.c              串口读循环
```

**必须做的改动：**

1. `pick_next()` 改为遍历 run_queue 取 `vruntime` 最小者。run_queue 用有序链表（按 vruntime 插入），或 RB 树。
2. `schedule()` 去掉 `if (next == prev) return;` 的提前返回。改为：若 `prev` 仍在队列且其 vruntime 不大于 `next`，保持当前任务但**必须更新 `last_run_tsc`**。
3. `heartbeat_main()` 不再使用 `time_sleep_ms()`。改为：`sched_block()` 后由 hrtimer 唤醒。若 hrtimer 尚未实现，用 tick 计数器 + 等待队列临时实现，但**不允许忙等**。
4. `shell` 串口读从轮询改为 `sched_block()` + IRQ4 唤醒。
5. `shell_start()` 接回 `init/main.c` 启动路径。

**接口契约（不可改）：**
- `struct task` 字段不得重排（其他模块依赖偏移）
- `sched_yield / sched_block / sched_wake` 签名不变
- 调度相关结构体加 `_Static_assert`

**验收（逐条跑，贴原始输出）：**

```bash
make clean && make -j$(nproc)          # 退出码 0，无警告
make check                              # 0 error / 0 warning
make test                               # UEFI PASS / BIOS PASS

# 1. shell 默认启用
bash tests/run_tests.sh && grep -q "freax>" artifacts/uefi/serial.log

# 2. 连续 20 次启动，uptime 门禁 20/20
bash tests/stability.sh --runs 20       # 必须输出 20/20

# 3. 心跳间隔 1000±50ms，连续 30 个采样
python3 tests/time/check_heartbeat.py artifacts/uefi/serial.log --samples 30

# 4. shell 死循环时心跳抖动 < 20ms
python3 tests/sched/check_preempt.py --spinner shell --max-jitter 20

# 5. 调度公平性：3 个不同权重任务跑 10 秒，CPU 占比误差 < 10%
python3 tests/sched/check_fairness.py --weights 1,2,4 --duration 10
```

**禁止：**
- 用「降低心跳频率」「放宽门禁阈值」「shell 默认不启动」来通过
- 修改任何已有断言
- 把 `time_sleep_ms()` 当作线程等待手段（它只用于短延时校准）

**完成定义：** 上面 6 条全部退出码 0，且 `shell_start()` 在启动路径上被调用。

---

### N-022 LAPIC / IOAPIC / APIC Timer

**你现在在哪：** 中断走 8259 PIC，定时器走 PIT。单核。

**目标：** 用 LAPIC 接管本地中断，IOAPIC 接管外部中断，APIC Timer 替代 PIT 作为 tick 源。

**涉及文件：**
```
arch/x86_64/kernel/     新增 apic.c、ioapic.c、apic_timer.c
arch/x86_64/include/asm/ 新增 apic.h
kernel/timer/time.c     tick 源切换
```

**必须做的改动：**
1. 解析 ACPI MADT（从 boot_info 的 RSDP tag）得到 LAPIC 基址、IOAPIC 基址、CPU 数量
2. LAPIC 初始化：SIVR 使能、TPR 清零
3. IOAPIC 重定向表：把 IRQ0~15 映射到向量 32~47，屏蔽 8259
4. APIC Timer：周期模式，频率 = CONFIG_HZ，校准用 PIT 或 CPUID
5. 保留 `CONFIG_USE_PIC=y` 回退路径（MADT 缺失时用 8259 + PIT）

**验收：**

```bash
make check && make test
# 1. 串口出现 "apic: lapic=0xfee00000 ioapic=0xfec00000 cpus=1"
grep -q "apic:" artifacts/uefi/serial.log
# 2. 关掉 PIC 后系统仍收时钟中断（中断计数持续增长）
python3 tests/irq/check_tick.py artifacts/uefi/serial.log
# 3. 中断延迟 p99 < 50us（单核基线）
python3 tests/sched/irqlat.py --max-p99 50
```

**风险：** 某些 QEMU 配置下 MADT 不可用。回退路径必须真的能跑，不能只是"存在但没测"。

**完成定义：** 关掉 8259 后系统正常，且回退路径有独立用例覆盖。

---

### N-023 per-CPU 与 GS 基址

**你现在在哪：** 全局变量是单核视角，双核会互相踩。

**目标：** 建立 per-CPU 数据区，通过 `MSR_GS_BASE` 访问。

**涉及文件：**
```
arch/x86_64/kernel/percpu.c       新增
arch/x86_64/include/asm/percpu.h  新增
kernel/sched/core.c               run_queue 改为 per-CPU
kernel/locking/spinlock.c         自旋锁统计改为 per-CPU
```

**必须做的改动：**
1. `DEFINE_PER_CPU(type, name)` 宏，编译期分配，链接期收集到 `.percpu` 段
2. 每核的 per-CPU 区在启动时分配并写入 `GS_BASE`
3. `this_cpu_ptr()` / `raw_cpu_ptr()` 两套接口
4. 调度器的 run_queue、当前任务指针、tick 计数改为 per-CPU

**验收：**

```bash
make check && make test
# 1. 双核各自递增计数器，互不影响
python3 tests/cpu/check_percpu.py --cpus 2
# 2. this_cpu_ptr 在中断上下文正确（中断里读到的与被打断任务同核）
python3 tests/cpu/check_percpu_irq.py
```

**完成定义：** 双核下 per-CPU 变量零串扰。

---

### N-024 AP 启动（SMP）

**你现在在哪：** 只有 BSP 在跑。

**目标：** INIT-SIPI-SIPI 唤醒所有 AP，每个 AP 走完自己的初始化进入调度。

**涉及文件：**
```
arch/x86_64/kernel/smp.c          新增
arch/x86_64/kernel/trampoline.S   新增（16 位 → 32 位 → 64 位）
arch/x86_64/include/asm/smp.h     新增
init/main.c                       在合适时机启动 AP
```

**必须做的改动：**
1. trampoline 代码放到 1 MiB 以下固定地址（如 0x8000），必须 4 KiB 对齐
2. 按 MADT 的 LAPIC ID 逐个发 INIT → 等 10 ms → SIPI → 等 200 µs → SIPI
3. AP 进入 64 位后跳到 `ap_entry`，加载自己的 GDT/IDT/页表（共享内核页表）
4. AP 初始化：LAPIC、per-CPU（GS_BASE）、APIC Timer、栈
5. `cpus_online` 计数，BSP 等待所有 AP 报到（带超时，超时打印实际数量）

**验收：**

```bash
make check && make test
# 1. -smp 4 时 4 核全部上线
qemu-system-x86_64 -smp 4 ... && grep -q "4 CPUs online" artifacts/uefi/serial.log
# 2. 每核都能收到时钟中断（per-CPU tick 计数均 > 0）
python3 tests/smp/check_ticks.py --expect 4
# 3. 一小时内无 AP 失联
python3 tests/smp/check_alive.py --duration 3600
```

**风险：** AP 启动失败最常见的三个原因——trampoline 地址不对、页表没共享、栈没分配。超时后必须打印每个 LAPIC ID 的报到状态，否则无法定位。

**完成定义：** `-smp 1/2/4/8` 四种配置全部通过。

---

### N-025 lockdep 等价物

**你现在在哪：** 自旋锁没有顺序检查，ABBA 死锁只能靠运气发现。

**目标：** 记录锁获取顺序，检测循环等待并 panic 到具体位置。

**涉及文件：**
```
kernel/locking/lockdep.c          新增
include/freax/lockdep.h           新增
include/freax/spinlock.h          接入钩子
```

**必须做的改动：**
1. 每个锁有唯一 `struct lock_class`，`SPINLOCK_INITIALIZER(name)` 时注册
2. 维护「锁 A → 锁 B」的有向边集合
3. 每次加锁时检查新边是否形成环；形成则 panic 并打印完整环路径
4. `CONFIG_LOCKDEP=n` 时全部编译掉，零开销
5. 关闭中断的锁要额外记录 `irq_state`，检测「在关中断上下文获取可能睡眠的锁」

**验收：**

```bash
make check && make test
# 1. 故意构造 ABBA：两个线程以相反顺序拿 A、B
python3 tests/lock/lockdep_abba.py    # 必须 panic 且输出含 "circular dependency"
# 2. 正常路径无误报：跑完整 make test，lockdep 零告警
grep -c "circular" artifacts/uefi/serial.log   # 必须为 0
# 3. CONFIG_LOCKDEP=n 时性能损失 < 2%
python3 tests/lock/overhead.py --max 2
```

**完成定义：** 能抓到人为死锁，且对正常代码零误报。

---

### N-026 RCU 最小集

**你现在在哪：** 无 RCU，所有共享结构靠锁。

**目标：** 实现窄用途 RCU：读侧无锁，写侧复制并延迟回收。

**涉及文件：**
```
kernel/rcu/rcu.c           新增
include/freax/rcu.h        新增
```

**必须做的改动：**
1. `rcu_read_lock/unlock`（仅禁止抢占，不做原子操作）
2. `call_rcu(head, func)` 延迟回调队列
3. 宽限期：等待所有 CPU 都经过一次静止点（quiescent state），静止点由调度切换和 idle 提供
4. `synchronize_rcu()` 阻塞版本
5. 回调在 softirq 或专用 kthread 中执行

**验收：**

```bash
make check && make test
# 1. 读侧持有引用时，写侧不能释放对象
python3 tests/rcu/check_grace.py
# 2. 4 核压力：100 万次 rcu_read_lock + 1000 次 call_rcu，零泄漏
python3 tests/rcu/stress.py --readers 4 --loops 1000000
# 3. synchronize_rcu 在双核下正确等待
python3 tests/rcu/check_sync.py
```

**完成定义：** 压力测试下回调全部执行，无对象提前释放。

---

### N-027 L1 门禁汇总

**你现在在哪：** N-021~N-026 各自通过。

**目标：** 汇总跑通 L1 全部 7 条判据，出一份可审计报告。

**必须交付：**

```bash
bash tests/level_L1.sh
```

该脚本必须依次执行：

1. `-smp 4` 启动 → `4 CPUs online`
2. 抢占延迟：高优先级唤醒 < 100 µs
3. 锁压力：4 核 × 10⁶ 次临界区，lockdep 零告警
4. lockdep 检出 ABBA
5. 中断延迟 p99 < 50 µs
6. RCU 压力无泄漏
7. 1 小时 soak 测试

输出 `artifacts/L1/report.md`，每条判据一行：判据 / 实测值 / 阈值 / PASS|FAIL。

**完成定义：** `tests/level_L1.sh` 退出码 0，报告 7/7 PASS。

---

### N-031 每任务 CR3

**你现在在哪：** 所有任务共享一张页表；用户程序能看到内核映射项的结构（虽然 U/S=0）。

**目标：** 每个用户任务有独立 PML4；内核映射在所有任务中保持一致但 U/S=0。

**涉及文件：**
```
arch/x86_64/mm/paging.c       新增 address_space 概念
arch/x86_64/kernel/syscall.c  切页表
kernel/user.c                 用户地址空间创建
kernel/sched/switch.S         CR3 切换（惰性）
```

**必须做的改动：**
1. `struct mm_struct`：PML4 物理地址、VMA 列表、引用计数
2. 内核高位（PML4[511]）在所有 mm 间共享同一份子表
3. 用户区（PML4[0..255]）每 mm 独立
4. 切换任务时若 `prev->mm != next->mm` 才写 CR3（惰性 TLB）
5. 内核线程使用 `active_mm`（借用上一个 mm）

**验收：**

```bash
make check && make test
# 1. 两个用户进程互不可见
python3 tests/mm/isolation.py      # 进程 A 读进程 B 的地址必须 #PF
# 2. 用户态访问内核地址触发 #PF
python3 tests/mm/uaccess.py
# 3. 内核线程切换不导致 CR3 抖动
python3 tests/mm/check_lazy_tlb.py
```

**完成定义：** 隔离测试通过，且内核映射在所有 mm 中一致。

---

### N-032 fork + COW

**你现在在哪：** 只有一个用户任务，无法复制。

**目标：** `fork()` 复制地址空间，写时复制。

**必须做的改动：**
1. 复制 VMA 列表，页表项全部标只读 + COW 标记
2. 缺页时检测 COW 标记：若引用计数为 1，直接改可写；否则复制页
3. 页引用计数（`struct page.refcount`）正确增减
4. 复制 fd 表、信号处理表、凭据
5. 子进程返回 0，父进程返回 pid

**验收：**

```bash
make check && make test
# 1. COW 正确性
python3 tests/proc/cow.py
# 2. fork 1000 次，进程表/页表/slab 零泄漏
python3 tests/proc/forkstress.py --loops 1000
# 3. 父子 fd 表独立（子关闭不影响父）
python3 tests/proc/fd.py
```

**完成定义：** 三条全过，且 `free_pages` 回到基线 ±1%。

---

### N-033 exec

**目标：** 从 ramfs 加载 ELF，替换当前地址空间。

**必须做的改动：**
1. ELF64 加载：PT_LOAD 映射、BSS 清零、栈构建
2. 构建 `argv / envp / auxv`（AT_PHDR、AT_ENTRY、AT_PAGESZ、AT_RANDOM、AT_EXECFN）
3. 旧地址空间在成功加载后释放；失败时保留原进程
4. `#!` 脚本支持（可选，但要留接口）

**验收：**

```bash
python3 tests/proc/exec.py            # argv/envp 逐字节比对
python3 tests/proc/exec_fail.py       # 坏 ELF 返回 ENOEXEC，进程存活
```

**完成定义：** exec 后用户程序能读到正确的 argv。

---

### N-034 exit / wait / 僵尸回收

**目标：** 完整的进程生命周期。

**必须做的改动：**
1. `exit(code)`：释放地址空间与 fd，转为僵尸，唤醒父进程
2. 父进程不在 → 挂到 init（pid 1）名下
3. `wait4(pid, &status, options)`：阻塞等待，回收僵尸
4. 父进程先死 → 子进程重新挂靠

**验收：**

```bash
python3 tests/proc/exit.py
python3 tests/proc/orphan.py      # 孤儿被 init 收养
python3 tests/proc/zombie.py      # 僵尸被回收，进程表不增长
```

**完成定义：** 1000 次 fork/exit/wait 后进程表大小为 0（除 init 与内核线程）。

---

### N-035 缺页处理

**目标：** 按需分配、栈自动扩展、非法访问杀进程。

**必须做的改动：**
1. `#PF` 处理：识别 COW / 按需分配 / 栈扩展 / 非法访问
2. 栈扩展限制：距离栈顶不超过 256 KiB，且有上限
3. 非法访问 → `SIGSEGV` + `SIGINFO`（打印故障地址与指令指针）
4. 内核态缺页 → panic 并打印调用栈

**验收：**

```bash
python3 tests/mm/fault.py
python3 tests/mm/stack_grow.py
python3 tests/mm/segv.py         # 必须收到 SIGSEGV 而非 Kernel panic
```

---

### N-036 信号

**目标：** 最小可用信号集：SIGSEGV、SIGCHLD、SIGINT、SIGTERM、SIGKILL、SIGSTOP/SIGCONT。

**必须做的改动：**
1. 信号挂起位图 + 阻塞位图
2. 从内核态返回用户态前检查并递送
3. 用户信号栈（`sigaltstack`）
4. 系统调用被信号打断返回 `-EINTR`
5. SIGKILL / SIGSTOP 不可捕获

**验收：**

```bash
python3 tests/proc/signal.py
python3 tests/proc/sigchld.py
python3 tests/proc/sigkill.py    # SIGKILL 必须无法被忽略
```

---

### N-037 L2 门禁汇总

```bash
bash tests/level_L2.sh
```

输出 `artifacts/L2/report.md`，8 条判据逐项 PASS|FAIL。

**完成定义：** 退出码 0，报告 8/8 PASS。

---

## 6. 每张卡的固定动作

完成一张卡后，必须做三件事，缺一算未完成：

1. **提交**：单一 commit，信息格式 `subsys: 简述 (N-0xx)`
2. **更新** `Documentation/roadmap.md` 对应行状态
3. **写报告** 到 `artifacts/N-0xx/report.md`，必须含：
   - 全部验收命令的**原始输出**（不是总结）
   - 改动的文件清单与原因
   - 遇到的坑与解决方法（供后续卡参考）

---

## 7. 门禁规则

```
G1  上一张卡验收不过，不许开下一张。
G2  任何一张卡发现前面的卡有 bug，先修再继续，不许绕过。
G3  make check 不绿不许提交。
G4  测试红了不许提交。
G5  每张卡完成后必须有一次完整 make test。
G6  L1 / L2 门禁脚本必须能在干净环境（make clean 后）一次跑通。
```

---

## 8. 验收脚本规范

所有 `tests/` 下的脚本必须满足：

1. **退出码** 0 = 通过，非 0 = 失败。不允许只打印。
2. **不得用 `sleep` 等待异步结果**，必须轮询状态位或读取日志直到出现或超时。
3. **断言必须是数值或行为**，不允许 `grep -q "boot complete"` 这类只看字符串存在。
4. **每个脚本自带 `--help`**，说明参数与判据。
5. **超时必须显式**，默认 30 秒，长测试单独参数。

反例（禁止写进仓库）：

```bash
# 错：只检查字符串存在，内核崩溃前打印过也算通过
grep -q "boot complete" serial.log

# 错：用 sleep 掩盖竞态
sleep 5
check_result

# 错：放宽阈值让它过
if [ $jitter -lt 500 ]; then pass; fi   # 判据是 20ms，这里写成 500ms
```

---

## 9. 禁止行为

以下行为一旦出现，本轮工作判定为无效，必须回退重做：

| # | 禁止 | 说明 |
|---|---|---|
| 1 | 修改已有断言使其通过 | 测试是契约，不是草稿 |
| 2 | 把失败用例标为 skip / 环境不支持 | 同上 |
| 3 | 关闭功能换取绿灯 | 例：为了过门禁而让 shell 默认不启动 |
| 4 | 放宽阈值 | 20ms 的判据不能改成 500ms |
| 5 | 用 `sleep` 掩盖竞态 | 见第 8 节 |
| 6 | 写"基本完成""大部分完成" | 只有 PASS / FAIL |
| 7 | 引入第三方内核源码 | 可参考规范，不可复制实现 |
| 8 | 写叙述性注释 | 只允许契约注释（不变量/锁序/内存序/硬件时序/ABI） |
| 9 | 用魔数代替命名常量 | 所有硬件地址、位定义必须命名 |
| 10 | 新增无超时的轮询循环 | 所有等待必须有上限并报告超时 |

---

## 10. 交付物清单

v0.1.1 发布时必须有：

```
[ ] git tag freax-kernel-v0.1.1 + freax-bootloader-v0.1.1
[ ] include/freax/version.h 版本号 0.1.1，去掉 -dev
[ ] artifacts/L1/report.md   7/7 PASS
[ ] artifacts/L2/report.md   8/8 PASS
[ ] artifacts/uefi/ + artifacts/bios/ 最新截图与串口日志
[ ] Documentation/roadmap.md 阶段 1、2 全部标记完成
[ ] Documentation/ 新增 sched.md、smp.md、lockdep.md、rcu.md、mm-addrspace.md
[ ] make clean && make && make check && make test 一次跑通
```

---

## 11. 已知技术债（不在 v0.1.1 修复）

记录在案，防止遗忘：

| 债 | 影响 | 计划 |
|---|---|---|
| NTFS 只读、无写 | 无法写 NTFS 盘 | 长期不修 |
| 无 swap | 内存不足即 OOM | 阶段 3 |
| 无 page cache | 文件 IO 直接落盘，慢 | 阶段 3 |
| 共享内核页表高位映射未做 KPTI | 侧信道风险 | 阶段 8 |
| 无 KASAN 等价物 | 越界难发现 | 阶段 1 后续补 |
| shell 命令只有 13 条 | 日常不可用 | 阶段 4 |
| 帧缓冲逐像素渲染 | 刷屏慢 | 阶段 6 |

---

## 12. 多智能体并行规范

单人串行做 45 个工作日。并行做能压到 25 天左右，**但前提是不会互相打架**。
本章定义的分工规则优先级高于进度要求——**冲突造成的返工比串行慢得多**。

### 12.1 三种角色

| 角色 | 职责 | 可写目录 | 数量 |
|---|---|---|---|
| **Architect**（主） | 启动顺序、公共头、调度核心、合并、接口定义 | 全部 | 1 |
| **Implementer**（实现） | 单张卡的新增模块 | 本卡授权清单内 | ≤2 |
| **Verifier**（验证） | 只写测试、只跑门禁 | `tests/` | ≤1 |

**Verifier 不写实现，Implementer 不写测试。** 实现者自己写测试必然照着 bug 写断言。

### 12.2 文件所有权矩阵

规则只有一条：**新增文件可并行，修改共享文件必须串行。**

| 路径 | 所有者 | 说明 |
|---|---|---|
| `init/main.c` | Architect 独占 | 启动顺序，每张卡都要动，绝不外放 |
| `kernel/sched/core.c` | Architect 独占 | 调度核心 |
| `arch/x86_64/mm/paging.c` | Architect 独占 | 页表，改错就是整机崩 |
| `include/freax/*.h` | **租约制** | 同一时刻只有一个持有者可写 |
| `include/uapi/freax/*.h` | Architect 独占 | 冻结的 ABI |
| `Makefile` `Kconfig` `scripts/` | Architect 独占 | 构建系统 |
| `Documentation/roadmap.md` | Architect 独占 | 状态汇总 |
| `kernel/locking/lockdep.c` | Implementer-A | 新文件 |
| `arch/x86_64/kernel/apic*.c` | Implementer-A | 新文件 |
| `arch/x86_64/kernel/smp.c` `trampoline.S` | Implementer-A | 新文件 |
| `kernel/rcu/rcu.c` | Implementer-B | 新文件 |
| `kernel/exit.c` `kernel/signal.c` | Implementer-B | 新文件 |
| `mm/fault.c` `fs/binfmt_elf.c` | Implementer-B | 新文件 |
| `tests/**` | Verifier | 实现者只读 |
| `kernel/shell.c` `kernel/user.c` | Architect 独占 | 与他人有耦合 |

**头文件租约**：需要新增共享结构时，Implementer 先向 Architect 申请，
Architect 在 `tasks/leases.md` 登记「`include/freax/sched.h` → 持有者 A → 到期 T」，
租约期内其他人只能读。租约释放必须在报告里显式声明。

### 12.3 并行分组

阶段 1：

| 波次 | 并行 | 说明 |
|---|---|---|
| W1 | N-021 单独 | 串行主干，调度器是所有卡的底座 |
| W2 | N-022（A）∥ N-025（B） | 都是新文件；A 拿 `apic.h` 租约，B 拿 `lockdep.h` 租约 |
| W3 | N-023 单独 | 改 `spinlock.h` 与 sched，必须独占 |
| W4 | N-024（A）∥ N-026（B） | 新文件为主，接口在 W3 结束时由 Architect 定好 |
| W5 | N-027（Verifier） | 只跑门禁 |

阶段 2：

| 波次 | 并行 | 说明 |
|---|---|---|
| W6 | N-031 单独 | 页表与调度，独占 |
| W7 | N-032 单独 | COW 依赖 N-031 且改 paging |
| W8 | N-033 ∥ N-035 ∥ N-036 | 三张卡都是新文件，接口先定 |
| W9 | N-034 单独 | exit/wait 要动 sched 与 fs |
| W10 | N-037（Verifier） | 只跑门禁 |

**并行度上限 2 个 Implementer。** 3 个以上时合并成本超过收益——
在 12000 行的内核上，两个分支同时改 `include/freax/mm.h` 的冲突率接近 100%。

### 12.4 隔离机制

每个 Implementer 在**独立 worktree** 里工作，不共享工作目录：

```
主仓库      /home/happygray110/Code/Freax          分支 v0.1.1
子 A        ../freax-n022                          分支 feat/n022-apic
子 B        ../freax-n025                          分支 feat/n025-lockdep
```

用 OpenCode 的 `worktree_create` 建，用 `session_move` 把子会话切进去。
**绝不允许两个会话在同一目录里同时 `make`**——`build/` 目录会互相覆盖，
产出的 ELF 与镜像无法判断来源。

每个子会话开工前必须先跑一次 `make clean && make check && make test`，
确认基线在自己这里也是绿的。**基线不绿就停下报告，不要开始新功能。**

### 12.5 通信协议

子智能体之间**不共享上下文**，只通过两个文件交换：

**下行（Architect → Implementer）：`tasks/N-0xx-brief.md`**

必须自包含，模板：

```markdown
# N-0xx brief

▍ 你是谁
你是 Implementer-A，只负责本卡。不读其他卡的 brief。

▍ 起点
worktree: ../freax-n0xx   分支: feat/n0xx-xxx   基于: <commit>
开工前必须确认：make clean && make check && make test 全绿

▍ 授权写文件（超出即打回）
- arch/x86_64/kernel/apic.c（新建）
- arch/x86_64/include/asm/apic.h（新建）
- Makefile 中 SRC 列表一行

▍ 只读文件
- init/main.c（Architect 负责接线）
- include/freax/*.h

▍ 接口契约（不可改）
struct apic_ops 必须实现 init/timer_start/timer_stop/eoi 四个方法
错误码只能用 include/freax/errno.h 中已定义的

▍ 验收命令
（逐条列出，可复制粘贴）

▍ 禁止
见主文档第 9 节，另加：不得修改 tests/ 下任何文件

▍ 回报
完成后写 artifacts/N-0xx/report.md 并停下，等 Architect 合并
```

**上行（Implementer → Architect）：`artifacts/N-0xx/report.md`**

必须含：验收命令原始输出、改动文件清单、头文件租约释放声明、未解决问题。

### 12.6 合并协议

```
1. 子智能体自检：make check + 本卡全部验收命令，退出码必须 0
2. 子智能体提交，产出 report.md
3. Architect 检查 git diff --stat：
   - 改动文件是否在授权清单内？超出 → 直接打回，不协商
   - 是否改了 tests/？改了 → 直接打回
4. Architect 串行合并（一次只合一个分支）
5. 合并后立刻跑全量：make check && make test
6. 失败 → 把原始日志贴回子智能体，由它修；Architect 不亲自下场改
7. 全绿后才解锁下一波次
```

**第 6 步是关键。** 主智能体一旦亲自修子智能体的代码，双方就都失去了对这块代码的完整认知，
后续每张卡都要重新理解一遍。

### 12.7 冲突处理

| 情况 | 处理 |
|---|---|
| 两个子智能体都改了同一文件 | 该文件收归 Architect，子智能体改为提 patch |
| 接口需要变更 | Architect 统一改头文件，广播新 brief，两个子智能体同步 rebase |
| 子智能体发现别人代码有 bug | 只记录到 report.md，不修；由 Architect 决定谁修 |
| 合并后测试变红但两个分支单独都绿 | 视为接口不一致，回退后重定接口，不允许"打个补丁让它过" |
| 子智能体超时未完成 | 停止该分支，回收租约，重排到下一波次 |

### 12.8 多智能体的额外禁止

在第 9 节基础上追加：

| # | 禁止 | 原因 |
|---|---|---|
| 11 | 两个会话在同一工作目录并行 `make` | 产物互相覆盖，无法追责 |
| 12 | 子智能体修改 `tests/` 下任何文件 | 等于自己给自己打分 |
| 13 | 子智能体越权改 `init/main.c` 或公共头 | 冲突的 90% 来源 |
| 14 | Architect 直接修子智能体的代码而不回退 | 失去代码归属 |
| 15 | 所有子智能体共享同一个 session 上下文 | 上下文互相污染，等于没拆 |
| 16 | 合并时跳过全量回归 | 单独绿 ≠ 合并后绿 |

### 12.9 效率账

| 方式 | 墙钟 | 冲突返工 | 净收益 |
|---|---|---|---|
| 全串行 | 45 天 | 低 | 基准 |
| 2 并行 + 严格所有权 | ≈27 天 | 中 | **+40%** |
| 3 并行 + 松散所有权 | ≈22 天 | 高 | +10% |
| 3 并行 + 严格所有权 | ≈20 天 | 高 | +25%（但需要更强的 Architect） |

结论：**先做 2 并行**。等 W1–W5 跑顺、合并流程稳定，再考虑加到 3。

---

## 13. 上下文预算管理（针对执行模型）

Flash 模型的上下文窗口有限，容易在中途"忘记"前面的约束。按以下方式管理：

1. **每张卡开工前**，只重读：本卡的「目标」「接口契约」「验收」「禁止」四节。
2. **每 3 次工具调用后**，自问：我还在当前卡范围内吗？有没有开始改不属于本卡的文件？
3. **上下文剩余不足时**，立即执行：
   - 写 `artifacts/N-0xx/progress.md`：已完成项、未完成项、当前卡点
   - 提交当前可编译的代码
   - 停止，不要强行收尾
4. **不要**为了"看起来完成"而跳过验收命令。跳过比失败更糟——失败能定位，跳过会污染后续所有卡。

---

## 14. 一句话

> v0.1.1 的成败不取决于写了多少行代码，
> 取决于 `tests/level_L1.sh` 和 `tests/level_L2.sh` 能不能在干净环境里一次跑通。
> 开发不写任何废话批注。整体内核要好维护
