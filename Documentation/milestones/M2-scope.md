# M2 范围（内存映射、页缓存与 IPC）

M2 出口：以下 P0 全部通过，`tests/level_M2.sh` exit 0，且脚本生成 `tasks/M2-DONE`。

## A 文件映射

- mmap 文件后端、MAP_SHARED/MAP_PRIVATE、MAP_FIXED、MAP_ANONYMOUS、offset 页对齐。
- msync SYNC/ASYNC、mremap、madvise（至少 DONTNEED）、mincore。
- mmap 与 read/write 一致性；fork COW 与文件映射；truncate 失效处理。

## B 页缓存与回收

- 脏页跟踪、回写、回收、OOM。
- ext2 上 mmap + fsx。
- 内存记账与 `mm->max_pages` 上限仍生效。

## C IPC

- UNIX domain socket：stream/datagram、socketpair、bind/connect/listen/accept、poll/epoll。
- eventfd、timerfd、signalfd。
- POSIX shm（shm_open + mmap）、POSIX sem（sem_open/wait/post）。
- pipe/FIFO 的 O_NONBLOCK 与阻塞语义。

## D 用户态验收

- mmaptest、fsx、unixsocktest、eventfd/timerfd/signalfd、shmtest/semtest。
- 4 核 60 秒压力；fd/任务/内存无泄漏；100 次启动。

## E 门禁与文档

- `tests/level_M2.sh` 失败非零；仅全过时生成 `tasks/M2-DONE`。
- M2-DONE 含 gate、时间、快照 ID、证据路径、gate_sha256。
- `Documentation/milestones/M2-report.md` 逐项 PASS/FAIL/SKIP。
- FX ABI v2 JSON 更新。

## P1（延后但单列 issue）

SCM_RIGHTS、POSIX mq、memfd_create、MADV_FREE、swap、NUMA、
userfaultfd、ext4 读写与日志（M7）。

## 不属于 M2

libc 完善、应用移植、TCC/GCC、包管理（M3 及以后）；IPv6、netfilter（M7）。
