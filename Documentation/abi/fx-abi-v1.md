# FX ABI v1 reference

Generated from `include/uapi/freax/*.h` by `tools/abi_snapshot.py`.

ABI major 1, minor 1.

## Constants

| Name | Value |
|---|---:|
| `FREAX_ABI_MAJOR` | `0x1` (1) |
| `FREAX_ABI_MINOR` | `0x1` (1) |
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
| `FREAX_MAP_ANONYMOUS` | `0x20` (32) |
| `FREAX_MAP_FIXED` | `0x10` (16) |
| `FREAX_MAP_PRIVATE` | `0x2` (2) |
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
| `FREAX_SYS_EXECVE` | `0x303` (771) |
| `FREAX_SYS_EXIT` | `0x301` (769) |
| `FREAX_SYS_FORK` | `0x302` (770) |
| `FREAX_SYS_GETPID` | `0x305` (773) |
| `FREAX_SYS_GETPPID` | `0x306` (774) |
| `FREAX_SYS_GETTID` | `0x30a` (778) |
| `FREAX_SYS_KILL` | `0x307` (775) |
| `FREAX_SYS_MMAP` | `0x202` (514) |
| `FREAX_SYS_MPROTECT` | `0x204` (516) |
| `FREAX_SYS_MUNMAP` | `0x203` (515) |
| `FREAX_SYS_RANDOM` | `0x603` (1539) |
| `FREAX_SYS_READ` | `0x1` (1) |
| `FREAX_SYS_SET_TLS` | `0x30b` (779) |
| `FREAX_SYS_SLEEP` | `0x309` (777) |
| `FREAX_SYS_SYSINFO` | `0x601` (1537) |
| `FREAX_SYS_WAIT4` | `0x304` (772) |
| `FREAX_SYS_WRITE` | `0x2` (2) |
| `FREAX_SYS_YIELD` | `0x308` (776) |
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
| `FX_CLONE_NEWNS` | `0x2` (2) |
| `FX_CLONE_NEWPID` | `0x1` (1) |
| `FX_FILTER_MAX_INSNS` | `0x40` (64) |
| `FX_SIGCHLD` | `0x11` (17) |
| `FX_SIGHUP` | `0x1` (1) |
| `FX_SIGINT` | `0x2` (2) |
| `FX_SIGKILL` | `0x9` (9) |
| `FX_SIGTERM` | `0xf` (15) |
| `FX_WNOHANG` | `0x1` (1) |
| `FX_accept` | `0x505` (1285) |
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
| `FX_exec` | `0x303` (771) |
| `FX_exit` | `0x301` (769) |
| `FX_filter` | `0x50c` (1292) |
| `FX_fork` | `0x302` (770) |
| `FX_fstatat` | `0x10c` (268) |
| `FX_getcwd` | `0x107` (263) |
| `FX_getdents64` | `0x10d` (269) |
| `FX_getgid` | `0x30d` (781) |
| `FX_getpid` | `0x305` (773) |
| `FX_getppid` | `0x306` (774) |
| `FX_gettid` | `0x30a` (778) |
| `FX_getuid` | `0x30c` (780) |
| `FX_init_module` | `0x605` (1541) |
| `FX_ioctl` | `0x6` (6) |
| `FX_listen` | `0x504` (1284) |
| `FX_map` | `0x202` (514) |
| `FX_mkdir` | `0x103` (259) |
| `FX_mount` | `0x109` (265) |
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
| `FX_restrict` | `0x313` (787) |
| `FX_seek` | `0x5` (5) |
| `FX_send` | `0x506` (1286) |
| `FX_sendto` | `0x508` (1288) |
| `FX_set_tls` | `0x30b` (779) |
| `FX_setgid` | `0x30f` (783) |
| `FX_setuid` | `0x30e` (782) |
| `FX_shutdown` | `0x402` (1026) |
| `FX_signal` | `0x307` (775) |
| `FX_sleep` | `0x309` (777) |
| `FX_socket` | `0x501` (1281) |
| `FX_stat` | `0x101` (257) |
| `FX_sysinfo` | `0x601` (1537) |
| `FX_umount` | `0x10a` (266) |
| `FX_unlink` | `0x102` (258) |
| `FX_unmap` | `0x203` (515) |
| `FX_unshare` | `0x312` (786) |
| `FX_wait` | `0x304` (772) |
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

### `struct freax_sockaddr`

Size: 8 bytes.

| Offset | Field |
|---:|---|
| 0 | `addr` |
| 4 | `port` |
| 6 | `pad` |

### `struct freax_stat`

Size: 24 bytes.

| Offset | Field |
|---:|---|
| 0 | `size` |
| 8 | `type` |
| 12 | `mode` |
| 16 | `uid` |
| 20 | `gid` |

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

### `struct fx_filter_insn`

Size: 8 bytes.

| Offset | Field |
|---:|---|
| 0 | `code` |
| 2 | `jt` |
| 3 | `jf` |
| 4 | `k` |
