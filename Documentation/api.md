# Freax 原生 API

Freax 的系统调用 API 由本项目自行定义，不追求与任何既有内核的 ABI 兼容。
唯一权威定义在 `include/uapi/freax/syscall.h`，内核分派与用户程序都从该文件取号。

## 编号规则

按功能类分段，每类 256 个号：

| 段 | 起始 | 用途 |
|---|---|---|
| BASE | 0x000 | 流式 I/O |
| FS | 0x100 | 文件系统 |
| MM | 0x200 | 内存映射 |
| PROC | 0x300 | 进程与线程 |
| IPC | 0x400 | 进程间通信（规划中） |
| NET | 0x500 | 套接字与网络信息 |
| SYS | 0x600 | 系统信息与时间 |
| DEV | 0x700 | 设备（规划中） |
| VENDOR | 0x800 | Freax 专有扩展，永不与标准段冲突 |
| DEBUG | 0xF00 | 调试与测试，不进入稳定 ABI |

新增调用必须落在对应段内，且同一段内号不复用。

## 当前调用表

| 号 | 名称 | 参数 | 返回 |
|---|---|---|---|
| 0x001 | FX_read | (fd, buf, len) | 字节数 / -errno |
| 0x002 | FX_write | (fd, buf, len) | 字节数 / -errno |
| 0x003 | FX_open | (path, flags, mode) | fd / -errno |
| 0x004 | FX_close | (fd) | 0 / -errno |
| 0x101 | FX_stat | (path, struct freax_stat *) | 0 / -errno |
| 0x201 | FX_brk | (addr) | 新断点（未实现返回旧值） |
| 0x202 | FX_map | (struct freax_map_args *) | 地址 / -errno |
| 0x203 | FX_unmap | (addr, len) | 0 / -errno |
| 0x204 | FX_protect | (addr, len, prot) | 0 / -errno |
| 0x301 | FX_exit | (code) | 不返回 |
| 0x302 | FX_fork | () | 子进程 0 / 父进程 pid |
| 0x303 | FX_exec | (path) | 不返回或 -errno |
| 0x304 | FX_wait | (pid, int *status) | 子 pid / -errno |
| 0x305 | FX_getpid | () | pid |
| 0x306 | FX_getppid | () | ppid |
| 0x307 | FX_signal | (pid, sig) | 0 / -errno |
| 0x308 | FX_yield | () | 0 |
| 0x309 | FX_sleep | (const struct freax_timespec *) | 0 |
| 0x30A | FX_gettid | () | tid |
| 0x30B | FX_set_tls | (base) | 0 |
| 0x30C | FX_getuid | () | uid |
| 0x30D | FX_getgid | () | gid |
| 0x30E | FX_setuid | (uid) | 0 / -EPERM |
| 0x30F | FX_setgid | (gid) | 0 / -EPERM |
| 0x310 | FX_audit | (buf, cap) | 字节数 / -errno |
| 0x311 | FX_cgroup | (op, value) | op0 设内存上限 MiB；1 用量页；2 上限页；3 设 CPU 配额百分比；4 查配额；5 查节流次数 |
| 0x312 | FX_unshare | (flags) | 0；FX_CLONE_NEWPID 为后续子进程建立 PID namespace，FX_CLONE_NEWNS 复制当前挂载 namespace |
| 0x108 | FX_chown | (path, uid, gid) | 0 / -EPERM（仅 root） |
| 0x109 | FX_mount | (device, target) | 0 / -ENODEV / -EPERM |
| 0x10A | FX_umount | (target) | 0 / -ENOENT |
| 0x50C | FX_filter | (handle, prog, count) | 0；count=0 表示卸下过滤器 |
| 0x401 | FX_pipe | (int fds[2]) | 0；fds[0] 读端 fds[1] 写端 |
| 0x402 | FX_shutdown | () | 不返回：ACPI S5 断电 |
| 0x403 | FX_reboot | () | 不返回：复位 |
| 0x102 | FX_unlink | (path) | 0 / -errno |
| 0x103 | FX_mkdir | (path) | 0 / -errno |
| 0x501 | FX_socket | (type) | 句柄 / -errno |
| 0x502 | FX_bind | (handle, port) | 0 / -errno |
| 0x503 | FX_connect | (handle, struct freax_sockaddr *) | 0 / -errno |
| 0x504 | FX_listen | (handle, backlog) | 0 / -errno |
| 0x505 | FX_accept | (handle) | 新句柄 / -errno |
| 0x506 | FX_send | (handle, buf, len) | 字节数 / -errno |
| 0x507 | FX_recv | (handle, buf, cap) | 字节数 / -errno |
| 0x508 | FX_sendto | (handle, buf, len, const struct freax_sockaddr *) | 字节数 / -errno |
| 0x509 | FX_recvfrom | (handle, buf, cap, struct freax_sockaddr *) | 字节数 / -errno |
| 0x50A | FX_netinfo | (struct freax_netinfo *) | 0 / -errno |
| 0x50B | FX_ping | (ipv4) | 0 / -ETIMEDOUT |
| 0x601 | FX_sysinfo | (struct freax_sysinfo *) | 0 |
| 0x602 | FX_clock | (clockid, struct freax_timespec *) | 0 |
| 0x603 | FX_random | (buf, len) | 字节数 |
| 0x605 | FX_init_module | (image, len, name) | 0 / -errno；仅 root，镜像最大 4 MiB，x86_64 ET_REL |
| 0x606 | FX_delete_module | (name) | 0 / -errno；仅 root |
| 0x313 | FX_restrict | (u16 *numbers, count) | 0 / -errno；仅收紧当前进程的 syscall 白名单，fork/exec 继承 |
| 0x314 | FX_capget | () | 当前 capability 位图 |
| 0x315 | FX_capdrop | (mask) | 0 / -EPERM；只清除当前持有的 capability，不能恢复 |
| 0x126 | FX_faccessat | (dirfd, path, mode, flags) | 0 / -errno；flags 只接受 0 |
| 0x127 | FX_truncate | (path, length) | 0 / -errno |
| 0x128 | FX_linkat | (olddirfd, oldpath, newdirfd, newpath, flags) | 0 / -errno；flags 只接受 0 |
| 0x129 | FX_symlinkat | (target, newdirfd, newpath) | 0 / -errno |
| 0x12A | FX_fchdir | (fd) | 0 / -ENOTDIR / -EBADF；目录只读 fd |
| 0x12B | FX_copy_file_range | (fd_in, off_in, fd_out, off_out, len, flags) | 字节数 / -errno |
| 0x12C | FX_sync_file_range | (fd, offset, nbytes, flags) | 0 / -errno |
| 0x12D | FX_close_range | (first, last, flags) | 0 / -EINVAL；flags 只接受 0 |
| 0x20A | FX_posix_fadvise | (fd, offset, len, advice) | 0 / -errno；advice 0..5 |
| 0x349 | FX_sched_getaffinity | (pid, size, u64 *mask) | 写入字节数 / -errno |
| 0x60C | FX_getrandom | (buf, len, flags) | 字节数 / -errno；仅接受 FX_GRND_NONBLOCK |
| 0x60D | FX_getentropy | (buf, len) | 0 / -errno；len 1..256 |
| 0x014 | FX_preadv | (fd, iovec, count, offset) | 字节数 / -errno |
| 0x015 | FX_pwritev | (fd, iovec, count, offset) | 字节数 / -errno |
| 0x016 | FX_fstat | (fd, struct freax_stat *) | 0 / -errno |
| 0x12E | FX_utimensat | (dirfd, path, times, flags) | 0 / -errno；支持 NOW/OMIT |
| 0x12F | FX_futimens | (fd, times) | 0 / -errno |
| 0x34A | FX_getgroups | (size, gid list) | 组数 / -errno |
| 0x34B | FX_setgroups | (size, gid list) | 0 / -EPERM；当前只接受空列表 |
| 0x60E | FX_sethostname | (name, len) | 0 / -EPERM |
| 0x60F | FX_gethostname | (buf, len) | 0 / -errno |
| 0x610 | FX_clock_settime | (clockid, timespec *) | 0 / -EPERM |
| 0x701 | FX_tty_raw | (enable) | 旧状态 / -errno |
| 0x702 | FX_fb_info | (struct freax_fb_info *) | 0 / -ENODEV |
| 0x703 | FX_fb_blit | (x, y, w, h, argb) | 0 / -errno |
| 0x130 | FX_overlay_mount | (lower, upper, target) | 0 / -errno |

`FX_protect` 与 `FX_unmap` 仅允许用户地址范围；当前只支持完整 VMA 区间操作，
部分 VMA 改权/解除映射返回 `-EINVAL`，不得误报成功。`FX_protect` 更新现有
页的可写和 NX 位，但写时复制页在写缺页前仍保留只读属性。

`FX_restrict` 最多接受 128 个 syscall 编号，列表必须包含 `FX_exit`；安装后仅能
收紧，不能扩大权限。拒绝的 syscall 返回 `-EPERM` 并写入审计环。这是有限的
编号白名单，并非原规格要求的 BPF/seccomp `KILL`/`ERRNO`/`TRACE` 语义。

当前 capability 仅实现 `FREAX_CAP_SYS_MODULE`（位 0），控制模块加载与卸载，
不代表 Linux capability 兼容。初始用户任务持有该位；fork 和 exec 继承当前位图；
`FX_capdrop` 只能清除已持有位，尝试增加或恢复位返回 `-EPERM`。root 调用
`FX_setuid` 降为非 root 时 capability 全部清除；UID 仍为 0 也不能绕过模块
capability 检查。此机制是最小权限子集，不涵盖其他特权操作或 Linux 的
permitted/effective/inheritable/bounding 集合。

模块镜像当前要求 `-mcmodel=large`、x86_64 ELF64 ET_REL 与 `freax_module_init` 入口，
可选 `freax_module_exit`。只导出 `printk`、`kmalloc`、`kfree`、`vmalloc`、`vfree`、
`sched_sleep_ms`、`time_uptime_ms`。`/proc/modules` 提供模块名列表。
加载前验证 ECDSA-P384/SHA-384 签名，签名域包括 ELF、模块名称、ABI 与格式版本；
模块使用独立 VA 和按节收紧的页权限。只有摘要绑定的已审查演示载荷可在同步
入口退出、跨核 TLB 确认后卸载；其他已签名模块和初始化失败模块拒绝卸载。
没有通用异步回调引用跟踪、密钥撤销或完整可信启动链；签名不等于沙箱，
也不能声称整机 Secure Boot。详细边界见 `Documentation/module-signing.md` 与
`tasks/L12-MODULE-ISOLATION.md`。

## 调用约定

```
rax = 调用号
rdi rsi rdx r10 r8 r9 = 参数 1..6
syscall 指令
返回值在 rax，负值为 -errno
```

`rcx` 与 `r11` 被 `syscall` 指令破坏，调用方不得依赖其值。
内核在每次返回用户态前重设 per-CPU 的内核栈槽与 `MSR_FS_BASE`。

## ABI 稳定性承诺

1. `include/uapi/freax/` 下的结构体字段只允许在末尾追加；已有字段的偏移、
   大小、语义永不改变。所有结构体必须有 `_Static_assert` 锁定尺寸。
2. 调用号永不复用。废弃的调用返回 `-ENOSYS`，不重新分配。
3. `FREAX_ABI_MAJOR` 只在破坏性变更时进位；新增调用只进 `FREAX_ABI_MINOR`。
4. `FX_CLASS_VENDOR`（0x800 起）留给 Freax 专有扩展，标准段永不占用。
5. `FX_CLASS_DEBUG`（0xF00 起）不进入稳定 ABI，可以随版本改动。

## 结构体

```c
struct freax_timespec { freax_s64 sec; freax_s64 nsec; };            /* 16 字节 */

struct freax_stat { freax_u64 size; freax_u32 type; freax_u32 mode; };  /* 16 字节 */

struct freax_sysinfo {                                                 /* 120 字节 */
    freax_u32 abi_major, abi_minor, cpu_count, page_size;
    freax_u64 mem_total, mem_free, uptime_ns;
    char name[16], version[16], arch[16], author[32];
};
```

```c
struct freax_sockaddr { freax_u32 addr; freax_u16 port; freax_u16 pad; };  /* 8 字节 */

struct freax_netinfo {                                                    /* 56 字节 */
    char name[16];
    freax_u8 mac[6];
    freax_u16 mtu;
    freax_u32 ip, mask, gateway;
    freax_u64 rx_packets, tx_packets;
};
```

套接字句柄从 `FREAX_SOCKET_BASE`（0x1000）起分配，与文件描述符空间不重叠；
`FX_close` 对落在该区间的句柄走套接字关闭路径。套接字属于创建它的进程，
进程退出时由内核回收。`addr` 一律是主机字节序的 IPv4 地址。

## fd 语义

- 0/1/2 在创建任务时即被保留为标准输入/输出/错误，`FX_open` 从 3 起分配。
- fd 表按任务私有，`FX_fork` 时逐项复制并给底层 inode 加引用。
- 任务退出时关闭全部 fd，引用计数归零的 inode 被回收。

## 用户地址空间布局

| 区间 | 用途 |
|---|---|
| 0x400000 | 程序映像（ELF PT_LOAD） |
| 0x10000000 起 | 匿名映射区，`FX_map` 从这里向上分配 |
| 0x3FFF0000 - 0x40000000 | 用户栈（16 页 VMA，按需缺页增长） |

`FX_map` 只接受 `FREAX_MAP_ANONYMOUS`；未映射区域访问由缺页处理按 VMA 决定
是补零还是投递 SIGSEGV。

## 与 Linux 的关系

Freax 不提供 Linux 二进制兼容，也不复用 Linux 的调用号或结构体布局。
需要 POSIX 语义的用户态由 Freax 自己的 libc 实现，它在上表之上提供
`read` / `write` / `fork` 等函数名，但底层走的是 `FX_*` 调用。
