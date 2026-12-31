# M1 范围（POSIX 进程与线程）

M1 的出口不是“再写几个系统调用”，而是以下 P0 项全部有真实 QEMU 串口证据：

1. clone：共享地址空间、文件表、线程组、TLS、clear_child_tid。
2. futex：WAIT、WAKE、WAIT_TIMEOUT、robust list；REQUEUE/CMP_REQUEUE/PRIVATE。
3. 进程组、会话、控制终端、前台进程组。
4. waitid 与僵尸/孤儿回收。
5. 信号：rt_sigaction、rt_sigprocmask、rt_sigreturn、sigaltstack；
   GPR+FPU 保存恢复；每线程 pending/blocked；SIGSEGV/SIGBUS/SIGPIPE/SIGCHLD；
   EINTR 与系统调用重启。
6. 最小 pthread：create/join/detach/self/equal、mutex、cond、key、once。
   完整 glibc pthread 属于 M3，不纳入 M1。
7. M1 门禁：tests/level_M1.sh 退出 0，并只由该脚本生成 tasks/M1-DONE。

不在 M1：M2 的 mmap/UNIX socket/IPC。不得跳级。

PI futex、bitset 若实现超时，标为 P1 并写 issue，不能从 P0 清单静默删除。
