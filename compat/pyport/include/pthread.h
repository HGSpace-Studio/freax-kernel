#ifndef FREAX_PY_PTHREAD_H
#define FREAX_PY_PTHREAD_H
#include "fxthread.h"
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *t);
int pthread_mutex_timedlock(pthread_mutex_t *m, const struct timespec *t);

#endif
