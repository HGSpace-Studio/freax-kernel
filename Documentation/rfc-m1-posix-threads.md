# RFC：M1 POSIX 进程与线程基础

状态：设计稿，等待 M0 出口冻结后实施。

## 1. 目标

M1 的目标不是“让 pthread 头文件能编译”，而是让 Freax 原生 ABI 具备可验证的
POSIX 进程/线程基础：

- `clone` 创建进程或线程，正确处理共享地址空间、文件表、信号处理和 TLS。
- 用户态线程库能实现 `pthread_create`、`pthread_join`、互斥锁和条件变量。
- `futex` 提供等待/唤醒、超时和 robust list 的基础语义。
- 信号能投递到用户 handler，信号帧正确保存并恢复通用寄存器、FPU/SSE、
  信号掩码和备用栈。
- 全部实现使用 FX ABI，不依赖 Linux 系统调用号或 Linux 内核代码。

## 2. ABI 版本策略

FX ABI v1 已在 `Documentation/abi/fx-abi-v1.json` 冻结。M1 新增调用进入
`FX_ABI_2` 兼容层：

| 能力 | ABI v1 | ABI v2 新增 |
|---|---|---|
| 进程创建 | `FX_fork` | `FX_clone` |
| TLS | `FX_set_tls` | `FX_clone` 的 `FX_CLONE_SETTLS` |
| 等待 | `FX_wait` | `FX_waitid` |
| 锁等待 | 无 | `FX_futex` |
| 信号 | 固定 `FX_signal` | `FX_rt_sigaction`、`FX_rt_sigprocmask`、`FX_rt_sigreturn`、`FX_sigaltstack` |
| 线程退出 | 无 | `FX_exit` 的线程组语义与 `clear_child_tid` |

v2 不改变 v1 已有编号和结构布局。每个新增调用必须同时提交成功、失败、
越界、并发、权限五类测试；ABI diff 检查器必须显式显示新增项。

## 3. clone

### 3.1 标志

| 标志 | 语义 |
|---|---|
| `FX_CLONE_VM` | 共享 `struct mm` 和页表，引用计数加一 |
| `FX_CLONE_FS` | 共享文件系统根与当前目录 |
| `FX_CLONE_FILES` | 共享文件描述符表 |
| `FX_CLONE_SIGHAND` | 共享信号处理表，隐含 `CLONE_VM` |
| `FX_CLONE_THREAD` | 同一线程组，共享 `tgid` |
| `FX_CLONE_SETTLS` | 子任务 FS 基址设为参数 `tls` |
| `FX_CLONE_CHILD_CLEARTID` | 退出时清零用户地址并 futex 唤醒 |
| `FX_CLONE_CHILD_SETTID` | 子任务把 tid 写入用户地址 |

不支持的组合返回 `-EINVAL`，不得静默降级为 fork。

### 3.2 任务模型

`struct task` 增加：

```text
tgid                 线程组 ID
group_leader         线程组首任务
clear_child_tid      用户地址
set_child_tid        用户地址
robust_list          用户 robust list 头
signal_frame         当前信号帧信息
```

`mm`、文件表、信号表改为带引用计数的共享对象。`sched_exit` 先执行线程组
清理，再释放引用；最后一个引用释放时才销毁对象。

### 3.3 创建顺序

1. 在父任务锁内复制/引用 `mm`、文件表、信号表、TLS 和命名空间。
2. 分配任务与内核栈。
3. 构造初始寄存器帧，设置用户入口、栈和 TLS。
4. 原子提交 `task->state = RUNNABLE` 并加入运行队列。
5. 父任务返回子 tid；`CLONE_CHILD_SETTID` 在子任务首次运行时写入。

失败路径必须完整回滚引用计数，不留下半初始化任务。

## 4. TLS

- 每个任务保存 `fs_base`，上下文切换时写 `MSR_FS_BASE`。
- `FX_set_tls` 只影响当前任务；`clone` 的 `FX_CLONE_SETTLS` 设置子任务。
- 信号帧保存 `fs_base`，`rt_sigreturn` 恢复它。
- 线程退出时不自动清零共享 TLS；线程库负责其生命周期。
- 验收：两个线程各自读写 `%fs:0`，互不串值；fork 后子进程继承 fork 时基址。

## 5. futex

### 5.1 键

futex 键为 `(mm, 用户虚拟地址)`。同一 `mm` 内共享；不同 `mm` 不互相唤醒。
地址必须按 4 字节对齐，否则 `-EINVAL`。

### 5.2 操作

| 操作 | 语义 |
|---|---|
| `FX_FUTEX_WAIT` | 读值等于期望值时睡眠，支持相对超时 |
| `FX_FUTEX_WAKE` | 唤醒最多 N 个等待者，返回实际数量 |
| `FX_FUTEX_REQUEUE` | 把等待者迁移到另一地址 |
| `FX_FUTEX_CMP_REQUEUE` | 带值校验的迁移 |
| `FX_FUTEX_WAIT_BITSET` | 按位集等待，为条件变量准备 |
| `FX_FUTEX_WAKE_BITSET` | 按位集唤醒 |

PI 操作列为 P1，M1 不承诺。

### 5.3 不变量

- 等待者入队、状态置 `TASK_BLOCKED` 和释放用户值检查必须在同一临界区完成，
  防止丢唤醒。
- 唤醒者只把任务置为 `RUNNABLE`，不在锁内调用调度器。
- 哈希桶使用 irqsave 自旋锁；锁序为 futex bucket -> wait queue -> scheduler。
- 超时与唤醒竞争时，返回 `-ETIMEDOUT` 或 0，二者只能有一个结果。
- `clear_child_tid` 在线程退出时清零并唤醒等待者。

### 5.4 robust list

线程退出时遍历用户 robust list，把每个锁字置为 `FUTEX_OWNER_DIED` 并唤醒
等待者。遍历必须限制长度并验证用户地址，失败返回 `-EFAULT`，不得在内核里
无限循环。

## 6. 信号帧

### 6.1 投递

- 信号在返回用户态前投递，或由阻塞系统调用唤醒路径投递。
- 默认动作保持现有语义：终止、忽略、继续、停止。
- `SIGKILL` 不可捕获、不可阻塞。
- `SIGCHLD` 在子任务退出/停止时投递到线程组。
- 线程组共享处理表，但每个线程有独立阻塞掩码和 pending 位。

### 6.2 帧布局

用户栈上写入带魔数和版本的帧：

```text
magic, version
general registers
fpu_state (fxsave64 512 bytes, 64 字节对齐)
signal mask
siginfo
altstack 切换信息
return trampoline 地址
```

`FX_rt_sigreturn` 只接受合法魔数和版本，校验栈指针与帧边界，恢复寄存器、
FPU、掩码和 `fs_base`。非法帧直接终止任务。

### 6.3 备用栈

`FX_sigaltstack` 设置每任务备用栈。投递时若当前栈在备用栈上或信号带
`SA_ONSTACK`，切换到备用栈；返回时恢复。嵌套溢出必须产生 `SIGSEGV`，
不能覆盖内核栈。

## 7. 测试

| 测试 | 判据 |
|---|---|
| clone 线程创建 | 4 线程运行，tgid 相同，tid 不同 |
| 共享地址空间 | 线程写，主线程读到，反向也成立 |
| 独立栈/TLS | `%fs:0` 与栈变量互不串值 |
| 文件表共享 | 线程关闭 fd，主线程看到关闭 |
| futex 唤醒 | 1000 次 wait/wake 无丢唤醒 |
| futex 超时 | 超时返回 `-ETIMEDOUT`，不泄漏等待节点 |
| robust list | 持锁线程退出，等待者被唤醒并看到 owner-died |
| 信号帧 | handler 修改寄存器，sigreturn 后生效，FPU 状态保持 |
| 备用栈 | 深递归 handler 在备用栈运行 |
| 4 核压力 | 4 线程 futex ping-pong 10 分钟无 panic |
| 长稳 | 4 核 1 小时 soak 无停核 |

## 8. 出口判据

1. 原生 pthread 兼容层能在 Freax 内创建/加入线程、使用 mutex/cond。
2. 全部新增调用通过五类测试，ABI diff 只显示 v2 新增项。
3. L2-L13 不回归；4 核 1 小时 soak PASS。
4. 没有 Linux 内核代码、Linux 系统调用号或兼容层进入主线。

## 9. 风险

| 风险 | 缓解 |
|---|---|
| 共享 mm 的引用计数错误 | 每任务 CR3 与 mm 生命周期加断言和压力测试 |
| futex 丢唤醒 | 等待入队与状态切换同临界区，专用压力用例 |
| 信号帧破坏用户栈 | 魔数、版本、边界校验，非法帧终止 |
| clone 标志组合膨胀 | 只实现表中组合，其余 `-EINVAL` |
| ABI v2 反复 | 先冻结编号和结构，再实现；diff 门禁 |
