#ifndef UAPI_FREAX_SYSCALL_H
#define UAPI_FREAX_SYSCALL_H

#ifdef __cplusplus
#define FREAX_STATIC_ASSERT static_assert
#else
#define FREAX_STATIC_ASSERT _Static_assert
#endif

typedef __UINT64_TYPE__  freax_u64;
typedef __INT64_TYPE__   freax_s64;
typedef __UINT32_TYPE__  freax_u32;
typedef __INT32_TYPE__   freax_s32;
typedef __UINT8_TYPE__   freax_u8;
typedef __UINT16_TYPE__  freax_u16;

#define FREAX_ABI_MAJOR 1
#define FREAX_ABI_MINOR 17

#define FX_CLASS_BASE   0x000
#define FX_CLASS_FS     0x100
#define FX_CLASS_MM     0x200
#define FX_CLASS_PROC   0x300
#define FX_CLASS_IPC    0x400
#define FX_CLASS_NET    0x500
#define FX_ipv6_test     (FX_CLASS_NET + 0x30)
#define FX_http_get      (FX_CLASS_NET + 0x40)
#define FX_netfilter     (FX_CLASS_NET + 0x41)
#define FX_CLASS_SYS    0x600
#define FX_CLASS_DEV    0x700
#define FX_tty_raw      (FX_CLASS_DEV + 0x01)
#define FX_fb_info      (FX_CLASS_DEV + 0x02)
#define FX_fb_blit      (FX_CLASS_DEV + 0x03)
#define FX_gfx_hold     (FX_CLASS_DEV + 0x04)
#define FX_input        (FX_CLASS_DEV + 0x05)
#define FX_audio_info   (FX_CLASS_DEV + 0x06)
#define FX_audio_play   (FX_CLASS_DEV + 0x07)
#define FX_audio_volume (FX_CLASS_DEV + 0x08)
#define FX_audio_submit (FX_CLASS_DEV + 0x09)
#define FX_audio_drain  (FX_CLASS_DEV + 0x0A)
#define FX_audio_flush  (FX_CLASS_DEV + 0x0B)

struct freax_audio_info {
    freax_u32 present;
    freax_u32 rate;
    freax_u64 played;
};

struct freax_input_event {
    freax_u32 type;
    freax_u32 seq;
    freax_s32 dx;
    freax_s32 dy;
    freax_s32 wheel;
    freax_u32 buttons;
    freax_u32 key;
    freax_u32 pad;
};

#define FX_INPUT_MOUSE 1
#define FX_INPUT_KEY    2
#define FX_INPUT_RAWKEY 3
#define FX_CLASS_VENDOR 0x800
#define FX_CLASS_DEBUG  0xF00

#define FX_read           (FX_CLASS_BASE + 0x01)
#define FX_write          (FX_CLASS_BASE + 0x02)
#define FX_open           (FX_CLASS_BASE + 0x03)
#define FX_close          (FX_CLASS_BASE + 0x04)
#define FX_seek           (FX_CLASS_BASE + 0x05)
#define FX_ioctl          (FX_CLASS_BASE + 0x06)
#define FX_poll           (FX_CLASS_BASE + 0x07)
#define FX_dup            (FX_CLASS_BASE + 0x08)
#define FX_dup2           (FX_CLASS_BASE + 0x09)
#define FX_peek           (FX_CLASS_BASE + 0x0A)
#define FX_readv          (FX_CLASS_BASE + 0x0B)
#define FX_writev         (FX_CLASS_BASE + 0x0C)
#define FX_dup3           (FX_CLASS_BASE + 0x0D)
#define FX_pollfds        (FX_CLASS_BASE + 0x10)
#define FX_ppoll          (FX_CLASS_BASE + 0x11)
#define FX_select         (FX_CLASS_BASE + 0x12)
#define FX_pselect6       (FX_CLASS_BASE + 0x13)

#define FX_POLLIN         0x1
#define FX_POLLOUT        0x4
#define FX_POLLERR        0x8
#define FX_POLLHUP        0x10
#define FX_pread64        (FX_CLASS_BASE + 0x0E)
#define FX_pwrite64       (FX_CLASS_BASE + 0x0F)
#define FX_preadv         (FX_CLASS_BASE + 0x14)
#define FX_pwritev        (FX_CLASS_BASE + 0x15)
#define FX_fstat          (FX_CLASS_BASE + 0x16)

#define FX_stat           (FX_CLASS_FS + 0x01)
#define FX_unlink         (FX_CLASS_FS + 0x02)
#define FX_mkdir          (FX_CLASS_FS + 0x03)
#define FX_readdir        (FX_CLASS_FS + 0x04)
#define FX_chmod          (FX_CLASS_FS + 0x05)
#define FX_chdir          (FX_CLASS_FS + 0x06)
#define FX_getcwd         (FX_CLASS_FS + 0x07)
#define FX_chown          (FX_CLASS_FS + 0x08)
#define FX_mount          (FX_CLASS_FS + 0x09)
#define FX_umount         (FX_CLASS_FS + 0x0A)
#define FX_openat         (FX_CLASS_FS + 0x0B)
#define FX_fstatat        (FX_CLASS_FS + 0x0C)
#define FX_getdents64     (FX_CLASS_FS + 0x0D)
#define FX_fsync          (FX_CLASS_FS + 0x0E)
#define FX_fdatasync      (FX_CLASS_FS + 0x0F)
#define FX_rename         (FX_CLASS_FS + 0x10)
#define FX_renameat       (FX_CLASS_FS + 0x11)
#define FX_fsync_path     (FX_CLASS_FS + 0x12)
#define FX_rmdir          (FX_CLASS_FS + 0x13)
#define FX_access         (FX_CLASS_FS + 0x14)
#define FX_sync           (FX_CLASS_FS + 0x15)
#define FX_fchmod         (FX_CLASS_FS + 0x16)
#define FX_fchown         (FX_CLASS_FS + 0x17)
#define FX_unlinkat       (FX_CLASS_FS + 0x18)
#define FX_mkdirat        (FX_CLASS_FS + 0x19)
#define FX_fchmodat       (FX_CLASS_FS + 0x1A)
#define FX_fchownat       (FX_CLASS_FS + 0x1B)
#define FX_fallocate       (FX_CLASS_FS + 0x1C)
#define FX_sendfile        (FX_CLASS_FS + 0x1D)
#define FX_renameat2      (FX_CLASS_FS + 0x1E)
#define FX_syncfs         (FX_CLASS_FS + 0x1F)
#define FX_statfs         (FX_CLASS_FS + 0x20)
#define FX_fstatfs        (FX_CLASS_FS + 0x21)
#define FX_symlink        (FX_CLASS_FS + 0x22)
#define FX_readlink       (FX_CLASS_FS + 0x23)
#define FX_readlinkat     (FX_CLASS_FS + 0x24)
#define FX_link           (FX_CLASS_FS + 0x25)
#define FX_faccessat      (FX_CLASS_FS + 0x26)
#define FX_truncate       (FX_CLASS_FS + 0x27)
#define FX_linkat         (FX_CLASS_FS + 0x28)
#define FX_symlinkat      (FX_CLASS_FS + 0x29)
#define FX_fchdir         (FX_CLASS_FS + 0x2A)
#define FX_copy_file_range (FX_CLASS_FS + 0x2B)
#define FX_sync_file_range (FX_CLASS_FS + 0x2C)
#define FX_close_range    (FX_CLASS_FS + 0x2D)
#define FX_utimensat      (FX_CLASS_FS + 0x2E)
#define FX_futimens       (FX_CLASS_FS + 0x2F)
#define FX_overlay_mount  (FX_CLASS_FS + 0x30)
#define FX_fchmodat2     (FX_CLASS_FS + 0x31)

struct freax_utsname {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
    char domainname[65];
};

struct freax_timeval {
    freax_s64 sec;
    freax_s64 usec;
};

struct freax_iovec {
    freax_u64 base;
    freax_u64 len;
};

struct freax_netfilter_rule {
    freax_u32 action;
    freax_u32 proto;
    freax_u32 src;
    freax_u32 dst;
    freax_u32 src_mask;
    freax_u32 dst_mask;
};

#define FREAX_NF_ACCEPT 0
#define FREAX_NF_DROP   1
#define FREAX_NF_ANY    0

struct freax_rlimit {
    freax_u64 cur;
    freax_u64 max;
};

struct freax_fd_set {
    freax_u64 bits[16];
};

struct freax_itimerval {
    struct freax_timeval interval;
    struct freax_timeval value;
};

struct freax_statfs {
    freax_u32 type;
    freax_u32 bsize;
    freax_u64 blocks;
    freax_u64 bfree;
    freax_u64 bavail;
    freax_u64 files;
    freax_u64 ffree;
    freax_u32 namelen;
    freax_u32 frsize;
    freax_u64 fsid;
};

struct freax_pollfd {
    freax_s32 fd;
    freax_s32 events;
    freax_s32 revents;
};

struct freax_msghdr {
    freax_u64 name;
    freax_u32 namelen;
    freax_u32 pad;
    freax_u64 iov;
    freax_u64 iovlen;
    freax_u64 control;
    freax_u64 controllen;
    freax_u32 flags;
    freax_u32 pad2;
};

struct freax_tms {
    freax_s64 utime;
    freax_s64 stime;
    freax_s64 cutime;
    freax_s64 cstime;
};

struct freax_rusage {
    freax_s64 utime_sec;
    freax_s64 utime_usec;
    freax_s64 stime_sec;
    freax_s64 stime_usec;
    freax_s64 maxrss;
    freax_s64 minflt;
    freax_s64 majflt;
    freax_s64 nswap;
    freax_s64 inblock;
    freax_s64 oublock;
    freax_s64 msgsnd;
    freax_s64 msgrcv;
    freax_s64 nsignals;
    freax_s64 nvcsw;
    freax_s64 nivcsw;
};

#define FX_R_OK 4
#define FX_W_OK 2
#define FX_X_OK 1
#define FX_F_OK 0

#define FX_AT_FDCWD       (-100)
#define FX_O_NOFOLLOW 0x20000

#define FX_brk            (FX_CLASS_MM + 0x01)
#define FX_map            (FX_CLASS_MM + 0x02)
#define FX_unmap          (FX_CLASS_MM + 0x03)
#define FX_protect        (FX_CLASS_MM + 0x04)
#define FX_mmap_file      (FX_CLASS_MM + 0x05)
#define FX_msync          (FX_CLASS_MM + 0x06)
#define FX_mremap         (FX_CLASS_MM + 0x07)
#define FX_madvise        (FX_CLASS_MM + 0x08)
#define FX_mincore        (FX_CLASS_MM + 0x09)
#define FX_posix_fadvise  (FX_CLASS_MM + 0x0A)

#define FX_exit           (FX_CLASS_PROC + 0x01)
#define FX_fork           (FX_CLASS_PROC + 0x02)
#define FX_exec           (FX_CLASS_PROC + 0x03)
#define FX_wait           (FX_CLASS_PROC + 0x04)
#define FX_getpid         (FX_CLASS_PROC + 0x05)
#define FX_getppid        (FX_CLASS_PROC + 0x06)
#define FX_signal         (FX_CLASS_PROC + 0x07)
#define FX_yield          (FX_CLASS_PROC + 0x08)
#define FX_sleep          (FX_CLASS_PROC + 0x09)
#define FX_gettid         (FX_CLASS_PROC + 0x0A)
#define FX_set_tls        (FX_CLASS_PROC + 0x0B)
#define FX_getuid         (FX_CLASS_PROC + 0x0C)
#define FX_getgid         (FX_CLASS_PROC + 0x0D)
#define FX_setuid         (FX_CLASS_PROC + 0x0E)
#define FX_setgid         (FX_CLASS_PROC + 0x0F)
#define FX_audit          (FX_CLASS_PROC + 0x10)
#define FX_unshare        (FX_CLASS_PROC + 0x12)
#define FX_restrict       (FX_CLASS_PROC + 0x13)
#define FX_capget         (FX_CLASS_PROC + 0x14)
#define FX_capdrop        (FX_CLASS_PROC + 0x15)
#define FX_clone          (FX_CLASS_PROC + 0x16)
#define FX_futex          (FX_CLASS_PROC + 0x17)
#define FX_set_robust_list (FX_CLASS_PROC + 0x18)
#define FX_setpgid        (FX_CLASS_PROC + 0x19)
#define FX_getpgid        (FX_CLASS_PROC + 0x1A)
#define FX_setsid         (FX_CLASS_PROC + 0x1B)
#define FX_getsid         (FX_CLASS_PROC + 0x1C)
#define FX_waitid         (FX_CLASS_PROC + 0x1D)
#define FX_rt_sigaction   (FX_CLASS_PROC + 0x1E)
#define FX_rt_sigprocmask (FX_CLASS_PROC + 0x1F)
#define FX_rt_sigreturn   (FX_CLASS_PROC + 0x20)
#define FX_sigaltstack    (FX_CLASS_PROC + 0x21)
#define FX_tcgetpgrp      (FX_CLASS_PROC + 0x22)
#define FX_tcsetpgrp      (FX_CLASS_PROC + 0x23)
#define FX_nanosleep      (FX_CLASS_PROC + 0x24)
#define FX_getrlimit      (FX_CLASS_PROC + 0x25)
#define FX_setrlimit      (FX_CLASS_PROC + 0x26)
#define FX_prctl          (FX_CLASS_PROC + 0x27)
#define FX_getrusage      (FX_CLASS_PROC + 0x28)
#define FX_sigpending     (FX_CLASS_PROC + 0x29)
#define FX_clock_getres   (FX_CLASS_PROC + 0x2A)
#define FX_clock_nanosleep (FX_CLASS_PROC + 0x2B)
#define FX_tgkill         (FX_CLASS_PROC + 0x2C)
#define FX_getresuid      (FX_CLASS_PROC + 0x2D)
#define FX_getresgid      (FX_CLASS_PROC + 0x2E)
#define FX_tkill          (FX_CLASS_PROC + 0x2F)
#define FX_pause          (FX_CLASS_PROC + 0x30)
#define FX_sigsuspend     (FX_CLASS_PROC + 0x31)
#define FX_setresuid      (FX_CLASS_PROC + 0x32)
#define FX_setresgid      (FX_CLASS_PROC + 0x33)
#define FX_times          (FX_CLASS_PROC + 0x34)
#define FX_getcpu         (FX_CLASS_PROC + 0x35)
#define FX_set_tid_address (FX_CLASS_PROC + 0x36)
#define FX_arch_prctl     (FX_CLASS_PROC + 0x37)
#define FX_prlimit64      (FX_CLASS_PROC + 0x38)
#define FX_setreuid       (FX_CLASS_PROC + 0x39)
#define FX_setregid       (FX_CLASS_PROC + 0x3A)
#define FX_personality    (FX_CLASS_PROC + 0x3B)
#define FX_seccomp        (FX_CLASS_PROC + 0x40)
#define FX_exit_group     (FX_CLASS_PROC + 0x41)
#define FX_mlock          (FX_CLASS_PROC + 0x42)
#define FX_munlock        (FX_CLASS_PROC + 0x43)
#define FX_mlockall       (FX_CLASS_PROC + 0x44)
#define FX_munlockall     (FX_CLASS_PROC + 0x45)
#define FX_sigqueue       (FX_CLASS_PROC + 0x46)
#define FX_sigtimedwait   (FX_CLASS_PROC + 0x47)
#define FX_rt_sigqueueinfo (FX_CLASS_PROC + 0x48)
#define FX_sched_getaffinity (FX_CLASS_PROC + 0x49)
#define FX_membarrier    (FX_CLASS_PROC + 0x4E)
#define FX_sched_rr_get_interval (FX_CLASS_PROC + 0x4F)
#define FX_getgroups      (FX_CLASS_PROC + 0x4A)
#define FX_setgroups      (FX_CLASS_PROC + 0x4B)
#define FX_sched_setaffinity (FX_CLASS_PROC + 0x4C)
#define FX_geteuid        (FX_CLASS_PROC + 0x50)
#define FX_getegid        (FX_CLASS_PROC + 0x51)
#define FX_sched_setscheduler (FX_CLASS_PROC + 0x52)
#define FX_sched_getscheduler (FX_CLASS_PROC + 0x53)
#define FX_sched_getparam (FX_CLASS_PROC + 0x54)
#define FX_setpriority    (FX_CLASS_PROC + 0x55)
#define FX_getpriority    (FX_CLASS_PROC + 0x56)

#define FX_SCHED_OTHER 0
#define FX_SCHED_FIFO  1
#define FX_SCHED_RR    2
#define FX_SCHED_BATCH 3
#define FX_SCHED_IDLE  5
#define FX_PRIO_PROCESS 0
#define FX_PRIO_PGRP    1
#define FX_PRIO_USER    2

struct freax_sched_param {
    freax_s32 sched_priority;
    freax_s32 pad;
};

#define FX_MCL_CURRENT    1
#define FX_MCL_FUTURE     2
#define FX_alarm          (FX_CLASS_PROC + 0x3C)
#define FX_setitimer      (FX_CLASS_PROC + 0x3D)
#define FX_getitimer      (FX_CLASS_PROC + 0x3E)

#define FX_ITIMER_REAL    0

#define FX_PER_LINUX      0
#define FX_PER_LINUX32    8
#define FX_PERSONALITY_MASK 0xff

#define FX_ARCH_SET_FS    0x1002
#define FX_ARCH_GET_FS    0x1003

#define FX_TIMER_ABSTIME  1
#define FX_IOV_MAX        16

#define FX_RLIMIT_NPROC   6
#define FX_RLIMIT_NOFILE  7
#define FX_RLIMIT_AS      9
#define FX_RLIMIT_INFINITY 0xffffffffffffffffull
#define FX_PR_SET_NAME    15
#define FX_PR_GET_NAME    16

#define FREAX_CAP_SYS_MODULE (1ull << 0)

#define FX_CLONE_NEWPID   1
#define FX_CLONE_NEWNS    2
#define FX_CLONE_VM       0x100
#define FX_CLONE_SETTLS   0x200
#define FX_CLONE_THREAD   0x400
#define FX_CLONE_FILES    0x800
#define FX_CLONE_CHILD_CLEARTID 0x1000
#define FX_CLONE_CHILD_SETTID   0x2000
#define FX_CLONE_PARENT_SETTID  0x4000
#define FX_CLONE_VFORK          0x8000
#define FX_FUTEX_WAIT     0
#define FX_FUTEX_WAKE     1
#define FX_FUTEX_REQUEUE  2
#define FX_FUTEX_WAIT_TIMEOUT 3
#define FX_FUTEX_OWNER_DIED 0x40000000u
#define FX_FUTEX_PRIVATE 0x80u
#define FX_cgroup         (FX_CLASS_PROC + 0x11)

#define FX_pipe           (FX_CLASS_IPC + 0x01)
#define FX_shutdown       (FX_CLASS_IPC + 0x02)
#define FX_reboot         (FX_CLASS_IPC + 0x03)
#define FX_unix_socket    (FX_CLASS_IPC + 0x10)
#define FX_unix_socketpair (FX_CLASS_IPC + 0x11)
#define FX_unix_bind      (FX_CLASS_IPC + 0x12)
#define FX_unix_connect   (FX_CLASS_IPC + 0x13)
#define FX_unix_listen    (FX_CLASS_IPC + 0x14)
#define FX_unix_accept    (FX_CLASS_IPC + 0x15)
#define FX_unix_send      (FX_CLASS_IPC + 0x16)
#define FX_unix_recv      (FX_CLASS_IPC + 0x17)
#define FX_unix_unlink    (FX_CLASS_IPC + 0x18)
#define FX_eventfd        (FX_CLASS_IPC + 0x19)
#define FX_timerfd_create (FX_CLASS_IPC + 0x1A)
#define FX_timerfd_settime (FX_CLASS_IPC + 0x1B)
#define FX_signalfd       (FX_CLASS_IPC + 0x1C)
#define FX_shm_open       (FX_CLASS_IPC + 0x1D)
#define FX_ftruncate      (FX_CLASS_IPC + 0x1E)
#define FX_shm_unlink     (FX_CLASS_IPC + 0x1F)
#define FX_sem_open       (FX_CLASS_IPC + 0x20)
#define FX_sem_wait       (FX_CLASS_IPC + 0x21)
#define FX_sem_trywait    (FX_CLASS_IPC + 0x22)
#define FX_sem_post       (FX_CLASS_IPC + 0x23)
#define FX_sem_unlink     (FX_CLASS_IPC + 0x24)
#define FX_fcntl          (FX_CLASS_IPC + 0x25)
#define FX_pipe2          (FX_CLASS_IPC + 0x26)
#define FX_eventfd2       (FX_CLASS_IPC + 0x27)
#define FX_timerfd_gettime (FX_CLASS_IPC + 0x28)
#define FX_signalfd4      (FX_CLASS_IPC + 0x29)
#define FX_shm_attach     (FX_CLASS_IPC + 0x2A)

#define FX_AF_UNIX        1
#define FX_IPC_UNIX       1
#define FX_IPC_EVENTFD    2
#define FX_IPC_TIMERFD    3
#define FX_IPC_SIGNALFD   4
#define FX_EFD_NONBLOCK   0x1
#define FX_EFD_SEMAPHORE  0x2
#define FX_TFD_NONBLOCK   0x1
#define FX_SFD_NONBLOCK   0x1
#define FX_O_NONBLOCK     0x800
#define FX_SOCKETPAIR_FDS 2
#define FX_F_GETFL        3
#define FX_F_SETFL        4
#define FX_SHM_CREAT      0x1
#define FX_SHM_EXCL       0x2
#define FX_SHM_PATH_MAX   96
#define FX_UNIX_PATH_MAX  108
#define FX_EAGAIN         11
#define FX_EINTR          4
#define FX_EADDRINUSE     98
#define FX_ECONNREFUSED   111
#define FX_ENOTCONN       107

#define FX_WNOHANG        1
#define FX_SIGHUP         1
#define FX_SIGINT         2
#define FX_SIGKILL        9
#define FX_SIGTERM        15
#define FX_SIGCHLD        17
#define FX_SIGBUS         7
#define FX_SIGPIPE        13
#define FX_SIGUSR1        10
#define FX_SIGUSR2        12
#define FX_SIGTTIN        21
#define FX_SIGTTOU        22

#define FX_socket         (FX_CLASS_NET + 0x01)
#define FX_bind           (FX_CLASS_NET + 0x02)
#define FX_connect        (FX_CLASS_NET + 0x03)
#define FX_listen         (FX_CLASS_NET + 0x04)
#define FX_accept         (FX_CLASS_NET + 0x05)
#define FX_send           (FX_CLASS_NET + 0x06)
#define FX_recv           (FX_CLASS_NET + 0x07)
#define FX_sendto         (FX_CLASS_NET + 0x08)
#define FX_recvfrom       (FX_CLASS_NET + 0x09)
#define FX_netinfo        (FX_CLASS_NET + 0x0A)
#define FX_ping           (FX_CLASS_NET + 0x0B)
#define FX_filter         (FX_CLASS_NET + 0x0C)
#define FX_epoll_create   (FX_CLASS_NET + 0x0D)
#define FX_epoll_ctl      (FX_CLASS_NET + 0x0E)
#define FX_epoll_wait     (FX_CLASS_NET + 0x0F)
#define FX_getsockname    (FX_CLASS_NET + 0x10)
#define FX_getpeername    (FX_CLASS_NET + 0x11)
#define FX_setsockopt     (FX_CLASS_NET + 0x12)
#define FX_getsockopt     (FX_CLASS_NET + 0x13)
#define FX_sendmsg        (FX_CLASS_NET + 0x14)
#define FX_recvmsg        (FX_CLASS_NET + 0x15)
#define FX_accept4        (FX_CLASS_NET + 0x16)
#define FX_socket_shutdown (FX_CLASS_NET + 0x17)

#define FX_SHUT_RD        0
#define FX_SHUT_WR        1
#define FX_SHUT_RDWR      2

#define FX_SOL_SOCKET     1
#define FX_SO_TYPE        3
#define FX_SO_ERROR       4
#define FX_SO_RCVTIMEO    20
#define FX_SO_SNDTIMEO    21

#define FX_sysinfo        (FX_CLASS_SYS + 0x01)
#define FX_clock          (FX_CLASS_SYS + 0x02)
#define FX_random         (FX_CLASS_SYS + 0x03)
#define FX_console_gen    (FX_CLASS_SYS + 0x04)
#define FX_init_module    (FX_CLASS_SYS + 0x05)
#define FX_delete_module  (FX_CLASS_SYS + 0x06)
#define FX_clear          (FX_CLASS_SYS + 0x07)
#define FX_uname          (FX_CLASS_SYS + 0x08)
#define FX_gettimeofday   (FX_CLASS_SYS + 0x09)
#define FX_finit_module   (FX_CLASS_SYS + 0x0A)
#define FX_memfd_create   (FX_CLASS_SYS + 0x0B)
#define FX_getrandom      (FX_CLASS_SYS + 0x0C)
#define FX_getentropy     (FX_CLASS_SYS + 0x0D)
#define FX_sethostname    (FX_CLASS_SYS + 0x0E)
#define FX_gethostname    (FX_CLASS_SYS + 0x0F)
#define FX_clock_settime  (FX_CLASS_SYS + 0x10)

#define FX_MFD_CLOEXEC    0x1
#define FX_GRND_NONBLOCK  0x1
#define FX_FADV_NORMAL    0
#define FX_FADV_RANDOM    1
#define FX_FADV_SEQUENTIAL 2
#define FX_FADV_WILLNEED  3
#define FX_FADV_DONTNEED  4
#define FX_FADV_NOREUSE   5
#define FX_SYNC_FILE_RANGE_WAIT_BEFORE 0x1
#define FX_SYNC_FILE_RANGE_WRITE       0x2
#define FX_SYNC_FILE_RANGE_WAIT_AFTER  0x4
#define FX_UTIME_NOW     0x3fffffffu
#define FX_UTIME_OMIT    0x3ffffffeu
#define FX_AT_SYMLINK_NOFOLLOW 0x100

#define FX_debug          (FX_CLASS_DEBUG + 0x01)

#define FREAX_SYS_READ        FX_read
#define FREAX_SYS_WRITE       FX_write
#define FREAX_SYS_EXIT        FX_exit
#define FREAX_SYS_GETPID      FX_getpid
#define FREAX_SYS_GETTID      FX_gettid
#define FREAX_SYS_GETPPID     FX_getppid
#define FREAX_SYS_YIELD       FX_yield
#define FREAX_SYS_BRK         FX_brk
#define FREAX_SYS_MMAP        FX_map
#define FREAX_SYS_MUNMAP      FX_unmap
#define FREAX_SYS_MPROTECT    FX_protect
#define FREAX_SYS_FORK        FX_fork
#define FREAX_SYS_CLONE       FX_clone
#define FREAX_SYS_FUTEX       FX_futex
#define FREAX_SYS_SET_ROBUST_LIST FX_set_robust_list
#define FREAX_SYS_SETPGID     FX_setpgid
#define FREAX_SYS_GETPGID     FX_getpgid
#define FREAX_SYS_SETSID      FX_setsid
#define FREAX_SYS_GETSID      FX_getsid
#define FREAX_SYS_WAITID      FX_waitid
#define FREAX_SYS_RT_SIGACTION FX_rt_sigaction
#define FREAX_SYS_RT_SIGPROCMASK FX_rt_sigprocmask
#define FREAX_SYS_RT_SIGRETURN FX_rt_sigreturn
#define FREAX_SYS_SIGALTSTACK FX_sigaltstack
#define FREAX_SYS_TCGETPGRP   FX_tcgetpgrp
#define FREAX_SYS_TCSETPGRP   FX_tcsetpgrp
#define FREAX_SYS_EXECVE      FX_exec
#define FREAX_SYS_WAIT4       FX_wait
#define FREAX_SYS_KILL        FX_signal
#define FREAX_SYS_SYSINFO     FX_sysinfo
#define FREAX_SYS_SET_TLS     FX_set_tls
#define FREAX_SYS_RANDOM      FX_random
#define FREAX_SYS_CLOCK       FX_clock
#define FREAX_SYS_SLEEP       FX_sleep
#define FREAX_SYS_UNIX_SOCKET FX_unix_socket
#define FREAX_SYS_UNIX_SOCKETPAIR FX_unix_socketpair
#define FREAX_SYS_UNIX_BIND   FX_unix_bind
#define FREAX_SYS_UNIX_CONNECT FX_unix_connect
#define FREAX_SYS_UNIX_LISTEN FX_unix_listen
#define FREAX_SYS_UNIX_ACCEPT FX_unix_accept
#define FREAX_SYS_UNIX_SEND   FX_unix_send
#define FREAX_SYS_UNIX_RECV   FX_unix_recv
#define FREAX_SYS_UNIX_UNLINK FX_unix_unlink
#define FREAX_SYS_EVENTFD     FX_eventfd
#define FREAX_SYS_TIMERFD_CREATE FX_timerfd_create
#define FREAX_SYS_TIMERFD_SETTIME FX_timerfd_settime
#define FREAX_SYS_SIGNALFD    FX_signalfd
#define FREAX_SYS_SHM_OPEN    FX_shm_open
#define FREAX_SYS_FTRUNCATE   FX_ftruncate
#define FREAX_SYS_SHM_UNLINK  FX_shm_unlink
#define FREAX_SYS_SEM_OPEN    FX_sem_open
#define FREAX_SYS_SEM_WAIT    FX_sem_wait
#define FREAX_SYS_SEM_TRYWAIT FX_sem_trywait
#define FREAX_SYS_SEM_POST    FX_sem_post
#define FREAX_SYS_SEM_UNLINK  FX_sem_unlink
#define FREAX_SYS_FCNTL       FX_fcntl

#define FREAX_SIGKILL  9
#define FREAX_SIGSEGV  11
#define FREAX_SIGCHLD  17

#define FREAX_PROT_NONE  0x0ull
#define FREAX_PROT_READ  0x1ull
#define FREAX_PROT_WRITE 0x2ull
#define FREAX_PROT_EXEC  0x4ull

#define FREAX_MAP_SHARED    0x01ull
#define FREAX_MAP_PRIVATE   0x02ull
#define FREAX_MAP_ANONYMOUS 0x20ull
#define FREAX_MAP_FIXED     0x10ull

#define FX_TIOCSCTTY 0x540E
#define FX_TIOCGPGRP 0x540F
#define FX_TIOCSPGRP 0x5410
#define FX_TIOCGWINSZ 0x5413

struct freax_winsize {
    unsigned short ws_row;
    unsigned short ws_col;
    unsigned short ws_xpixel;
    unsigned short ws_ypixel;
};

#define FREAX_MADV_DONTNEED 4

#define FREAX_CLOCK_MONOTONIC 0
#define FREAX_CLOCK_REALTIME  1

struct freax_timespec {
    freax_s64 sec;
    freax_s64 nsec;
};

struct freax_robust_list {
    freax_u64 next;
    freax_s64 futex_offset;
};

#define FX_P_ALL   0
#define FX_P_PID   1
#define FX_P_PGID  2
#define FX_WEXITED 4
#define FX_WSTOPPED 2
#define FX_WCONTINUED 8

#define FX_SIG_BLOCK   0
#define FX_SIG_UNBLOCK 1
#define FX_SIG_SETMASK 2
#define FX_SA_ONSTACK  1
#define FX_SS_ONSTACK  1
#define FX_SS_DISABLE  2

struct freax_sigaction {
    freax_u64 handler;
    freax_u64 restorer;
    freax_u64 mask;
    freax_u64 flags;
};

struct freax_stack {
    freax_u64 sp;
    freax_u64 size;
    freax_s32 flags;
    freax_s32 pad;
};

struct freax_siginfo {
    freax_s32 signo;
    freax_s32 errno_value;
    freax_s32 code;
    freax_s32 pid;
    freax_u32 uid;
    freax_u32 status;
};

struct freax_sysinfo {
    freax_u32 abi_major;
    freax_u32 abi_minor;
    freax_u32 cpu_count;
    freax_u32 page_size;
    freax_u64 mem_total;
    freax_u64 mem_free;
    freax_u64 uptime_ns;
    char      name[16];
    char      version[16];
    char      arch[16];
    char      author[32];
};

#define FREAX_SOCK_STREAM 1
#define FREAX_SOCK_DGRAM  2
#define FREAX_SOCKET_BASE 0x1000u

struct freax_sockaddr {
    freax_u32 addr;
    freax_u16 port;
    freax_u16 pad;
};

struct freax_sockaddr_un {
    freax_u16 family;
    freax_u16 pad;
    char path[FX_SHM_PATH_MAX + 8];
};

#define FREAX_EPOLLIN  0x001
#define FREAX_EPOLLOUT 0x004
#define FREAX_EPOLLERR 0x008
#define FREAX_EPOLLHUP 0x010
#define FREAX_EPOLL_ADD 1
#define FREAX_EPOLL_DEL 2
#define FREAX_EPOLL_MOD 3

struct freax_epoll_event {
    freax_u32 events;
    freax_u32 pad;
    freax_u64 data;
};

struct freax_netinfo {
    char      name[16];
    freax_u8  mac[6];
    freax_u16 mtu;
    freax_u32 ip;
    freax_u32 mask;
    freax_u32 gateway;
    freax_u64 rx_packets;
    freax_u64 tx_packets;
};

struct freax_fb_info {
    freax_u32 width;
    freax_u32 height;
    freax_u32 pitch;
    freax_u32 bpp;
};

struct freax_stat {
    freax_u64 size;
    freax_u32 type;
    freax_u32 mode;
    freax_u32 uid;
    freax_u32 gid;
    freax_u64 dev;
    freax_u64 ino;
    freax_u32 nlink;
    freax_u32 pad;
    freax_u64 atime;
    freax_u64 mtime;
    freax_u64 ctime;
};

struct freax_dirent64 {
    freax_u64 ino;
    freax_s64 off;
    freax_u16 reclen;
    freax_u8  type;
    freax_u8  pad[5];
    char      name[];
};

struct freax_http_args {
    freax_u64 host;
    freax_u64 path;
    freax_u64 out;
    freax_u64 cap;
    freax_u64 out_len;
    freax_u64 status;
    freax_u64 timeout_ms;
    freax_u64 port;
};

struct freax_map_args {
    freax_u64 addr;
    freax_u64 length;
    freax_u64 prot;
    freax_u64 flags;
};

FREAX_STATIC_ASSERT(sizeof(struct freax_timespec) == 16, "freax_timespec ABI size");
FREAX_STATIC_ASSERT(sizeof(struct freax_sysinfo) == 120, "freax_sysinfo ABI size");
FREAX_STATIC_ASSERT(sizeof(struct freax_stat) == 72, "freax_stat ABI size");
FREAX_STATIC_ASSERT(sizeof(struct freax_map_args) == 32, "freax_map_args ABI size");
FREAX_STATIC_ASSERT(sizeof(struct freax_http_args) == 64, "freax_http_args ABI size");
FREAX_STATIC_ASSERT(sizeof(struct freax_sockaddr) == 8, "freax_sockaddr ABI size");
FREAX_STATIC_ASSERT(sizeof(struct freax_sockaddr_un) == 108, "freax_sockaddr_un ABI size");
FREAX_STATIC_ASSERT(sizeof(struct freax_netinfo) == 56, "freax_netinfo ABI size");
FREAX_STATIC_ASSERT(sizeof(freax_u64) == 8, "freax_u64 ABI size");

#endif
