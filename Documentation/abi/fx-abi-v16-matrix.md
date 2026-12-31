# FX ABI v16 call matrix

calls: 241, dispatch: 241, no-test-reference: 2, dispatch-mismatch: 0

| # | class | call | dispatch | test/source reference |
|---|---|---|---|---|
| 1 | BASE | `FX_read` | yes | usr/cat.c, usr/argtest.c, usr/wc.c +40 |
| 2 | BASE | `FX_write` | yes | usr/argtest.c, usr/mv.c, usr/permtest.c +26 |
| 3 | BASE | `FX_open` | yes | usr/cat.c, usr/argtest.c, usr/wc.c +47 |
| 4 | BASE | `FX_close` | yes | usr/cat.c, usr/argtest.c, usr/nettest.c +60 |
| 5 | BASE | `FX_seek` | yes | usr/mmaptest.c, usr/fsh.c, usr/lib/fxlibc.c |
| 6 | BASE | `FX_ioctl` | yes | usr/fxmon.c, usr/jobtest.c, usr/resprobe.c +4 |
| 7 | BASE | `FX_poll` | yes | usr/ipctest.c, usr/snake.c, usr/desktop.c |
| 8 | BASE | `FX_dup` | yes | usr/posixabi.c, usr/lib/fxposix.c |
| 9 | BASE | `FX_dup2` | yes | usr/argtest.c, usr/policytest.c, usr/fsh.c +1 |
| 10 | BASE | `FX_peek` | yes | usr/fsh.c |
| 11 | BASE | `FX_readv` | yes | usr/posixabi2.c, usr/lib/fxposix.c |
| 12 | BASE | `FX_writev` | yes | usr/posixabi2.c, usr/lib/fxposix.c |
| 13 | BASE | `FX_dup3` | yes | usr/posixabi2.c, usr/lib/fxposix.c |
| 14 | BASE | `FX_pread64` | yes | usr/posixabi3.c, usr/posixabi4.c, usr/posixabi8.c +1 |
| 15 | BASE | `FX_pwrite64` | yes | usr/posixabi3.c, usr/lib/fxposix.c |
| 16 | BASE | `FX_pollfds` | yes | usr/posixabi5.c, usr/mc188.c, usr/lib/fxposix.c |
| 17 | BASE | `FX_ppoll` | yes | usr/posixabi5.c, usr/lib/fxposix.c |
| 18 | BASE | `FX_select` | yes | usr/posixabi7.c, usr/lib/fxposix.c |
| 19 | BASE | `FX_pselect6` | yes | usr/posixabi7.c, usr/lib/fxposix.c |
| 20 | BASE | `FX_preadv` | yes | usr/posixabi15.c, usr/lib/fxposix.c |
| 21 | BASE | `FX_pwritev` | yes | usr/posixabi15.c, usr/lib/fxposix.c |
| 22 | BASE | `FX_fstat` | yes | usr/posixabi16.c, usr/lib/fxlibc.c |
| 257 | FS | `FX_stat` | yes | usr/stat.c, usr/permtest.c, usr/mntnstest.c +12 |
| 258 | FS | `FX_unlink` | yes | usr/mv.c, usr/policytest.c, usr/fxedit.c +12 |
| 259 | FS | `FX_mkdir` | yes | usr/mkdir.c, usr/permtest.c, usr/policytest.c +3 |
| 260 | FS | `FX_readdir` | yes | usr/argtest.c, usr/fxtree.c, usr/ls.c +4 |
| 261 | FS | `FX_chmod` | yes | usr/chmod.c, usr/permtest.c, usr/policytest.c +1 |
| 262 | FS | `FX_chdir` | yes | usr/permtest.c, usr/posixabi14.c, usr/fsh.c +2 |
| 263 | FS | `FX_getcwd` | yes | usr/posixabi14.c, usr/fsh.c, usr/lib/fxlibc.c |
| 264 | FS | `FX_chown` | yes | usr/permtest.c, usr/policytest.c, usr/lib/fxposix.c |
| 265 | FS | `FX_mount` | yes | usr/mount.c, usr/mntnstest.c |
| 266 | FS | `FX_umount` | yes | usr/mount.c, usr/mntnstest.c |
| 267 | FS | `FX_openat` | yes | usr/abifs.c, usr/lib/fxposix.c |
| 268 | FS | `FX_fstatat` | yes | usr/abifs.c, usr/lib/fxposix.c |
| 269 | FS | `FX_getdents64` | yes | usr/abifs.c |
| 270 | FS | `FX_fsync` | yes | usr/iotest.c, usr/fxpkg.c, usr/desktop.c +3 |
| 271 | FS | `FX_fdatasync` | yes | usr/lib/fxlibc.c |
| 272 | FS | `FX_rename` | yes | usr/iotest.c, usr/desktop.c, usr/lib/fxlibc.c |
| 273 | FS | `FX_renameat` | yes | usr/posixabi13.c, usr/lib/fxposix.c |
| 274 | FS | `FX_fsync_path` | yes | usr/fxpkg.c |
| 275 | FS | `FX_rmdir` | yes | usr/posixabi4.c, usr/desktop.c, usr/lib/fxlibc.c |
| 276 | FS | `FX_access` | yes | usr/posixabi.c, usr/posixabi4.c, usr/posixabi5.c |
| 277 | FS | `FX_sync` | yes | usr/posixabi.c, usr/sync.c, usr/desktop.c |
| 278 | FS | `FX_fchmod` | yes | usr/posixabi2.c, usr/lib/fxposix.c |
| 279 | FS | `FX_fchown` | yes | usr/posixabi2.c, usr/lib/fxposix.c |
| 280 | FS | `FX_unlinkat` | yes | usr/posixabi4.c, usr/posixabi5.c, usr/posixabi6.c +3 |
| 281 | FS | `FX_mkdirat` | yes | usr/posixabi4.c, usr/lib/fxposix.c |
| 282 | FS | `FX_fchmodat` | yes | usr/posixabi4.c, usr/lib/fxposix.c |
| 283 | FS | `FX_fchownat` | yes | usr/posixabi4.c, usr/lib/fxposix.c |
| 284 | FS | `FX_fallocate` | yes | usr/posixabi4.c |
| 285 | FS | `FX_sendfile` | yes | usr/posixabi4.c |
| 286 | FS | `FX_renameat2` | yes | usr/posixabi5.c |
| 287 | FS | `FX_syncfs` | yes | usr/posixabi5.c |
| 288 | FS | `FX_statfs` | yes | usr/posixabi6.c, usr/df.c, usr/fxdiskmgr.c |
| 289 | FS | `FX_fstatfs` | yes | usr/posixabi6.c |
| 290 | FS | `FX_symlink` | yes | usr/posixabi9.c, usr/posixabi12.c, usr/ext2linktest.c +2 |
| 291 | FS | `FX_readlink` | yes | usr/posixabi9.c, usr/posixabi12.c, usr/ext2linktest.c +3 |
| 292 | FS | `FX_readlinkat` | yes | usr/posixabi9.c, usr/posixabi14.c, usr/lib/fxposix.c |
| 293 | FS | `FX_link` | yes | usr/posixabi9.c, usr/ext2linktest.c, usr/ln.c +1 |
| 294 | FS | `FX_faccessat` | yes | usr/posixabi14.c, usr/lib/fxposix.c |
| 295 | FS | `FX_truncate` | yes | usr/posixabi14.c, usr/lib/fxposix.c |
| 296 | FS | `FX_linkat` | yes | usr/posixabi14.c, usr/lib/fxposix.c |
| 297 | FS | `FX_symlinkat` | yes | usr/posixabi14.c, usr/lib/fxposix.c |
| 298 | FS | `FX_fchdir` | yes | usr/posixabi14.c, usr/lib/fxposix.c |
| 299 | FS | `FX_copy_file_range` | yes | usr/posixabi14.c |
| 300 | FS | `FX_sync_file_range` | yes | usr/posixabi14.c, usr/posixabi19.c |
| 301 | FS | `FX_close_range` | yes | usr/posixabi15.c, usr/lib/fxposix.c |
| 302 | FS | `FX_utimensat` | yes | usr/posixabi16.c, usr/lib/fxlibc.c |
| 303 | FS | `FX_futimens` | yes | usr/posixabi16.c, usr/lib/fxlibc.c |
| 304 | FS | `FX_overlay_mount` | yes | usr/overlay.c |
| 305 | FS | `FX_fchmodat2` | yes | usr/posixabi18.c, usr/lib/fxposix.c |
| 513 | MM | `FX_brk` | yes | usr/brktest.c |
| 514 | MM | `FX_map` | yes | usr/argtest.c, usr/memtest.c, usr/fxbench.c +8 |
| 515 | MM | `FX_unmap` | yes | usr/argtest.c, usr/mmaptest.c, usr/ipctest.c +5 |
| 516 | MM | `FX_protect` | yes | usr/argtest.c, usr/hello.c, usr/lib/fxlibc.c +1 |
| 517 | MM | `FX_mmap_file` | yes | usr/mmaptest.c, usr/ipctest.c, usr/lib/fxlibc.c |
| 518 | MM | `FX_msync` | yes | usr/mmaptest.c, usr/ipctest.c |
| 519 | MM | `FX_mremap` | yes | usr/mmaptest.c |
| 520 | MM | `FX_madvise` | yes | usr/mmaptest.c |
| 521 | MM | `FX_mincore` | yes | usr/mmaptest.c |
| 522 | MM | `FX_posix_fadvise` | yes | usr/posixabi14.c |
| 769 | PROC | `FX_exit` | yes | usr/restrictest.c, usr/threadtest.c, usr/proctest.c +5 |
| 770 | PROC | `FX_fork` | yes | usr/argtest.c, usr/permtest.c, usr/restrictest.c +14 |
| 771 | PROC | `FX_exec` | yes | usr/permtest.c, usr/restrictest.c, usr/captest.c +2 |
| 772 | PROC | `FX_wait` | yes | usr/argtest.c, usr/permtest.c, usr/restrictest.c +17 |
| 773 | PROC | `FX_getpid` | yes | usr/restrictest.c, usr/policytest.c, usr/pidnsstress.c +13 |
| 774 | PROC | `FX_getppid` | yes | usr/policytest.c, usr/pidnsstress.c, usr/pidnstest.c +1 |
| 775 | PROC | `FX_signal` | yes | usr/policytest.c, usr/pidnsstress.c, usr/pidnstest.c +5 |
| 776 | PROC | `FX_yield` | yes | usr/pidnsstress.c, usr/fputest.c, usr/fxedit.c +11 |
| 777 | PROC | `FX_sleep` | yes | usr/modwx.c, usr/pidnsstress.c, usr/fxmon.c +5 |
| 778 | PROC | `FX_gettid` | yes | usr/posixabi2.c, usr/posixabi10.c, usr/posixabi11.c +2 |
| 779 | PROC | `FX_set_tls` | yes | usr/threadtest.c, usr/hello.c, usr/ldso/ldso.c |
| 780 | PROC | `FX_getuid` | yes | usr/captest.c, usr/fastfetch.c, usr/logname.c +3 |
| 781 | PROC | `FX_getgid` | yes | usr/fastfetch.c, usr/fsh.c, usr/posixabi20.c +1 |
| 782 | PROC | `FX_setuid` | yes | usr/permtest.c, usr/restrictest.c, usr/captest.c +3 |
| 783 | PROC | `FX_setgid` | yes | usr/fsh.c |
| 784 | PROC | `FX_audit` | yes | usr/policytest.c, usr/fsh.c |
| 785 | PROC | `FX_cgroup` | yes | usr/memtest.c, usr/cgrouptest.c, usr/fsh.c |
| 786 | PROC | `FX_unshare` | yes | usr/mntnstest.c, usr/pidnsstress.c, usr/pidnstest.c |
| 787 | PROC | `FX_restrict` | yes | usr/restrictest.c |
| 788 | PROC | `FX_capget` | yes | usr/captest.c |
| 789 | PROC | `FX_capdrop` | yes | usr/captest.c |
| 790 | PROC | `FX_clone` | yes | usr/threadtest.c, usr/pthreadtest.c, usr/lib/fxthread.c +1 |
| 791 | PROC | `FX_futex` | yes | usr/threadtest.c, usr/sigtest.c, usr/pthreadtest.c +2 |
| 792 | PROC | `FX_set_robust_list` | yes | usr/threadtest.c |
| 793 | PROC | `FX_setpgid` | yes | usr/proctest.c, usr/lib/fxposix.c |
| 794 | PROC | `FX_getpgid` | yes | usr/proctest.c, usr/lib/fxposix.c |
| 795 | PROC | `FX_setsid` | yes | usr/proctest.c, usr/lib/fxposix.c |
| 796 | PROC | `FX_getsid` | yes | usr/proctest.c, usr/lib/fxposix.c |
| 797 | PROC | `FX_waitid` | yes | usr/proctest.c |
| 798 | PROC | `FX_rt_sigaction` | yes | usr/sigtest.c, usr/lib/fxlibc.c, usr/lib/fxposix.c |
| 799 | PROC | `FX_rt_sigprocmask` | yes | usr/sigtest.c, usr/posixabi10.c, usr/posixabi11.c +1 |
| 800 | PROC | `FX_rt_sigreturn` | yes | usr/sigtest.c, usr/lib/fxlibc.c, usr/lib/fxposix.c |
| 801 | PROC | `FX_sigaltstack` | yes | usr/sigtest.c |
| 802 | PROC | `FX_tcgetpgrp` | yes | usr/jobtest.c |
| 803 | PROC | `FX_tcsetpgrp` | yes | usr/jobtest.c |
| 804 | PROC | `FX_nanosleep` | yes | usr/posixabi.c, usr/fx11d.c, usr/fxoffice.c +5 |
| 805 | PROC | `FX_getrlimit` | yes | usr/posixabi.c, usr/rlimittest.c |
| 806 | PROC | `FX_setrlimit` | yes | usr/posixabi.c, usr/rlimittest.c |
| 807 | PROC | `FX_prctl` | yes | usr/posixabi.c |
| 808 | PROC | `FX_getrusage` | yes | usr/posixabi.c |
| 809 | PROC | `FX_sigpending` | yes | usr/posixabi.c, usr/lib/fxposix.c |
| 810 | PROC | `FX_clock_getres` | yes | usr/posixabi2.c, usr/lib/fxposix.c |
| 811 | PROC | `FX_clock_nanosleep` | yes | usr/posixabi2.c, usr/lib/fxposix.c |
| 812 | PROC | `FX_tgkill` | yes | usr/posixabi2.c |
| 813 | PROC | `FX_getresuid` | yes | usr/posixabi2.c, usr/posixabi3.c, usr/posixabi4.c |
| 814 | PROC | `FX_getresgid` | yes | usr/posixabi2.c |
| 815 | PROC | `FX_tkill` | yes | usr/posixabi3.c |
| 816 | PROC | `FX_pause` | yes | usr/posixabi13.c, usr/lib/fxposix.c |
| 817 | PROC | `FX_sigsuspend` | yes | usr/posixabi3.c, usr/lib/fxposix.c |
| 818 | PROC | `FX_setresuid` | yes | usr/posixabi3.c |
| 819 | PROC | `FX_setresgid` | yes | usr/posixabi3.c |
| 820 | PROC | `FX_times` | yes | usr/posixabi3.c |
| 821 | PROC | `FX_getcpu` | yes | usr/posixabi3.c, usr/posixabi19.c |
| 822 | PROC | `FX_set_tid_address` | yes | usr/posixabi3.c |
| 823 | PROC | `FX_arch_prctl` | yes | usr/posixabi3.c |
| 824 | PROC | `FX_prlimit64` | yes | usr/posixabi4.c |
| 825 | PROC | `FX_setreuid` | yes | usr/posixabi4.c |
| 826 | PROC | `FX_setregid` | yes | usr/posixabi4.c |
| 827 | PROC | `FX_personality` | yes | usr/posixabi5.c |
| 828 | PROC | `FX_alarm` | yes | usr/posixabi7.c, usr/posixabi13.c, usr/lib/fxposix.c |
| 829 | PROC | `FX_setitimer` | yes | usr/posixabi7.c |
| 830 | PROC | `FX_getitimer` | yes | usr/posixabi7.c |
| 832 | PROC | `FX_seccomp` | yes | usr/posixabi8.c |
| 833 | PROC | `FX_exit_group` | yes | usr/posixabi8.c |
| 834 | PROC | `FX_mlock` | yes | usr/posixabi10.c |
| 835 | PROC | `FX_munlock` | yes | usr/posixabi10.c |
| 836 | PROC | `FX_mlockall` | yes | usr/posixabi10.c |
| 837 | PROC | `FX_munlockall` | yes | usr/posixabi10.c |
| 838 | PROC | `FX_sigqueue` | yes | usr/posixabi10.c |
| 839 | PROC | `FX_sigtimedwait` | yes | usr/posixabi10.c, usr/posixabi11.c |
| 840 | PROC | `FX_rt_sigqueueinfo` | yes | usr/posixabi11.c |
| 841 | PROC | `FX_sched_getaffinity` | yes | usr/posixabi14.c |
| 842 | PROC | `FX_getgroups` | yes | usr/posixabi16.c, usr/lib/fxlibc.c |
| 843 | PROC | `FX_setgroups` | yes | usr/posixabi16.c, usr/lib/fxlibc.c |
| 844 | PROC | `FX_sched_setaffinity` | yes | usr/posixabi18.c |
| 846 | PROC | `FX_membarrier` | yes | usr/posixabi19.c |
| 847 | PROC | `FX_sched_rr_get_interval` | yes | usr/posixabi19.c |
| 848 | PROC | `FX_geteuid` | yes | usr/posixabi20.c, usr/lib/fxposix.c |
| 849 | PROC | `FX_getegid` | yes | usr/posixabi20.c, usr/lib/fxposix.c |
| 1025 | IPC | `FX_pipe` | yes | usr/pidnstest.c, usr/ipctest.c, usr/fsh.c +2 |
| 1026 | IPC | `FX_shutdown` | yes | usr/fsh.c, usr/fxsettings.c, usr/desktop.c |
| 1027 | IPC | `FX_reboot` | yes | usr/fsh.c, usr/fxsettings.c, usr/desktop.c |
| 1040 | IPC | `FX_unix_socket` | yes | usr/ipctest.c, usr/fx11d.c, usr/fxoffice.c +4 |
| 1041 | IPC | `FX_unix_socketpair` | yes | usr/ipctest.c, usr/fx11demo.c |
| 1042 | IPC | `FX_unix_bind` | yes | usr/ipctest.c, usr/fx11d.c, usr/desktop.c |
| 1043 | IPC | `FX_unix_connect` | yes | usr/ipctest.c, usr/fxoffice.c, usr/fx11client.c +2 |
| 1044 | IPC | `FX_unix_listen` | yes | usr/ipctest.c, usr/fx11d.c, usr/desktop.c |
| 1045 | IPC | `FX_unix_accept` | yes | usr/ipctest.c, usr/fx11d.c, usr/desktop.c |
| 1046 | IPC | `FX_unix_send` | yes | usr/ipctest.c |
| 1047 | IPC | `FX_unix_recv` | yes | usr/ipctest.c |
| 1048 | IPC | `FX_unix_unlink` | yes | usr/ipctest.c |
| 1049 | IPC | `FX_eventfd` | yes | usr/ipctest.c |
| 1050 | IPC | `FX_timerfd_create` | yes | usr/ipctest.c, usr/posixabi5.c |
| 1051 | IPC | `FX_timerfd_settime` | yes | usr/ipctest.c, usr/posixabi5.c |
| 1052 | IPC | `FX_signalfd` | yes | usr/ipctest.c |
| 1053 | IPC | `FX_shm_open` | yes | usr/ipctest.c |
| 1054 | IPC | `FX_ftruncate` | yes | usr/ipctest.c, usr/truncate.c, usr/hello.c +1 |
| 1055 | IPC | `FX_shm_unlink` | yes | usr/ipctest.c |
| 1056 | IPC | `FX_sem_open` | yes | usr/ipctest.c |
| 1057 | IPC | `FX_sem_wait` | yes | usr/ipctest.c |
| 1058 | IPC | `FX_sem_trywait` | yes | usr/ipctest.c |
| 1059 | IPC | `FX_sem_post` | yes | usr/ipctest.c |
| 1060 | IPC | `FX_sem_unlink` | yes | usr/ipctest.c |
| 1061 | IPC | `FX_fcntl` | yes | usr/ipctest.c, usr/fx11d.c, usr/fxoffice.c +9 |
| 1062 | IPC | `FX_pipe2` | yes | usr/posixabi2.c, usr/posixabi4.c, usr/posixabi5.c +3 |
| 1063 | IPC | `FX_eventfd2` | yes | usr/posixabi5.c |
| 1064 | IPC | `FX_timerfd_gettime` | yes | usr/posixabi5.c |
| 1065 | IPC | `FX_signalfd4` | yes | usr/posixabi5.c |
| 1066 | IPC | `FX_shm_attach` | yes | NONE |
| 1281 | NET | `FX_socket` | yes | usr/nettest.c, usr/filtertest.c, usr/policytest.c +13 |
| 1282 | NET | `FX_bind` | yes | usr/filtertest.c, usr/policytest.c, usr/posixabi.c +3 |
| 1283 | NET | `FX_connect` | yes | usr/nettest.c, usr/tlsget.c, usr/mcping.c +5 |
| 1284 | NET | `FX_listen` | yes | usr/listentest.c, usr/posixabi13.c, usr/lib/fxposix.c |
| 1285 | NET | `FX_accept` | yes | usr/listentest.c, usr/posixabi13.c, usr/lib/fxposix.c |
| 1286 | NET | `FX_send` | yes | usr/nettest.c, usr/posixabi7.c, usr/listentest.c +6 |
| 1287 | NET | `FX_recv` | yes | usr/nettest.c, usr/filtertest.c, usr/listentest.c +6 |
| 1288 | NET | `FX_sendto` | yes | usr/nettest.c, usr/filtertest.c, usr/lib/dns_client.c +1 |
| 1289 | NET | `FX_recvfrom` | yes | usr/nettest.c, usr/lib/dns_client.c, usr/lib/fxposix.c |
| 1290 | NET | `FX_netinfo` | yes | usr/nettest.c, usr/fsh.c, usr/fxsettings.c +5 |
| 1291 | NET | `FX_ping` | yes | usr/ping.c, usr/nftest.c, usr/fsh.c +1 |
| 1292 | NET | `FX_filter` | yes | usr/filtertest.c |
| 1293 | NET | `FX_epoll_create` | yes | usr/posixabi13.c |
| 1294 | NET | `FX_epoll_ctl` | yes | usr/posixabi13.c |
| 1295 | NET | `FX_epoll_wait` | yes | usr/posixabi13.c |
| 1296 | NET | `FX_getsockname` | yes | usr/posixabi.c, usr/lib/fxposix.c |
| 1297 | NET | `FX_getpeername` | yes | usr/posixabi.c, usr/lib/fxposix.c |
| 1298 | NET | `FX_setsockopt` | yes | usr/posixabi3.c, usr/lib/dns_client.c, usr/lib/fxposix.c |
| 1299 | NET | `FX_getsockopt` | yes | usr/posixabi3.c, usr/lib/fxposix.c |
| 1300 | NET | `FX_sendmsg` | yes | usr/posixabi4.c |
| 1301 | NET | `FX_recvmsg` | yes | usr/posixabi4.c |
| 1302 | NET | `FX_accept4` | yes | usr/posixabi5.c |
| 1303 | NET | `FX_socket_shutdown` | yes | usr/posixabi7.c, usr/lib/fxposix.c |
| 1328 | NET | `FX_ipv6_test` | yes | usr/ipv6test.c |
| 1344 | NET | `FX_http_get` | yes | usr/wget.c, usr/fxpkg.c, usr/fxweather.c |
| 1345 | NET | `FX_netfilter` | yes | usr/nftest.c, usr/fxsecurity.c |
| 1537 | SYS | `FX_sysinfo` | yes | usr/fxmon.c, usr/fxlogo.c, usr/fastfetch.c +5 |
| 1538 | SYS | `FX_clock` | yes | usr/argtest.c, usr/cpuburn.c, usr/fxbench.c +5 |
| 1539 | SYS | `FX_random` | yes | usr/hello.c, usr/lib/tls_client.c, usr/lib/dns_client.c |
| 1540 | SYS | `FX_console_gen` | yes | NONE |
| 1541 | SYS | `FX_init_module` | yes | usr/insmod.c, usr/captest.c, usr/modtest.c +1 |
| 1542 | SYS | `FX_delete_module` | yes | usr/insmod.c, usr/captest.c, usr/modtest.c +1 |
| 1543 | SYS | `FX_clear` | yes | usr/clear.c, usr/fsh.c |
| 1544 | SYS | `FX_uname` | yes | usr/posixabi.c, usr/uname.c, usr/posixabi16.c +1 |
| 1545 | SYS | `FX_gettimeofday` | yes | usr/posixabi.c, usr/fxclock.c, usr/desktop.c +1 |
| 1546 | SYS | `FX_finit_module` | yes | usr/posixabi11.c |
| 1547 | SYS | `FX_memfd_create` | yes | usr/posixabi8.c |
| 1548 | SYS | `FX_getrandom` | yes | usr/posixabi14.c, usr/lib/fxposix.c |
| 1549 | SYS | `FX_getentropy` | yes | usr/posixabi14.c |
| 1550 | SYS | `FX_sethostname` | yes | usr/posixabi16.c, usr/hello.c, usr/lib/fxlibc.c |
| 1551 | SYS | `FX_gethostname` | yes | usr/posixabi16.c, usr/lib/fxlibc.c |
| 1552 | SYS | `FX_clock_settime` | yes | usr/posixabi16.c, usr/lib/fxlibc.c, usr/lib/fxposix.c |
| 1793 | DEV | `FX_tty_raw` | yes | usr/posixabi17.c, usr/fdpdemo.c, usr/lib/fxlibc.c |
| 1794 | DEV | `FX_fb_info` | yes | usr/frdemo.c, usr/fdpdemo.c, usr/mcclassic.c +3 |
| 1795 | DEV | `FX_fb_blit` | yes | usr/lib/fr2d.c |
| 1796 | DEV | `FX_gfx_hold` | yes | usr/fdpdemo.c, usr/mcclassic.c, usr/fx11d.c +2 |
| 1797 | DEV | `FX_input` | yes | usr/mcclassic.c, usr/fx11d.c, usr/fxoffice.c +1 |
| 1798 | DEV | `FX_audio_info` | yes | usr/fxaplay.c, usr/fxplayer.c, usr/desktop.c +2 |
| 1799 | DEV | `FX_audio_play` | yes | usr/fxaplay.c, usr/fxplayer.c, usr/desktop.c +1 |
| 1800 | DEV | `FX_audio_volume` | yes | usr/desktop.c |
| 3841 | DEBUG | `FX_debug` | yes | usr/posixabi.c |

## Calls without direct test reference

`FX_shm_attach`, `FX_console_gen`
