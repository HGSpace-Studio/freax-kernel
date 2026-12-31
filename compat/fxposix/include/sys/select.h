#ifndef FX_POSIX_SYS_SELECT_H
#define FX_POSIX_SYS_SELECT_H
#include "fxlibc.h"
#include <sys/time.h>

typedef struct {
    unsigned long bits[16];
} fd_set;

#define FD_SETSIZE 1024
#define FD_ZERO(set) __builtin_memset((set), 0, sizeof(fd_set))
#define FD_SET(fd, set) \
    ((set)->bits[(unsigned long)(fd) / 64ul] |= \
     1ul << ((unsigned long)(fd) % 64ul))
#define FD_CLR(fd, set) \
    ((set)->bits[(unsigned long)(fd) / 64ul] &= \
     ~(1ul << ((unsigned long)(fd) % 64ul)))
#define FD_ISSET(fd, set) \
    (((set)->bits[(unsigned long)(fd) / 64ul] >> \
      ((unsigned long)(fd) % 64ul)) & 1ul)

int select(int nfds, fd_set *readfds, fd_set *writefds,
           fd_set *exceptfds, struct timeval *timeout);
int pselect(int nfds, fd_set *readfds, fd_set *writefds,
            fd_set *exceptfds, const struct timespec *timeout,
            const sigset_t *sigmask);

#endif
