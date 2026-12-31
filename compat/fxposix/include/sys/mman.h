#ifndef FX_POSIX_SYS_MMAN_H
#define FX_POSIX_SYS_MMAN_H
#include "fxlibc.h"

#ifndef MAP_FAILED
#define MAP_FAILED ((void *)-1)
#endif
#ifndef MAP_FIXED
#define MAP_FIXED 0x10
#endif
#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS 0x20
#define MAP_ANON MAP_ANONYMOUS
#endif
#ifndef MAP_FILE
#define MAP_FILE 0
#define MAP_NORESERVE 0x4000
#endif
#ifndef MS_ASYNC
#define MS_ASYNC 1
#define MS_SYNC 4
#define MS_INVALIDATE 2
#endif
#ifndef MADV_NORMAL
#define MADV_NORMAL 0
#define MADV_RANDOM 1
#define MADV_SEQUENTIAL 2
#define MADV_WILLNEED 3
#define MADV_DONTNEED 4
#endif

void *mmap(void *addr, fx_size length, int prot, int flags, int fd, off_t offset);
int munmap(void *addr, fx_size length);
int mprotect(void *addr, fx_size length, int prot);
int msync(void *addr, fx_size length, int flags);
int madvise(void *addr, fx_size length, int advice);
int mlock(const void *addr, fx_size length);
int munlock(const void *addr, fx_size length);

#endif
