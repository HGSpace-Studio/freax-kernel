#ifndef FREAX_SYS_SELECT_H
#define FREAX_SYS_SELECT_H
#include <stddef.h>
typedef struct { unsigned long __bits[16]; } fd_set;
#define FD_ZERO(s) __builtin_memset((s),0,sizeof(*(s)))
#define FD_SET(fd,s) ((s)->__bits[(fd)/64] |= 1ul<<((fd)%64))
#define FD_CLR(fd,s) ((s)->__bits[(fd)/64] &= ~(1ul<<((fd)%64)))
#define FD_ISSET(fd,s) (((s)->__bits[(fd)/64] >> ((fd)%64)) & 1)
struct timeval;
int select(int nfds, fd_set *rd, fd_set *wr, fd_set *ex, struct timeval *tv);
#endif
