#ifndef FX_POSIX_SYS_TIME_H
#define FX_POSIX_SYS_TIME_H
#include "fxlibc.h"

struct timeval {
    long tv_sec;
    long tv_usec;
};

struct timezone {
    int tz_minuteswest;
    int tz_dsttime;
};

int gettimeofday(struct timeval *tv, void *tz);
int settimeofday(const struct timeval *tv, const void *tz);

#endif
