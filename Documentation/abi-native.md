# Freax 原生 ABI 路线

## 目标

Freax ABI 是 Freax 自己的系统调用与二进制契约，不以 Linux ABI、Alpine 包或
Linux 兼容层作为交付路径。最终目标是让原生 Freax 程序承载 C、C++、Python
和 Java 运行时，并在 Freax guest 内完成编译、解释执行和验收。

## 当前基线

| 项 | 状态 |
|---|---|
| 系统调用号空间 | `FX_CLASS_*` 自有分类，不采用 Linux 系统调用号 |
| 用户态 libc | `usr/lib/fxlibc.c`，当前覆盖字符串、格式化、堆和系统调用封装 |
| 进程 | fork/exec/wait、每任务地址空间、COW |
| 文件系统 | ramfs、ext2、procfs、sysfs、VFS 路径解析 |
| 内存 | `FX_brk`、`FX_map`、`FX_unmap`、`FX_protect` |
| 进程间 | 管道、信号（基础）、socket、UDP/TCP |
| 设备 | 串口、帧缓冲控制台、ATA、virtio |
| 多核 | SMP、per-CPU、调度器、RCU |

## 承载 GCC/G++/Python/Java 所需的缺口

这些程序不是“再加几个系统调用”就能运行，必须补齐 POSIX 级 libc 和目标工具链：

1. POSIX 文件接口：`openat`、`fstatat`、`readlinkat`、`getdents64`、`statfs`、
   `renameat`、`unlinkat`、`mkdirat`、`utimensat`、`fcntl` 的完整语义。
2. POSIX 进程与线程：`clone` 线程语义、TLS、`futex` 等待/唤醒、robust list、
   `clear_child_tid`、进程组/会话、`waitid`、`execve` 的完整环境。
3. 信号：`rt_sigaction`、`rt_sigprocmask`、`rt_sigreturn`、信号帧、备用栈，
   以及 `SIGCHLD`、`SIGINT`、`SIGSEGV` 的真实投递。
4. 时间与随机：`clock_gettime`、`clock_nanosleep`、`timerfd`、`getrandom`。
5. 终端与设备：`termios`、`ioctl(TIOCGWINSZ)`、`/dev/{null,zero,urandom,tty}`。
6. 动态链接：解释器、重定位、`AT_*` auxv、符号查找、RELRO/PIE。
7. libc：在 FX ABI 上实现或移植一套 POSIX libc，提供 stdio、malloc、pthread、
   locale、DNS、正则等基础设施。
8. 工具链：为 `x86_64-freax` 构建 binutils、GCC、libgcc、libstdc++，并准备
   启动文件、头文件和目标描述。
9. 运行时：CPython 的 POSIX 适配；Java 先在 JamVM/OpenJDK Zero 这类可移植
   JVM 上验证，再评估 OpenJDK HotSpot。

## 阶段

### N1：原生 ABI 核心

已完成的首批能力：

- FPU/SSE 上下文切换：`fxsave64/fxrstor64` 接入调度器，fork 继承、exec 重置；
  `fputest` 在 guest 内父子交替运行通过。
- 原生 POSIX 文件调用：`FX_openat`、`FX_fstatat`、`FX_getdents64`；
  `abifs` 在 guest 内验证 openat/fstatat/getdents64 通过。

剩余工作：

- 冻结 FX v1 数字与结构，新增版本化 `FX_ABI_2` 契约。
- 补齐进程、线程、futex、信号、时间、终端的最小 POSIX 集合。
- 建立 `tests/abi-native/`，对每个系统调用做成功、失败、越界和并发测试。
- 验收：原生 Freax 程序在 guest 内通过全部 ABI 测试；不依赖 Linux ABI。

### N2：原生 libc

- 在 FX ABI 上实现 `fxlibc-posix`，优先覆盖 C 标准库和 pthread。
- 验收：用原生 libc 编译并运行 coreutils 子集、线程/信号/futex 测试。

### N3：原生 C/C++ 工具链

- 先移植 TinyCC 作为 `cc`，证明 ABI 能承载编译器。
- 再为 `x86_64-freax` 构建 binutils 与 GCC，最后补 libstdc++ 和 G++。
- 验收：guest 内 `cc`、`gcc`、`g++` 编译并运行本机程序，全程无 Linux 二进制。

### N4：Python

- 用原生 libc 构建 CPython；先禁用可选扩展，再逐步开启 zlib、ssl、sqlite。
- 验收：guest 内运行多行脚本、标准库导入、异常与文件 I/O。

### N5：Java

- 先在 JamVM/OpenJDK Zero 上验证字节码执行和基础类库。
- 再评估 OpenJDK HotSpot 的移植；该阶段工作量远大于 N1–N4。

## 明确边界

- `work/linux-compat` 中的 Linux/Alpine 兼容实验只作为对照，不计入原生 ABI 验收。
- 在 N1–N3 完成前，不能用“能启动 gcc 版本号”或宿主输出冒充 guest 运行。
- 每个阶段必须有 guest 串口原始日志、退出码和失败现场；没有证据就不算完成。
- GCC、CPython、OpenJDK 都是大型移植工程，不能承诺在单日内完成；路线按阶段推进。


## FX ABI v2 / v3 / v4 实施

- ABI 1.2 的 202 个调用已冻结，历史编号与结构不变；v1/v2 参考继续保留为冻结存档。
- `FREAX_ABI_MINOR` 已升到 4；v3 追加 14 个，v4 追加 8 个调用：`faccessat`、
  `truncate`、`linkat`、`symlinkat`、`fchdir`、`copy_file_range`、
  `sync_file_range`、`posix_fadvise`、`sched_getaffinity`、`getrandom`、
  `getentropy`、`preadv`、`pwritev`、`close_range`、`fstat`、`utimensat`、`futimens`、`getgroups`、`setgroups`、`sethostname`、`gethostname`、`clock_settime`。
- 已实现 `FX_clone`：`FX_CLONE_VM` 共享地址空间、`FX_CLONE_SETTLS` 设置
  子任务 FS 基址、独立用户栈。
- 已实现 `FX_futex`：`FX_FUTEX_WAIT` / `FX_FUTEX_WAKE`，键为
  `(mm, uaddr)`，共享地址空间线程可互相等待/唤醒。
- 回归：`tests/clone_futex.py`，8 次 clone，8 次 futex wait，TLS 值独立。
- 未实现：`CLONE_FILES` 共享文件表、线程组 `tgid`、`clear_child_tid`、
  futex 超时/requeue/PI/robust list、信号帧与 `rt_sigaction`。

## FX ABI v16 与原生 POSIX 运行时层

- `FREAX_ABI_MINOR` 升至 16；新增 `FX_geteuid`（0x350）、`FX_getegid`（0x351）。
- 文件层：`FS_O_RDWR` 支持 `open/openat` 读写模式；`FX_fcntl(FX_F_GETFL)`
  返回 0/1/2；fd 复用时清除旧 `append/status`；`fxlibc open()` 透传
  `O_CREAT|O_EXCL|O_TRUNC|O_APPEND|O_NOFOLLOW`；`vsnprintf` 数值输出边界检查。
- `usr/lib/fxposix.c` + `compat/fxposix/include` 提供标准 POSIX 头文件与
  实现（`stdio` 扩展、`getopt_long`、文件 `*at`、`poll/select`、信号、时间、
  IPv4 socket）；镜像内置 `/usr/include` 头、`/data/fxposix.o`、`/data/posix_demo.c`。
- 验收：`tests/fxposix.py`（guest 内 TCC 编译并运行可移植 POSIX 示例，
  TCP socket 与本机测试服务器通信）；ABI 文档 `Documentation/abi/fx-abi-v16*`。
- 未实现：Linux 二进制兼容层（按项目约束不做）；`popen/system`、AF_UNIX
  POSIX socket 封装、select 超过 64 fd、FD_CLOEXEC 自动关闭。
- 图形/音频/Java 运行时 API：`usr/lib/gl.c` + `gl33.c` + `gl33_shader.c`
  提供 FreaxGL 3.3 核心子集（着色器解释、VAO/VBO/EBO、纹理、FBO）；
  `usr/lib/openal.c` 扩展 OpenAL 1.1 偏移/暂停恢复与缺失入口；`usr/fxjvm.c` +
  `fxjvm_exec.c` 为自研 classfile 52/61（Java 8/17 字节码）子集运行时。
  这些均不是官方 OpenJDK/HotSpot 或完整 OpenGL/OpenAL 上游实现。

## FX ABI v17（稳定性/调度/音频）

- `FREAX_ABI_MINOR` 升至 17；新增 8 个原生调用，总数 249，全部有 dispatch：
  - 音频异步队列：`FX_audio_submit`（0x709）、`FX_audio_drain`（0x70A）、
    `FX_audio_flush`（0x70B）；原 `FX_audio_play` 保留同步语义。
  - 调度策略/优先级：`FX_sched_setscheduler`（0x352）、
    `FX_sched_getscheduler`（0x353）、`FX_sched_getparam`（0x354）、
    `FX_setpriority`（0x355）、`FX_getpriority`（0x356），新增
    `struct freax_sched_param` 与 `FX_SCHED_*`/`FX_PRIO_*` 常量。
- POSIX 适配：`compat/fxposix/include/sched.h` + `usr/lib/fxposix.c`
  提供 `sched_setscheduler/getscheduler/getparam/setparam/yield`、
  `setpriority/getpriority/nice`。
- 线程层：`pthread_cond_timedwait` 可用；futex 定时等待改为 sleeper 截止时间阻塞。
- 快照：`Documentation/abi/fx-abi-v17.json`、`fx-abi-v17.md`、
  `fx-abi-calls-v17.json`、`fx-abi-calls-v17.md`；v16 冻结文件保留。
- 验收：`tests/runtime17.py`、`tests/audio_async.py`。
- 边界不变：FX 自有系统调用号，不提供 Linux 系统调用号/Linux ELF 兼容层；
  **不等于完整 Linux 6.4 ABI/API**，SCHED_FIFO/RR 仅为权重近似而非硬实时。

### ABI 1.17 SMP/RT follow-up
- `FX_sched_setaffinity`/`FX_sched_getaffinity` now store per-task masks; fork/clone
  inherit them and scheduler/load-balancer honor them.
- ABI compatibility still means native FX numbers only; no Linux syscall/ELF layer.
  Existing 249 calls and v16/v17 frozen snapshots are unchanged.
