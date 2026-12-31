# FX ABI v17 reference

Generated from `include/uapi/freax/*.h` by `tools/abi_snapshot.py`.

ABI major 1, minor 17.

## Constants

| Name | Value |
|---|---:|
| `FREAX_ABI_MAJOR` | `0x1` (1) |
| `FREAX_ABI_MINOR` | `0x11` (17) |
| `FREAX_CAP_SYS_MODULE` | `0x1` (1) |
| `FREAX_CLOCK_MONOTONIC` | `0x0` (0) |
| `FREAX_CLOCK_REALTIME` | `0x1` (1) |
| `FREAX_EPOLLERR` | `0x8` (8) |
| `FREAX_EPOLLHUP` | `0x10` (16) |
| `FREAX_EPOLLIN` | `0x1` (1) |
| `FREAX_EPOLLOUT` | `0x4` (4) |
| `FREAX_EPOLL_ADD` | `0x1` (1) |
| `FREAX_EPOLL_DEL` | `0x2` (2) |
| `FREAX_EPOLL_MOD` | `0x3` (3) |
| `FREAX_MADV_DONTNEED` | `0x4` (4) |
| `FREAX_MAP_ANONYMOUS` | `0x20` (32) |
| `FREAX_MAP_FIXED` | `0x10` (16) |
| `FREAX_MAP_PRIVATE` | `0x2` (2) |
| `FREAX_MAP_SHARED` | `0x1` (1) |
| `FREAX_NF_ACCEPT` | `0x0` (0) |
| `FREAX_NF_ANY` | `0x0` (0) |
| `FREAX_NF_DROP` | `0x1` (1) |
| `FREAX_PROT_EXEC` | `0x4` (4) |
| `FREAX_PROT_NONE` | `0x0` (0) |
| `FREAX_PROT_READ` | `0x1` (1) |
| `FREAX_PROT_WRITE` | `0x2` (2) |
| `FREAX_SIGCHLD` | `0x11` (17) |
| `FREAX_SIGKILL` | `0x9` (9) |
| `FREAX_SIGSEGV` | `0xb` (11) |
| `FREAX_SOCKET_BASE` | `0x1000` (4096) |
| `FREAX_SOCK_DGRAM` | `0x2` (2) |
| `FREAX_SOCK_STREAM` | `0x1` (1) |
| `FREAX_SYS_BRK` | `0x201` (513) |
| `FREAX_SYS_CLOCK` | `0x602` (1538) |
| `FREAX_SYS_CLONE` | `0x316` (790) |
| `FREAX_SYS_EVENTFD` | `0x419` (1049) |
| `FREAX_SYS_EXECVE` | `0x303` (771) |
| `FREAX_SYS_EXIT` | `0x301` (769) |
| `FREAX_SYS_FCNTL` | `0x425` (1061) |
| `FREAX_SYS_FORK` | `0x302` (770) |
| `FREAX_SYS_FTRUNCATE` | `0x41e` (1054) |
| `FREAX_SYS_FUTEX` | `0x317` (791) |
| `FREAX_SYS_GETPGID` | `0x31a` (794) |
| `FREAX_SYS_GETPID` | `0x305` (773) |
| `FREAX_SYS_GETPPID` | `0x306` (774) |
| `FREAX_SYS_GETSID` | `0x31c` (796) |
| `FREAX_SYS_GETTID` | `0x30a` (778) |
| `FREAX_SYS_KILL` | `0x307` (775) |
| `FREAX_SYS_MMAP` | `0x202` (514) |
| `FREAX_SYS_MPROTECT` | `0x204` (516) |
| `FREAX_SYS_MUNMAP` | `0x203` (515) |
| `FREAX_SYS_RANDOM` | `0x603` (1539) |
| `FREAX_SYS_READ` | `0x1` (1) |
| `FREAX_SYS_RT_SIGACTION` | `0x31e` (798) |
| `FREAX_SYS_RT_SIGPROCMASK` | `0x31f` (799) |
| `FREAX_SYS_RT_SIGRETURN` | `0x320` (800) |
| `FREAX_SYS_SEM_OPEN` | `0x420` (1056) |
| `FREAX_SYS_SEM_POST` | `0x423` (1059) |
| `FREAX_SYS_SEM_TRYWAIT` | `0x422` (1058) |
| `FREAX_SYS_SEM_UNLINK` | `0x424` (1060) |
| `FREAX_SYS_SEM_WAIT` | `0x421` (1057) |
| `FREAX_SYS_SETPGID` | `0x319` (793) |
| `FREAX_SYS_SETSID` | `0x31b` (795) |
| `FREAX_SYS_SET_ROBUST_LIST` | `0x318` (792) |
| `FREAX_SYS_SET_TLS` | `0x30b` (779) |
| `FREAX_SYS_SHM_OPEN` | `0x41d` (1053) |
| `FREAX_SYS_SHM_UNLINK` | `0x41f` (1055) |
| `FREAX_SYS_SIGALTSTACK` | `0x321` (801) |
| `FREAX_SYS_SIGNALFD` | `0x41c` (1052) |
| `FREAX_SYS_SLEEP` | `0x309` (777) |
| `FREAX_SYS_SYSINFO` | `0x601` (1537) |
| `FREAX_SYS_TCGETPGRP` | `0x322` (802) |
| `FREAX_SYS_TCSETPGRP` | `0x323` (803) |
| `FREAX_SYS_TIMERFD_CREATE` | `0x41a` (1050) |
| `FREAX_SYS_TIMERFD_SETTIME` | `0x41b` (1051) |
| `FREAX_SYS_UNIX_ACCEPT` | `0x415` (1045) |
| `FREAX_SYS_UNIX_BIND` | `0x412` (1042) |
| `FREAX_SYS_UNIX_CONNECT` | `0x413` (1043) |
| `FREAX_SYS_UNIX_LISTEN` | `0x414` (1044) |
| `FREAX_SYS_UNIX_RECV` | `0x417` (1047) |
| `FREAX_SYS_UNIX_SEND` | `0x416` (1046) |
| `FREAX_SYS_UNIX_SOCKET` | `0x410` (1040) |
| `FREAX_SYS_UNIX_SOCKETPAIR` | `0x411` (1041) |
| `FREAX_SYS_UNIX_UNLINK` | `0x418` (1048) |
| `FREAX_SYS_WAIT4` | `0x304` (772) |
| `FREAX_SYS_WAITID` | `0x31d` (797) |
| `FREAX_SYS_WRITE` | `0x2` (2) |
| `FREAX_SYS_YIELD` | `0x308` (776) |
| `FX_AF_UNIX` | `0x1` (1) |
| `FX_ARCH_GET_FS` | `0x1003` (4099) |
| `FX_ARCH_SET_FS` | `0x1002` (4098) |
| `FX_AT_FDCWD` | `0x-64` (-100) |
| `FX_AT_SYMLINK_NOFOLLOW` | `0x100` (256) |
| `FX_BPF_ABS` | `0x20` (32) |
| `FX_BPF_ADD` | `0x0` (0) |
| `FX_BPF_ALU` | `0x4` (4) |
| `FX_BPF_AND` | `0x50` (80) |
| `FX_BPF_B` | `0x10` (16) |
| `FX_BPF_IMM` | `0x0` (0) |
| `FX_BPF_JA` | `0x0` (0) |
| `FX_BPF_JEQ` | `0x10` (16) |
| `FX_BPF_JGE` | `0x30` (48) |
| `FX_BPF_JGT` | `0x20` (32) |
| `FX_BPF_JMP` | `0x5` (5) |
| `FX_BPF_K` | `0x0` (0) |
| `FX_BPF_LD` | `0x0` (0) |
| `FX_BPF_LDX` | `0x1` (1) |
| `FX_BPF_MISC` | `0x7` (7) |
| `FX_BPF_OR` | `0x40` (64) |
| `FX_BPF_RET` | `0x6` (6) |
| `FX_BPF_SUB` | `0x10` (16) |
| `FX_BPF_W` | `0x0` (0) |
| `FX_BPF_X` | `0x8` (8) |
| `FX_CLASS_BASE` | `0x0` (0) |
| `FX_CLASS_DEBUG` | `0xf00` (3840) |
| `FX_CLASS_DEV` | `0x700` (1792) |
| `FX_CLASS_FS` | `0x100` (256) |
| `FX_CLASS_IPC` | `0x400` (1024) |
| `FX_CLASS_MM` | `0x200` (512) |
| `FX_CLASS_NET` | `0x500` (1280) |
| `FX_CLASS_PROC` | `0x300` (768) |
| `FX_CLASS_SYS` | `0x600` (1536) |
| `FX_CLASS_VENDOR` | `0x800` (2048) |
| `FX_CLONE_CHILD_CLEARTID` | `0x1000` (4096) |
| `FX_CLONE_CHILD_SETTID` | `0x2000` (8192) |
| `FX_CLONE_FILES` | `0x800` (2048) |
| `FX_CLONE_NEWNS` | `0x2` (2) |
| `FX_CLONE_NEWPID` | `0x1` (1) |
| `FX_CLONE_PARENT_SETTID` | `0x4000` (16384) |
| `FX_CLONE_SETTLS` | `0x200` (512) |
| `FX_CLONE_THREAD` | `0x400` (1024) |
| `FX_CLONE_VM` | `0x100` (256) |
| `FX_EADDRINUSE` | `0x62` (98) |
| `FX_EAGAIN` | `0xb` (11) |
| `FX_ECONNREFUSED` | `0x6f` (111) |
| `FX_EFD_NONBLOCK` | `0x1` (1) |
| `FX_EFD_SEMAPHORE` | `0x2` (2) |
| `FX_EINTR` | `0x4` (4) |
| `FX_ENOTCONN` | `0x6b` (107) |
| `FX_FADV_DONTNEED` | `0x4` (4) |
| `FX_FADV_NOREUSE` | `0x5` (5) |
| `FX_FADV_NORMAL` | `0x0` (0) |
| `FX_FADV_RANDOM` | `0x1` (1) |
| `FX_FADV_SEQUENTIAL` | `0x2` (2) |
| `FX_FADV_WILLNEED` | `0x3` (3) |
| `FX_FILTER_MAX_INSNS` | `0x40` (64) |
| `FX_FUTEX_OWNER_DIED` | `0x40000000` (1073741824) |
| `FX_FUTEX_PRIVATE` | `0x80` (128) |
| `FX_FUTEX_REQUEUE` | `0x2` (2) |
| `FX_FUTEX_WAIT` | `0x0` (0) |
| `FX_FUTEX_WAIT_TIMEOUT` | `0x3` (3) |
| `FX_FUTEX_WAKE` | `0x1` (1) |
| `FX_F_GETFL` | `0x3` (3) |
| `FX_F_OK` | `0x0` (0) |
| `FX_F_SETFL` | `0x4` (4) |
| `FX_GRND_NONBLOCK` | `0x1` (1) |
| `FX_INPUT_KEY` | `0x2` (2) |
| `FX_INPUT_MOUSE` | `0x1` (1) |
| `FX_IOV_MAX` | `0x10` (16) |
| `FX_IPC_EVENTFD` | `0x2` (2) |
| `FX_IPC_SIGNALFD` | `0x4` (4) |
| `FX_IPC_TIMERFD` | `0x3` (3) |
| `FX_IPC_UNIX` | `0x1` (1) |
| `FX_ITIMER_REAL` | `0x0` (0) |
| `FX_MCL_CURRENT` | `0x1` (1) |
| `FX_MCL_FUTURE` | `0x2` (2) |
| `FX_MFD_CLOEXEC` | `0x1` (1) |
| `FX_O_NOFOLLOW` | `0x20000` (131072) |
| `FX_O_NONBLOCK` | `0x800` (2048) |
| `FX_PERSONALITY_MASK` | `0xff` (255) |
| `FX_PER_LINUX` | `0x0` (0) |
| `FX_PER_LINUX32` | `0x8` (8) |
| `FX_POLLERR` | `0x8` (8) |
| `FX_POLLHUP` | `0x10` (16) |
| `FX_POLLIN` | `0x1` (1) |
| `FX_POLLOUT` | `0x4` (4) |
| `FX_PRIO_PGRP` | `0x1` (1) |
| `FX_PRIO_PROCESS` | `0x0` (0) |
| `FX_PRIO_USER` | `0x2` (2) |
| `FX_PR_GET_NAME` | `0x10` (16) |
| `FX_PR_SET_NAME` | `0xf` (15) |
| `FX_P_ALL` | `0x0` (0) |
| `FX_P_PGID` | `0x2` (2) |
| `FX_P_PID` | `0x1` (1) |
| `FX_RLIMIT_AS` | `0x9` (9) |
| `FX_RLIMIT_INFINITY` | `0xffffffffffffffff` (18446744073709551615) |
| `FX_RLIMIT_NOFILE` | `0x7` (7) |
| `FX_RLIMIT_NPROC` | `0x6` (6) |
| `FX_R_OK` | `0x4` (4) |
| `FX_SA_ONSTACK` | `0x1` (1) |
| `FX_SCHED_BATCH` | `0x3` (3) |
| `FX_SCHED_FIFO` | `0x1` (1) |
| `FX_SCHED_IDLE` | `0x5` (5) |
| `FX_SCHED_OTHER` | `0x0` (0) |
| `FX_SCHED_RR` | `0x2` (2) |
| `FX_SFD_NONBLOCK` | `0x1` (1) |
| `FX_SHM_CREAT` | `0x1` (1) |
| `FX_SHM_EXCL` | `0x2` (2) |
| `FX_SHM_PATH_MAX` | `0x60` (96) |
| `FX_SHUT_RD` | `0x0` (0) |
| `FX_SHUT_RDWR` | `0x2` (2) |
| `FX_SHUT_WR` | `0x1` (1) |
| `FX_SIGBUS` | `0x7` (7) |
| `FX_SIGCHLD` | `0x11` (17) |
| `FX_SIGHUP` | `0x1` (1) |
| `FX_SIGINT` | `0x2` (2) |
| `FX_SIGKILL` | `0x9` (9) |
| `FX_SIGPIPE` | `0xd` (13) |
| `FX_SIGTERM` | `0xf` (15) |
| `FX_SIGTTIN` | `0x15` (21) |
| `FX_SIGTTOU` | `0x16` (22) |
| `FX_SIGUSR1` | `0xa` (10) |
| `FX_SIGUSR2` | `0xc` (12) |
| `FX_SIG_BLOCK` | `0x0` (0) |
| `FX_SIG_SETMASK` | `0x2` (2) |
| `FX_SIG_UNBLOCK` | `0x1` (1) |
| `FX_SOCKETPAIR_FDS` | `0x2` (2) |
| `FX_SOL_SOCKET` | `0x1` (1) |
| `FX_SO_ERROR` | `0x4` (4) |
| `FX_SO_RCVTIMEO` | `0x14` (20) |
| `FX_SO_SNDTIMEO` | `0x15` (21) |
| `FX_SO_TYPE` | `0x3` (3) |
| `FX_SS_DISABLE` | `0x2` (2) |
| `FX_SS_ONSTACK` | `0x1` (1) |
| `FX_SYNC_FILE_RANGE_WAIT_AFTER` | `0x4` (4) |
| `FX_SYNC_FILE_RANGE_WAIT_BEFORE` | `0x1` (1) |
| `FX_SYNC_FILE_RANGE_WRITE` | `0x2` (2) |
| `FX_TFD_NONBLOCK` | `0x1` (1) |
| `FX_TIMER_ABSTIME` | `0x1` (1) |
| `FX_TIOCGPGRP` | `0x540f` (21519) |
| `FX_TIOCGWINSZ` | `0x5413` (21523) |
| `FX_TIOCSCTTY` | `0x540e` (21518) |
| `FX_TIOCSPGRP` | `0x5410` (21520) |
| `FX_UNIX_PATH_MAX` | `0x6c` (108) |
| `FX_UTIME_NOW` | `0x3fffffff` (1073741823) |
| `FX_UTIME_OMIT` | `0x3ffffffe` (1073741822) |
| `FX_WCONTINUED` | `0x8` (8) |
| `FX_WEXITED` | `0x4` (4) |
| `FX_WNOHANG` | `0x1` (1) |
| `FX_WSTOPPED` | `0x2` (2) |
| `FX_W_OK` | `0x2` (2) |
| `FX_X_OK` | `0x1` (1) |
| `FX_accept` | `0x505` (1285) |
| `FX_accept4` | `0x516` (1302) |
| `FX_access` | `0x114` (276) |
| `FX_alarm` | `0x33c` (828) |
| `FX_arch_prctl` | `0x337` (823) |
| `FX_audio_drain` | `0x70a` (1802) |
| `FX_audio_flush` | `0x70b` (1803) |
| `FX_audio_info` | `0x706` (1798) |
| `FX_audio_play` | `0x707` (1799) |
| `FX_audio_submit` | `0x709` (1801) |
| `FX_audio_volume` | `0x708` (1800) |
| `FX_audit` | `0x310` (784) |
| `FX_bind` | `0x502` (1282) |
| `FX_brk` | `0x201` (513) |
| `FX_capdrop` | `0x315` (789) |
| `FX_capget` | `0x314` (788) |
| `FX_cgroup` | `0x311` (785) |
| `FX_chdir` | `0x106` (262) |
| `FX_chmod` | `0x105` (261) |
| `FX_chown` | `0x108` (264) |
| `FX_clear` | `0x607` (1543) |
| `FX_clock` | `0x602` (1538) |
| `FX_clock_getres` | `0x32a` (810) |
| `FX_clock_nanosleep` | `0x32b` (811) |
| `FX_clock_settime` | `0x610` (1552) |
| `FX_clone` | `0x316` (790) |
| `FX_close` | `0x4` (4) |
| `FX_close_range` | `0x12d` (301) |
| `FX_connect` | `0x503` (1283) |
| `FX_console_gen` | `0x604` (1540) |
| `FX_copy_file_range` | `0x12b` (299) |
| `FX_debug` | `0xf01` (3841) |
| `FX_delete_module` | `0x606` (1542) |
| `FX_dup` | `0x8` (8) |
| `FX_dup2` | `0x9` (9) |
| `FX_dup3` | `0xd` (13) |
| `FX_epoll_create` | `0x50d` (1293) |
| `FX_epoll_ctl` | `0x50e` (1294) |
| `FX_epoll_wait` | `0x50f` (1295) |
| `FX_eventfd` | `0x419` (1049) |
| `FX_eventfd2` | `0x427` (1063) |
| `FX_exec` | `0x303` (771) |
| `FX_exit` | `0x301` (769) |
| `FX_exit_group` | `0x341` (833) |
| `FX_faccessat` | `0x126` (294) |
| `FX_fallocate` | `0x11c` (284) |
| `FX_fb_blit` | `0x703` (1795) |
| `FX_fb_info` | `0x702` (1794) |
| `FX_fchdir` | `0x12a` (298) |
| `FX_fchmod` | `0x116` (278) |
| `FX_fchmodat` | `0x11a` (282) |
| `FX_fchmodat2` | `0x131` (305) |
| `FX_fchown` | `0x117` (279) |
| `FX_fchownat` | `0x11b` (283) |
| `FX_fcntl` | `0x425` (1061) |
| `FX_fdatasync` | `0x10f` (271) |
| `FX_filter` | `0x50c` (1292) |
| `FX_finit_module` | `0x60a` (1546) |
| `FX_fork` | `0x302` (770) |
| `FX_fstat` | `0x16` (22) |
| `FX_fstatat` | `0x10c` (268) |
| `FX_fstatfs` | `0x121` (289) |
| `FX_fsync` | `0x10e` (270) |
| `FX_fsync_path` | `0x112` (274) |
| `FX_ftruncate` | `0x41e` (1054) |
| `FX_futex` | `0x317` (791) |
| `FX_futimens` | `0x12f` (303) |
| `FX_getcpu` | `0x335` (821) |
| `FX_getcwd` | `0x107` (263) |
| `FX_getdents64` | `0x10d` (269) |
| `FX_getegid` | `0x351` (849) |
| `FX_getentropy` | `0x60d` (1549) |
| `FX_geteuid` | `0x350` (848) |
| `FX_getgid` | `0x30d` (781) |
| `FX_getgroups` | `0x34a` (842) |
| `FX_gethostname` | `0x60f` (1551) |
| `FX_getitimer` | `0x33e` (830) |
| `FX_getpeername` | `0x511` (1297) |
| `FX_getpgid` | `0x31a` (794) |
| `FX_getpid` | `0x305` (773) |
| `FX_getppid` | `0x306` (774) |
| `FX_getpriority` | `0x356` (854) |
| `FX_getrandom` | `0x60c` (1548) |
| `FX_getresgid` | `0x32e` (814) |
| `FX_getresuid` | `0x32d` (813) |
| `FX_getrlimit` | `0x325` (805) |
| `FX_getrusage` | `0x328` (808) |
| `FX_getsid` | `0x31c` (796) |
| `FX_getsockname` | `0x510` (1296) |
| `FX_getsockopt` | `0x513` (1299) |
| `FX_gettid` | `0x30a` (778) |
| `FX_gettimeofday` | `0x609` (1545) |
| `FX_getuid` | `0x30c` (780) |
| `FX_gfx_hold` | `0x704` (1796) |
| `FX_http_get` | `0x540` (1344) |
| `FX_init_module` | `0x605` (1541) |
| `FX_input` | `0x705` (1797) |
| `FX_ioctl` | `0x6` (6) |
| `FX_ipv6_test` | `0x530` (1328) |
| `FX_link` | `0x125` (293) |
| `FX_linkat` | `0x128` (296) |
| `FX_listen` | `0x504` (1284) |
| `FX_madvise` | `0x208` (520) |
| `FX_map` | `0x202` (514) |
| `FX_membarrier` | `0x34e` (846) |
| `FX_memfd_create` | `0x60b` (1547) |
| `FX_mincore` | `0x209` (521) |
| `FX_mkdir` | `0x103` (259) |
| `FX_mkdirat` | `0x119` (281) |
| `FX_mlock` | `0x342` (834) |
| `FX_mlockall` | `0x344` (836) |
| `FX_mmap_file` | `0x205` (517) |
| `FX_mount` | `0x109` (265) |
| `FX_mremap` | `0x207` (519) |
| `FX_msync` | `0x206` (518) |
| `FX_munlock` | `0x343` (835) |
| `FX_munlockall` | `0x345` (837) |
| `FX_nanosleep` | `0x324` (804) |
| `FX_netfilter` | `0x541` (1345) |
| `FX_netinfo` | `0x50a` (1290) |
| `FX_open` | `0x3` (3) |
| `FX_openat` | `0x10b` (267) |
| `FX_overlay_mount` | `0x130` (304) |
| `FX_pause` | `0x330` (816) |
| `FX_peek` | `0xa` (10) |
| `FX_personality` | `0x33b` (827) |
| `FX_ping` | `0x50b` (1291) |
| `FX_pipe` | `0x401` (1025) |
| `FX_pipe2` | `0x426` (1062) |
| `FX_poll` | `0x7` (7) |
| `FX_pollfds` | `0x10` (16) |
| `FX_posix_fadvise` | `0x20a` (522) |
| `FX_ppoll` | `0x11` (17) |
| `FX_prctl` | `0x327` (807) |
| `FX_pread64` | `0xe` (14) |
| `FX_preadv` | `0x14` (20) |
| `FX_prlimit64` | `0x338` (824) |
| `FX_protect` | `0x204` (516) |
| `FX_pselect6` | `0x13` (19) |
| `FX_pwrite64` | `0xf` (15) |
| `FX_pwritev` | `0x15` (21) |
| `FX_random` | `0x603` (1539) |
| `FX_read` | `0x1` (1) |
| `FX_readdir` | `0x104` (260) |
| `FX_readlink` | `0x123` (291) |
| `FX_readlinkat` | `0x124` (292) |
| `FX_readv` | `0xb` (11) |
| `FX_reboot` | `0x403` (1027) |
| `FX_recv` | `0x507` (1287) |
| `FX_recvfrom` | `0x509` (1289) |
| `FX_recvmsg` | `0x515` (1301) |
| `FX_rename` | `0x110` (272) |
| `FX_renameat` | `0x111` (273) |
| `FX_renameat2` | `0x11e` (286) |
| `FX_restrict` | `0x313` (787) |
| `FX_rmdir` | `0x113` (275) |
| `FX_rt_sigaction` | `0x31e` (798) |
| `FX_rt_sigprocmask` | `0x31f` (799) |
| `FX_rt_sigqueueinfo` | `0x348` (840) |
| `FX_rt_sigreturn` | `0x320` (800) |
| `FX_sched_getaffinity` | `0x349` (841) |
| `FX_sched_getparam` | `0x354` (852) |
| `FX_sched_getscheduler` | `0x353` (851) |
| `FX_sched_rr_get_interval` | `0x34f` (847) |
| `FX_sched_setaffinity` | `0x34c` (844) |
| `FX_sched_setscheduler` | `0x352` (850) |
| `FX_seccomp` | `0x340` (832) |
| `FX_seek` | `0x5` (5) |
| `FX_select` | `0x12` (18) |
| `FX_sem_open` | `0x420` (1056) |
| `FX_sem_post` | `0x423` (1059) |
| `FX_sem_trywait` | `0x422` (1058) |
| `FX_sem_unlink` | `0x424` (1060) |
| `FX_sem_wait` | `0x421` (1057) |
| `FX_send` | `0x506` (1286) |
| `FX_sendfile` | `0x11d` (285) |
| `FX_sendmsg` | `0x514` (1300) |
| `FX_sendto` | `0x508` (1288) |
| `FX_set_robust_list` | `0x318` (792) |
| `FX_set_tid_address` | `0x336` (822) |
| `FX_set_tls` | `0x30b` (779) |
| `FX_setgid` | `0x30f` (783) |
| `FX_setgroups` | `0x34b` (843) |
| `FX_sethostname` | `0x60e` (1550) |
| `FX_setitimer` | `0x33d` (829) |
| `FX_setpgid` | `0x319` (793) |
| `FX_setpriority` | `0x355` (853) |
| `FX_setregid` | `0x33a` (826) |
| `FX_setresgid` | `0x333` (819) |
| `FX_setresuid` | `0x332` (818) |
| `FX_setreuid` | `0x339` (825) |
| `FX_setrlimit` | `0x326` (806) |
| `FX_setsid` | `0x31b` (795) |
| `FX_setsockopt` | `0x512` (1298) |
| `FX_setuid` | `0x30e` (782) |
| `FX_shm_attach` | `0x42a` (1066) |
| `FX_shm_open` | `0x41d` (1053) |
| `FX_shm_unlink` | `0x41f` (1055) |
| `FX_shutdown` | `0x402` (1026) |
| `FX_sigaltstack` | `0x321` (801) |
| `FX_signal` | `0x307` (775) |
| `FX_signalfd` | `0x41c` (1052) |
| `FX_signalfd4` | `0x429` (1065) |
| `FX_sigpending` | `0x329` (809) |
| `FX_sigqueue` | `0x346` (838) |
| `FX_sigsuspend` | `0x331` (817) |
| `FX_sigtimedwait` | `0x347` (839) |
| `FX_sleep` | `0x309` (777) |
| `FX_socket` | `0x501` (1281) |
| `FX_socket_shutdown` | `0x517` (1303) |
| `FX_stat` | `0x101` (257) |
| `FX_statfs` | `0x120` (288) |
| `FX_symlink` | `0x122` (290) |
| `FX_symlinkat` | `0x129` (297) |
| `FX_sync` | `0x115` (277) |
| `FX_sync_file_range` | `0x12c` (300) |
| `FX_syncfs` | `0x11f` (287) |
| `FX_sysinfo` | `0x601` (1537) |
| `FX_tcgetpgrp` | `0x322` (802) |
| `FX_tcsetpgrp` | `0x323` (803) |
| `FX_tgkill` | `0x32c` (812) |
| `FX_timerfd_create` | `0x41a` (1050) |
| `FX_timerfd_gettime` | `0x428` (1064) |
| `FX_timerfd_settime` | `0x41b` (1051) |
| `FX_times` | `0x334` (820) |
| `FX_tkill` | `0x32f` (815) |
| `FX_truncate` | `0x127` (295) |
| `FX_tty_raw` | `0x701` (1793) |
| `FX_umount` | `0x10a` (266) |
| `FX_uname` | `0x608` (1544) |
| `FX_unix_accept` | `0x415` (1045) |
| `FX_unix_bind` | `0x412` (1042) |
| `FX_unix_connect` | `0x413` (1043) |
| `FX_unix_listen` | `0x414` (1044) |
| `FX_unix_recv` | `0x417` (1047) |
| `FX_unix_send` | `0x416` (1046) |
| `FX_unix_socket` | `0x410` (1040) |
| `FX_unix_socketpair` | `0x411` (1041) |
| `FX_unix_unlink` | `0x418` (1048) |
| `FX_unlink` | `0x102` (258) |
| `FX_unlinkat` | `0x118` (280) |
| `FX_unmap` | `0x203` (515) |
| `FX_unshare` | `0x312` (786) |
| `FX_utimensat` | `0x12e` (302) |
| `FX_wait` | `0x304` (772) |
| `FX_waitid` | `0x31d` (797) |
| `FX_write` | `0x2` (2) |
| `FX_writev` | `0xc` (12) |
| `FX_yield` | `0x308` (776) |

## Structures

### `struct freax_audio_info`

Size: 16 bytes.

| Offset | Field |
|---:|---|
| 0 | `present` |
| 4 | `rate` |
| 8 | `played` |

### `struct freax_dirent64`

Size: 24 bytes.

| Offset | Field |
|---:|---|
| 0 | `ino` |
| 8 | `off` |
| 16 | `reclen` |
| 18 | `type` |
| 19 | `pad` |
| 24 | `name` |

### `struct freax_epoll_event`

Size: 16 bytes.

| Offset | Field |
|---:|---|
| 0 | `events` |
| 4 | `pad` |
| 8 | `data` |

### `struct freax_fb_info`

Size: 16 bytes.

| Offset | Field |
|---:|---|
| 0 | `width` |
| 4 | `height` |
| 8 | `pitch` |
| 12 | `bpp` |

### `struct freax_fd_set`

Size: 128 bytes.

| Offset | Field |
|---:|---|
| 0 | `bits` |

### `struct freax_http_args`

Size: 64 bytes.

| Offset | Field |
|---:|---|
| 0 | `host` |
| 8 | `path` |
| 16 | `out` |
| 24 | `cap` |
| 32 | `out_len` |
| 40 | `status` |
| 48 | `timeout_ms` |
| 56 | `port` |

### `struct freax_input_event`

Size: 32 bytes.

| Offset | Field |
|---:|---|
| 0 | `type` |
| 4 | `seq` |
| 8 | `dx` |
| 12 | `dy` |
| 16 | `wheel` |
| 20 | `buttons` |
| 24 | `key` |
| 28 | `pad` |

### `struct freax_iovec`

Size: 16 bytes.

| Offset | Field |
|---:|---|
| 0 | `base` |
| 8 | `len` |

### `struct freax_itimerval`

Size: 32 bytes.

| Offset | Field |
|---:|---|
| 0 | `interval` |
| 16 | `value` |

### `struct freax_map_args`

Size: 32 bytes.

| Offset | Field |
|---:|---|
| 0 | `addr` |
| 8 | `length` |
| 16 | `prot` |
| 24 | `flags` |

### `struct freax_msghdr`

Size: 56 bytes.

| Offset | Field |
|---:|---|
| 0 | `name` |
| 8 | `namelen` |
| 12 | `pad` |
| 16 | `iov` |
| 24 | `iovlen` |
| 32 | `control` |
| 40 | `controllen` |
| 48 | `flags` |
| 52 | `pad2` |

### `struct freax_netfilter_rule`

Size: 24 bytes.

| Offset | Field |
|---:|---|
| 0 | `action` |
| 4 | `proto` |
| 8 | `src` |
| 12 | `dst` |
| 16 | `src_mask` |
| 20 | `dst_mask` |

### `struct freax_netinfo`

Size: 56 bytes.

| Offset | Field |
|---:|---|
| 0 | `name` |
| 16 | `mac` |
| 22 | `mtu` |
| 24 | `ip` |
| 28 | `mask` |
| 32 | `gateway` |
| 40 | `rx_packets` |
| 48 | `tx_packets` |

### `struct freax_pollfd`

Size: 12 bytes.

| Offset | Field |
|---:|---|
| 0 | `fd` |
| 4 | `events` |
| 8 | `revents` |

### `struct freax_rlimit`

Size: 16 bytes.

| Offset | Field |
|---:|---|
| 0 | `cur` |
| 8 | `max` |

### `struct freax_robust_list`

Size: 16 bytes.

| Offset | Field |
|---:|---|
| 0 | `next` |
| 8 | `futex_offset` |

### `struct freax_rusage`

Size: 120 bytes.

| Offset | Field |
|---:|---|
| 0 | `utime_sec` |
| 8 | `utime_usec` |
| 16 | `stime_sec` |
| 24 | `stime_usec` |
| 32 | `maxrss` |
| 40 | `minflt` |
| 48 | `majflt` |
| 56 | `nswap` |
| 64 | `inblock` |
| 72 | `oublock` |
| 80 | `msgsnd` |
| 88 | `msgrcv` |
| 96 | `nsignals` |
| 104 | `nvcsw` |
| 112 | `nivcsw` |

### `struct freax_sched_param`

Size: 8 bytes.

| Offset | Field |
|---:|---|
| 0 | `sched_priority` |
| 4 | `pad` |

### `struct freax_sigaction`

Size: 32 bytes.

| Offset | Field |
|---:|---|
| 0 | `handler` |
| 8 | `restorer` |
| 16 | `mask` |
| 24 | `flags` |

### `struct freax_siginfo`

Size: 24 bytes.

| Offset | Field |
|---:|---|
| 0 | `signo` |
| 4 | `errno_value` |
| 8 | `code` |
| 12 | `pid` |
| 16 | `uid` |
| 20 | `status` |

### `struct freax_sockaddr`

Size: 8 bytes.

| Offset | Field |
|---:|---|
| 0 | `addr` |
| 4 | `port` |
| 6 | `pad` |

### `struct freax_sockaddr_un`

Size: 108 bytes.

| Offset | Field |
|---:|---|
| 0 | `family` |
| 2 | `pad` |
| 4 | `path` |

### `struct freax_stack`

Size: 24 bytes.

| Offset | Field |
|---:|---|
| 0 | `sp` |
| 8 | `size` |
| 16 | `flags` |
| 20 | `pad` |

### `struct freax_stat`

Size: 72 bytes.

| Offset | Field |
|---:|---|
| 0 | `size` |
| 8 | `type` |
| 12 | `mode` |
| 16 | `uid` |
| 20 | `gid` |
| 24 | `dev` |
| 32 | `ino` |
| 40 | `nlink` |
| 44 | `pad` |
| 48 | `atime` |
| 56 | `mtime` |
| 64 | `ctime` |

### `struct freax_statfs`

Size: 64 bytes.

| Offset | Field |
|---:|---|
| 0 | `type` |
| 4 | `bsize` |
| 8 | `blocks` |
| 16 | `bfree` |
| 24 | `bavail` |
| 32 | `files` |
| 40 | `ffree` |
| 48 | `namelen` |
| 52 | `frsize` |
| 56 | `fsid` |

### `struct freax_sysinfo`

Size: 120 bytes.

| Offset | Field |
|---:|---|
| 0 | `abi_major` |
| 4 | `abi_minor` |
| 8 | `cpu_count` |
| 12 | `page_size` |
| 16 | `mem_total` |
| 24 | `mem_free` |
| 32 | `uptime_ns` |
| 40 | `name` |
| 56 | `version` |
| 72 | `arch` |
| 88 | `author` |

### `struct freax_timespec`

Size: 16 bytes.

| Offset | Field |
|---:|---|
| 0 | `sec` |
| 8 | `nsec` |

### `struct freax_timeval`

Size: 16 bytes.

| Offset | Field |
|---:|---|
| 0 | `sec` |
| 8 | `usec` |

### `struct freax_tms`

Size: 32 bytes.

| Offset | Field |
|---:|---|
| 0 | `utime` |
| 8 | `stime` |
| 16 | `cutime` |
| 24 | `cstime` |

### `struct freax_utsname`

Size: 390 bytes.

| Offset | Field |
|---:|---|
| 0 | `sysname` |
| 65 | `nodename` |
| 130 | `release` |
| 195 | `version` |
| 260 | `machine` |
| 325 | `domainname` |

### `struct freax_winsize`

Size: 8 bytes.

| Offset | Field |
|---:|---|
| 0 | `ws_row` |
| 2 | `ws_col` |
| 4 | `ws_xpixel` |
| 6 | `ws_ypixel` |

### `struct fx_filter_insn`

Size: 8 bytes.

| Offset | Field |
|---:|---|
| 0 | `code` |
| 2 | `jt` |
| 3 | `jf` |
| 4 | `k` |
