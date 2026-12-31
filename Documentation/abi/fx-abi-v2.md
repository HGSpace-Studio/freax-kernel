# FX ABI v1 reference

Generated from `include/uapi/freax/*.h` by `tools/abi_snapshot.py`.

ABI major 1, minor 2.

## Constants

| Name | Value |
|---|---:|
| `FREAX_ABI_MAJOR` | `0x1` (1) |
| `FREAX_ABI_MINOR` | `0x2` (2) |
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
| `FX_IPC_EVENTFD` | `0x2` (2) |
| `FX_IPC_SIGNALFD` | `0x4` (4) |
| `FX_IPC_TIMERFD` | `0x3` (3) |
| `FX_IPC_UNIX` | `0x1` (1) |
| `FX_O_NOFOLLOW` | `0x20000` (131072) |
| `FX_O_NONBLOCK` | `0x800` (2048) |
| `FX_P_ALL` | `0x0` (0) |
| `FX_P_PGID` | `0x2` (2) |
| `FX_P_PID` | `0x1` (1) |
| `FX_R_OK` | `0x4` (4) |
| `FX_SA_ONSTACK` | `0x1` (1) |
| `FX_SFD_NONBLOCK` | `0x1` (1) |
| `FX_SHM_CREAT` | `0x1` (1) |
| `FX_SHM_EXCL` | `0x2` (2) |
| `FX_SHM_PATH_MAX` | `0x60` (96) |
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
| `FX_SIG_BLOCK` | `0x0` (0) |
| `FX_SIG_SETMASK` | `0x2` (2) |
| `FX_SIG_UNBLOCK` | `0x1` (1) |
| `FX_SOCKETPAIR_FDS` | `0x2` (2) |
| `FX_SS_DISABLE` | `0x2` (2) |
| `FX_SS_ONSTACK` | `0x1` (1) |
| `FX_TFD_NONBLOCK` | `0x1` (1) |
| `FX_TIOCGPGRP` | `0x540f` (21519) |
| `FX_TIOCGWINSZ` | `0x5413` (21523) |
| `FX_TIOCSCTTY` | `0x540e` (21518) |
| `FX_TIOCSPGRP` | `0x5410` (21520) |
| `FX_UNIX_PATH_MAX` | `0x6c` (108) |
| `FX_WCONTINUED` | `0x8` (8) |
| `FX_WEXITED` | `0x4` (4) |
| `FX_WNOHANG` | `0x1` (1) |
| `FX_WSTOPPED` | `0x2` (2) |
| `FX_W_OK` | `0x2` (2) |
| `FX_X_OK` | `0x1` (1) |
| `FX_accept` | `0x505` (1285) |
| `FX_access` | `0x114` (276) |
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
| `FX_clone` | `0x316` (790) |
| `FX_close` | `0x4` (4) |
| `FX_connect` | `0x503` (1283) |
| `FX_console_gen` | `0x604` (1540) |
| `FX_debug` | `0xf01` (3841) |
| `FX_delete_module` | `0x606` (1542) |
| `FX_dup` | `0x8` (8) |
| `FX_dup2` | `0x9` (9) |
| `FX_epoll_create` | `0x50d` (1293) |
| `FX_epoll_ctl` | `0x50e` (1294) |
| `FX_epoll_wait` | `0x50f` (1295) |
| `FX_eventfd` | `0x419` (1049) |
| `FX_exec` | `0x303` (771) |
| `FX_exit` | `0x301` (769) |
| `FX_fcntl` | `0x425` (1061) |
| `FX_fdatasync` | `0x10f` (271) |
| `FX_filter` | `0x50c` (1292) |
| `FX_fork` | `0x302` (770) |
| `FX_fstatat` | `0x10c` (268) |
| `FX_fsync` | `0x10e` (270) |
| `FX_fsync_path` | `0x112` (274) |
| `FX_ftruncate` | `0x41e` (1054) |
| `FX_futex` | `0x317` (791) |
| `FX_getcwd` | `0x107` (263) |
| `FX_getdents64` | `0x10d` (269) |
| `FX_getgid` | `0x30d` (781) |
| `FX_getpgid` | `0x31a` (794) |
| `FX_getpid` | `0x305` (773) |
| `FX_getppid` | `0x306` (774) |
| `FX_getsid` | `0x31c` (796) |
| `FX_gettid` | `0x30a` (778) |
| `FX_gettimeofday` | `0x609` (1545) |
| `FX_getuid` | `0x30c` (780) |
| `FX_http_get` | `0x540` (1344) |
| `FX_init_module` | `0x605` (1541) |
| `FX_ioctl` | `0x6` (6) |
| `FX_ipv6_test` | `0x530` (1328) |
| `FX_listen` | `0x504` (1284) |
| `FX_madvise` | `0x208` (520) |
| `FX_map` | `0x202` (514) |
| `FX_mincore` | `0x209` (521) |
| `FX_mkdir` | `0x103` (259) |
| `FX_mmap_file` | `0x205` (517) |
| `FX_mount` | `0x109` (265) |
| `FX_mremap` | `0x207` (519) |
| `FX_msync` | `0x206` (518) |
| `FX_netinfo` | `0x50a` (1290) |
| `FX_open` | `0x3` (3) |
| `FX_openat` | `0x10b` (267) |
| `FX_peek` | `0xa` (10) |
| `FX_ping` | `0x50b` (1291) |
| `FX_pipe` | `0x401` (1025) |
| `FX_poll` | `0x7` (7) |
| `FX_protect` | `0x204` (516) |
| `FX_random` | `0x603` (1539) |
| `FX_read` | `0x1` (1) |
| `FX_readdir` | `0x104` (260) |
| `FX_reboot` | `0x403` (1027) |
| `FX_recv` | `0x507` (1287) |
| `FX_recvfrom` | `0x509` (1289) |
| `FX_rename` | `0x110` (272) |
| `FX_renameat` | `0x111` (273) |
| `FX_restrict` | `0x313` (787) |
| `FX_rmdir` | `0x113` (275) |
| `FX_rt_sigaction` | `0x31e` (798) |
| `FX_rt_sigprocmask` | `0x31f` (799) |
| `FX_rt_sigreturn` | `0x320` (800) |
| `FX_seek` | `0x5` (5) |
| `FX_sem_open` | `0x420` (1056) |
| `FX_sem_post` | `0x423` (1059) |
| `FX_sem_trywait` | `0x422` (1058) |
| `FX_sem_unlink` | `0x424` (1060) |
| `FX_sem_wait` | `0x421` (1057) |
| `FX_send` | `0x506` (1286) |
| `FX_sendto` | `0x508` (1288) |
| `FX_set_robust_list` | `0x318` (792) |
| `FX_set_tls` | `0x30b` (779) |
| `FX_setgid` | `0x30f` (783) |
| `FX_setpgid` | `0x319` (793) |
| `FX_setsid` | `0x31b` (795) |
| `FX_setuid` | `0x30e` (782) |
| `FX_shm_open` | `0x41d` (1053) |
| `FX_shm_unlink` | `0x41f` (1055) |
| `FX_shutdown` | `0x402` (1026) |
| `FX_sigaltstack` | `0x321` (801) |
| `FX_signal` | `0x307` (775) |
| `FX_signalfd` | `0x41c` (1052) |
| `FX_sleep` | `0x309` (777) |
| `FX_socket` | `0x501` (1281) |
| `FX_stat` | `0x101` (257) |
| `FX_sync` | `0x115` (277) |
| `FX_sysinfo` | `0x601` (1537) |
| `FX_tcgetpgrp` | `0x322` (802) |
| `FX_tcsetpgrp` | `0x323` (803) |
| `FX_timerfd_create` | `0x41a` (1050) |
| `FX_timerfd_settime` | `0x41b` (1051) |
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
| `FX_unmap` | `0x203` (515) |
| `FX_unshare` | `0x312` (786) |
| `FX_wait` | `0x304` (772) |
| `FX_waitid` | `0x31d` (797) |
| `FX_write` | `0x2` (2) |
| `FX_yield` | `0x308` (776) |

## Structures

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

### `struct freax_map_args`

Size: 32 bytes.

| Offset | Field |
|---:|---|
| 0 | `addr` |
| 8 | `length` |
| 16 | `prot` |
| 24 | `flags` |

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

### `struct freax_robust_list`

Size: 16 bytes.

| Offset | Field |
|---:|---|
| 0 | `next` |
| 8 | `futex_offset` |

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
