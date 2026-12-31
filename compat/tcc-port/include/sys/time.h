#ifndef TCC_PORT_SYS_TIME_H
#define TCC_PORT_SYS_TIME_H
#include "fxlibc.h"
struct timeval {
    time_t tv_sec;
    long tv_usec;
};
int gettimeofday(struct timeval *tv, void *tz);
#endif
