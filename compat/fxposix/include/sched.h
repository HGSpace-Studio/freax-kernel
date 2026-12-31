#ifndef FX_POSIX_SCHED_H
#define FX_POSIX_SCHED_H
#include "fxlibc.h"

struct sched_param {
    int sched_priority;
};

#define SCHED_OTHER 0
#define SCHED_FIFO  1
#define SCHED_RR    2
#define SCHED_BATCH 3
#define SCHED_IDLE  5
#define PRIO_PROCESS 0
#define PRIO_PGRP    1
#define PRIO_USER    2

int sched_setscheduler(pid_t pid, int policy, const struct sched_param *param);
int sched_getscheduler(pid_t pid);
int sched_getparam(pid_t pid, struct sched_param *param);
int sched_setparam(pid_t pid, const struct sched_param *param);
int sched_yield(void);
int sched_get_priority_max(int policy);
int sched_get_priority_min(int policy);
int setpriority(int which, int who, int prio);
int getpriority(int which, int who);
int nice(int inc);

#endif
