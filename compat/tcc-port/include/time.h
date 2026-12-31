#ifndef TCC_PORT_TIME_H
#define TCC_PORT_TIME_H
#include "fxlibc.h"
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
time_t mktime(struct tm *tm);
typedef int clockid_t;
struct tm *localtime_r(const time_t *t, struct tm *r);
struct tm *gmtime_r(const time_t *t, struct tm *r);
int clock_getres(int id, struct timespec *ts);
typedef long clock_t;
#define CLOCKS_PER_SEC 1000000
clock_t clock(void);
size_t strftime(char *buf, size_t max, const char *fmt, const struct tm *tm);
double difftime(time_t a, time_t b);
#endif
