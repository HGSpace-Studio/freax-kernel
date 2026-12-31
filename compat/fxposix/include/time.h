#ifndef FX_POSIX_TIME_H
#define FX_POSIX_TIME_H
#include "fxlibc.h"
#include <sys/types.h>

#ifndef CLOCKS_PER_SEC
#define CLOCKS_PER_SEC 1000000
#endif

struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
};

struct tm *localtime(const time_t *t);
struct tm *gmtime(const time_t *t);
struct tm *localtime_r(const time_t *t, struct tm *out);
struct tm *gmtime_r(const time_t *t, struct tm *out);
time_t mktime(struct tm *tm);
time_t timegm(struct tm *tm);
fx_size strftime(char *buf, fx_size max, const char *fmt, const struct tm *tm);
double difftime(time_t a, time_t b);
clock_t clock(void);
int clock_getres(int clockid, struct timespec *res);
int nanosleep(const struct timespec *req, struct timespec *rem);
int clock_nanosleep(int clockid, int flags, const struct timespec *req,
                    struct timespec *rem);

#endif
