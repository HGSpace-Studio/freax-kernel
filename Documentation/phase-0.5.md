# 阶段 0.5：地基加固

阶段 0.5 不增加用户可见功能，只修复阶段 0 暴露的地基缺陷，并把验证固化为
可重复门禁。本文定义阶段目标、门禁、任务分解、已知缺陷根因、运行方式和出口
检查单。任务卡位于 `tasks/T-001.md` 到 `tasks/T-010.md`。

## 1. 阶段目标

- 修复时钟换算溢出与 uptime 基线不一致，保证长时间运行单调不回绕。
- 把 printk 的控制台写移出全局临界区，降低关中断时间并统计丢弃。
- 补齐 P1-1 到 P1-10 的边界修复或回归测试，每项一个提交、一个测试。
- 建立 `make check` 单一门禁，覆盖构建、冒烟、矩阵、时序和缺陷回归。
- 出口时 `make test` 与 `make check` 全绿，且缺陷清单无 `OPEN` 项。

阶段 0.5 的成功标准不是“功能更多”，而是“已有地基可重复验证、失败可定位、
回滚有边界”。

## 2. 范围与非目标

范围内：

- `kernel/timer/time.c`、`arch/x86_64/boot/head.S` 的时间基线。
- `kernel/printk/printk.c`、`include/freax/printk.h` 的锁与统计。
- `mm/`、`arch/x86_64/mm/`、`arch/x86_64/boot/bootinfo.c` 的 P1 边界。
- `tests/` 的启动矩阵、时序、P1、回归和文档检查。
- 现有文档中与阶段 0.5 结论冲突的段落。

非目标：

- 不实现 AP 启动、LAPIC/IOAPIC、CFS/RT 调度、用户态 shell、文件系统。
- 不引入新 syscall、新驱动、新网络协议或新架构支持。
- 不把单核代理指标包装成 SMP 已完成；不把 QEMU 结果包装成真机结果。
- 不为通过测试而放宽断言或删除失败用例。

## 3. 门禁定义

### 3.1 两个入口

| 入口 | 用途 | 组成 | 预期耗时 |
|------|------|------|----------|
| `make test` | 日常快速冒烟 | 构建 + UEFI 2 GiB + BIOS 2 GiB | 约 1–3 分钟 |
| `make check` | 阶段出口全量门禁 | 构建 + 静态检查 + 全部回归 + 4 组矩阵 | 约 10–15 分钟 |

`make test` 只回答“还能不能启动”；`make check` 回答“阶段 0.5 是否可出口”。
两者都必须退出码为 0，出口评审不接受“只有部分子项通过”。

### 3.2 门禁清单

| 编号 | 门禁 | 命令 | 通过条件 | 失败码 |
|------|------|------|----------|--------|
| G0 | 干净构建 | `make clean && make` | 无错误、无新增警告 | 1 |
| G1 | 冒烟 | `make test` | 两组 PASS、无 panic | 1 |
| G2 | 配置一致性 | `tests/build/check_kconfig.sh` | 配置与头文件一致 | 1 |
| G3 | P1 套件 | `tests/p1/run_all.sh` | 10/10 PASS、无 SKIP | 1 |
| G4 | 时钟 | `tests/time/check_uptime.py` | 5 次比值均在 0.95–1.05 | 1 |
| G5 | printk | `tests/printk/check_jitter.py` | P99 抖动小于 10% | 1 |
| G6 | 启动矩阵 | `tests/matrix.sh` | UEFI/BIOS × 2G/4G 全 PASS | 1/2 |
| G7 | 日志回归 | `tests/log/check_regression.py` | 字段齐全、时间戳单调 | 1 |
| G8 | 缺陷回归 | `tests/regression/run.sh` | `OPEN=0`、全部 FIXED 通过 | 1 |
| G9 | 文档检查 | `tests/docs/check_docs.py` | 无断链、无超宽行 | 1 |
| G10 | 出口评审 | `tests/review/exit_review.sh` | 两次全量 `make check` 为 0 | 1 |

失败码约定：0 表示通过，1 表示断言失败，2 表示环境缺失（QEMU、OVMF、交叉
编译器）。环境缺失不得计为 PASS，也不得被 `|| true` 吞掉。

### 3.3 全绿定义

- 所有门禁退出码为 0，`artifacts/check.json` 中无 `FAIL`、无 `SKIP`。
- 同一提交上连续两次 `make check` 均为 0，第二次不复用第一次截图。
- `tests/regression/defects.tsv` 中 `OPEN` 行数为 0。
- 文档中的限制声明与实际验证范围一致，没有夸大 SMP、shell 或真机覆盖。

## 4. 任务清单

| 编号 | 主题 | 优先级 | 依赖 | 状态 |
|------|------|--------|------|------|
| T-001 | 时钟溢出、基线对齐、1 Hz 心跳 | P0 | 最小 kthread | 完成 |
| T-002 | printk 移出临界区、console 分锁 | P0 | 无 | 完成（单核代理） |
| T-003 | 补齐 P1 十项，每项一提交一测试 | P0 | T-001、T-002 | 完成 |
| T-004 | `make check` 门禁接线 | P0 | T-001..T-003 | 完成 |
| T-005 | Kconfig 与构建一致性 | P1 | 无 | 未开始 |
| T-006 | QEMU 启动矩阵：固件 × 内存 | P0 | T-004 | 未开始 |
| T-007 | 日志与时序回归 | P0 | T-001、T-002 | 未开始 |
| T-008 | 缺陷回归清单 | P0 | T-003、T-007 | 未开始 |
| T-009 | 文档与产物报告 | P1 | T-004..T-008 | 未开始 |
| T-010 | 阶段 0.5 出口评审 | P0 | T-001..T-009 | 未开始 |

实施顺序建议：T-001 与 T-002 并行；随后 T-003；再并行 T-005、T-006、T-007；
然后 T-004 汇总门禁；最后 T-008、T-009、T-010。T-004 也可以在 T-001 期间先
搭骨架，但出口必须以全部测试接入为准。

## 5. 已知缺陷与根因

### 5.1 时钟：64 位乘法溢出与基线偏移

当前 `time_uptime_ns()` 的实现等价于：

    delta * NSEC_PER_SEC / hz + extra_ns

`delta` 是自 `boot_tsc` 起的 TSC 周期数。`delta * 10^9` 的溢出阈值是
`2^64 / 10^9 ≈ 1.8446744×10^10` 个周期。测试机 TSC 约 3.3 GHz，对应
`1.8446744×10^10 / 3.3×10^9 ≈ 5.59` 秒，即运行约 5.6 秒后返回值回绕。

回绕的后果不是单个数字错误，而是所有依赖 uptime 的逻辑同时失真：日志时间戳
倒退、超时提前触发、心跳间隔出现负值或巨大值、测试比值随机跳变。即使未溢出，
先乘后除会丢掉 `delta % hz` 的余数，长时间运行产生累积误差。

第二个根因是基线。`time_init()` 在 `kmain()` 中较晚调用，`boot_tsc` 取的是
PIT 校准完成后的 TSC；外部墙钟从 QEMU 启动或串口首行开始。两个起点不同，
短窗口比值正常，长窗口带固定偏移。修复必须同时处理换算与基线，只改公式
不能通过 5 次启动验收。

修复方案：

- 先除后乘并保留余数：`sec = delta / hz`、`rem = delta % hz`，
  `ns = sec * 10^9 + rem * 10^9 / hz`；`rem < hz`，乘法安全。
- 对 `ns` 与 `extra_ns` 的加法做饱和并计数，正常启动计数必须为 0。
- `_start` 在清 BSS 前用 `lfence; rdtsc` 记录 `boot_tsc_entry`，`time_init()`
  优先使用该值，使基线落在内核入口而不是校准结束。
- 1 Hz 心跳线程输出 `[hb] uptime_ms=<n>`，由外部脚本比对墙钟增速。
- 回归由 P1-6 固定，测试脚本为 `tests/time/check_uptime.py`。

验收口径：连续 5 次启动，每次取相邻心跳窗口，`Δuptime / Δ墙钟` 的中位数在
0.95–1.05；另跑 120 秒确认无回绕。

### 5.2 printk：控制台写位于全局临界区

当前 `printk()` 在 `spin_lock_irqsave(&pr.lock)` 内完成入环后直接调用 `emit()`，
`emit()` 同步调用 `serial_write()` 与帧缓冲逐字符写。串口 115200 8N1 每字节
约 86.8 µs（10 位/字节），一行 80 字符约 6.9 ms；1000 行约 6.9 秒。这段时间
本地 CPU 一直关中断，其他核若同时打印会在 `pr.lock` 上自旋。

根因是把“几十字节的环形缓冲拷贝”和“毫秒级的设备 I/O”放进同一个锁。环形
缓冲需要锁保护读写指针；控制台写只需要保证同一 console 不交错。两者混用导致
锁粒度过大，且 `irqsave` 把本地中断也一起拖住。

修复方案：

- `pr.lock` 只保护环形缓冲、console 链表、统计计数和 console 快照。
- `printk()` 在锁内入环并复制启用 console 指针，释放锁后再逐个写。
- 每个 `struct console` 自带锁；线程上下文允许中断，中断上下文使用
  `trylock`，失败计入 `console_dropped`，避免同一 console 自锁。
- `ring_push()` 覆盖旧字节时累加 `ring_dropped_bytes`，不得静默丢弃。
- P1-9 通过 `printk_stats()` 与 `dmesg` 命令处理函数暴露统计；shell 尚未合入，
  当前只验证处理函数与启动摘要，文档不得写“shell 已验证”。

验收口径：1000 行压力期间，单核 IRQ0 tick 间隔 P99 相对 1 ms 的偏差小于
10%，且全局锁最大持锁时间小于 50 µs。该指标是单核代理，不是 SMP 跨核中断
延迟；报告必须标注 `smp_proxy=true`，不得声称已满足 SMP 指标。

### 5.3 其他已知缺陷

| 编号 | 缺陷 | 根因 | 处理 |
|------|------|------|------|
| P1-1 | 内核物理基址写死 0x200000 | 链接地址与加载地址混用 | 从 KERNEL_IMAGE tag 取基址并校验 |
| P1-2 | memblock 超 128 条丢弃 | `add()` 静默 return | DEBUG panic，否则告警统计 |
| P1-3 | 页数组可能覆盖内核镜像 | 预留检查缺少测试 | 补重叠判定与自检 |
| P1-4 | slab 野指针与双重释放不可见 | 只检查对齐和索引 | DEBUG 毒化 0xa5/0x6b，坏释放计数 |
| P1-5 | boot tag 异常流无法区分 | 统一返回 NULL，size=0 不前进 | 纯遍历器返回具体错误码并补测试 |
| P1-6 | uptime 约 5.6 秒回绕 | 先乘后除溢出 | 归入 T-001，作为回归项 |
| P1-7 | buddy 跨 zone 合并 | 依赖 pfn 范围，缺 order 测试 | 增加 zone 比较与边界测试 |
| P1-8 | VGA 启动未清屏 | 早期初始化漏调用 | 已修，补 BIOS 文本内存回归 |
| P1-9 | printk 丢弃字节不可见 | 环形覆盖无计数 | 统计接口 + shell 命令处理函数 |
| P1-10 | 内核栈溢出无检测 | boot/kthread 栈无金丝雀 | 两端固定值，切换时校验 |

### 5.4 验证限制

- 当前没有 AP 启动，无法测量“另核中断间隔”。所有 printk 抖动结论均为单核
  代理，只证明关中断窗口缩短，不证明 SMP 实时性。
- 4 GiB 只在 QEMU 下验证，内存总量受 PCI 空洞影响，断言使用 3900–4100 MiB
  区间；不能据此声称支持全部 4 GiB 真机布局。
- shell 属于阶段 4，当前只交付可被 shell 调用的统计接口与命令处理函数；
  没有交互式命令实测。
- 帧缓冲 console 逐像素写仍慢，时序阈值只对串口 console 生效；两者不得混算。

## 6. 如何运行 make test 与 make check

### 6.1 前置条件

- 交叉工具链位于 `$HOME/.local/x86_64-elf/bin`，或使用 `make CROSS=` 回退。
- `qemu-system-x86_64` 在 `PATH` 中。
- UEFI 需要 OVMF，脚本自动探测 `/usr/share/OVMF/x64/OVMF.4m.fd` 等路径。
- 磁盘至少有 1 GiB 空闲，用于 4 组矩阵产物和串口日志。
- 运行前关闭其他占用 `freax.img` 的 QEMU，镜像有文件锁。

### 6.2 运行快速冒烟

    make clean
    make
    make test

`make test` 依次跑 UEFI 2 GiB 与 BIOS 2 GiB，串口日志、截图和
`log-check.json` 写入 `artifacts/<case>/`，汇总写入 `artifacts/report.md`。
退出码 0 表示两组都通过；非 0 时先看 `artifacts/<case>/serial.log` 与
`qemu.cmd.log`。

### 6.3 运行全量门禁

    make clean
    make check

`make check` 由 T-004 引入，内部调用 `tests/gates/check.sh`，顺序为构建、
Kconfig、P1、时钟、printk、日志、矩阵、缺陷、文档。结果写入
`artifacts/check.json`；任一 gate 失败时汇总所有失败项并返回 1。QEMU 或 OVMF
缺失时返回 2。

常用局部调试：

    FREAX_CHECK_ONLY=p1 make check
    FREAX_CHECK_INJECT_FAIL=time make check
    tests/matrix.sh --firmware bios --mem 4g
    python3 tests/time/check_uptime.py --boots 5 --seconds 30

`FREAX_CHECK_ONLY` 只用于定位，不得作为出口证据；`FREAX_CHECK_INJECT_FAIL`
只用于验证门禁能变红，结果会写入 `check.json` 的 `injected` 字段。

### 6.4 产物与失败定位

| 产物 | 内容 |
|------|------|
| `artifacts/report.md` | 冒烟汇总 |
| `artifacts/check.json` | 全量门禁逐项结果 |
| `artifacts/matrix/summary.md` | 四组启动矩阵 |
| `artifacts/time/` | 心跳窗口与比值 |
| `artifacts/printk/` | 压力日志、tick 间隔、持锁统计 |
| `artifacts/p1/` | P1 每项串口与断言 |
| `artifacts/review/exit.json` | 出口评审两次全量结果 |

## 7. 出口检查单

| 序号 | 检查项 | 命令或证据 | 通过标准 | 状态 |
|------|--------|------------|----------|------|
| 1 | 干净构建 | `make clean && make` | 退出码 0，无新增警告 | [ ] |
| 2 | 快速冒烟 | `make test` | 退出码 0，两组 PASS | [ ] |
| 3 | 全量门禁 | `make check` | 退出码 0，无 FAIL/SKIP | [ ] |
| 4 | 连续复跑 | 再次 `make check` | 退出码 0，不复用旧截图 | [ ] |
| 5 | 时钟 5 次 | `check_uptime.py --boots 5` | 5 次比值均在 0.95–1.05 | [ ] |
| 6 | 时钟长跑 | `check_uptime.py --seconds 120` | 单调、无回绕、溢出计数 0 | [ ] |
| 7 | printk 抖动 | `check_jitter.py --lines 1000` | P99 偏差小于 10%，持锁小于 50 µs | [ ] |
| 8 | P1 十项 | `tests/p1/run_all.sh` | 10/10 PASS，无 SKIP | [ ] |
| 9 | 启动矩阵 | `tests/matrix.sh` | 4/4 PASS，内存区间正确 | [ ] |
| 10 | 日志回归 | `check_regression.py --boots 3` | 时间戳单调、字段齐全 | [ ] |
| 11 | 缺陷清单 | `tests/regression/run.sh` | `OPEN=0`，全部 FIXED 通过 | [ ] |
| 12 | 文档检查 | `tests/docs/check_docs.py` | 无断链、行宽不超过 100 | [ ] |
| 13 | 限制声明 | 阅读报告 | SMP/shell/4G 三项限制齐全 | [ ] |
| 14 | 工作区状态 | `git status --porcelain` | 仅产物目录变更 | [ ] |
| 15 | 评审记录 | `artifacts/review/exit.json` | 两次退出码 0，含提交哈希 | [ ] |

全部勾选后，在 T-010 中记录评审日期、提交哈希和遗留风险，阶段 0.5 才可标记
完成。任何一项未勾选，阶段状态保持“进行中”。

## 8. 变更控制

- 任务卡状态只允许从“未开始”到“进行中”到“完成”，回退需写明原因。
- 修复提交必须引用任务卡编号；一个提交只解决一个 P1 项或一个门禁。
- 测试阈值只能基于实测数据调整，调整必须附前后对比和失败日志。
- 已知缺陷转 `WONTFIX` 必须经 T-010 评审，并写明影响范围与替代缓解。
- 文档结论晚于代码与测试；未跑过的命令不得写成“已验证”。

## 9. 阶段完成后的下一步

阶段 0.5 完成后才进入阶段 1 的 SMP 与调度工作。阶段 1 的第一项应复用本阶段
的门禁：先在 AP 启动后重跑 printk 抖动，把单核代理替换为真实的跨核中断延迟，
再讨论调度器实时性。阶段 0.5 的测试基架、缺陷清单和报告格式应原样保留。
