# M1 实施进度

## 已完成（第一切片）

| 能力 | 实现 | 证据 |
|---|---|---|
| `FX_clone` | `FX_CLONE_VM` 共享 `mm`，引用计数，独立内核栈/用户栈 | `usr/threadtest.c` |
| TLS | `FX_CLONE_SETTLS` 设置子任务 `fs_base`，上下文切换写 MSR | `threadtest` 输出 `tls=a11ce` |
| 线程退出 | 共享 `mm` 只在最后一个引用释放页表 | L2 进程/内存回归 15/15 |
| futex wait | 按 `(mm, uaddr)` 哈希等待队列，值校验，阻塞/唤醒 | `tests/clone_futex.py` |
| futex wake | 唤醒指定地址最多 N 个等待者 | `waits=16` |
| `CLONE_FILES` | 文件表引用计数共享，子线程关闭 fd 对父可见 | `threadtest` |
| 线程组 | `tgid` 与 `FX_gettid` 区分进程/线程 | `threadtest` |
| `CHILD_CLEARTID` | 线程退出清零用户 tid 并 futex 唤醒 | `threadtest` |
| futex 超时 | `FX_FUTEX_WAIT_TIMEOUT` 返回 `-ETIMEDOUT` | `timeout=-110` |
| robust list | 线程退出把锁字置 owner-died 并唤醒等待者 | `robust=1073741824` |
| 进程组/会话 | `setpgid/getpgid/setsid/getsid` | `proctest` |
| `waitid` | `P_PID`、`WNOHANG`、siginfo | `proctest` |
| pthread 风格 | 4 线程 create/join、TLS、clear_child_tid | `pthreadtest` |

验收命令：

```bash
python3 tests/clone_futex.py
```

证据目录：`artifacts/m1-clone/20261121T094405Z-76872/`，含
`meta.json`、`serial.log`、`exitcode`、`summary.json`、`sha256.txt`。

## 未完成

- 控制终端与 job control。
- `CLONE_SIGHAND`、线程组退出/信号语义。
- futex requeue、PI、bitset。
- 信号帧、`rt_sigaction`、备用栈、信号返回。
- pthread 用户库与 `pthread_join` 语义。

## 回归

clone/futex 变更后已复跑：

- `ninja check` 0/0
- L2 15/15
- L3 15/15
- L4 18/18
- L9 37/37
- native-apps PASS（含 `threadtest`）
- smp-user 4 核 PASS

M0 的 72 小时 soak 仍针对快照 `002-m0-audit` 运行；M1 代码在
`003-m1-clone-futex` 快照中，不改变 002 的 soak 证据。
