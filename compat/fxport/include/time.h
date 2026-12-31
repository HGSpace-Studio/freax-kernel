#include "lib/fxlibc.h"
struct tm;
typedef long clock_t;
#define CLOCKS_PER_SEC 1000000
clock_t clock(void);
time_t time(time_t *);
struct tm *localtime(const time_t *);
