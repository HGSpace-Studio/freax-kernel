#ifndef FREAX_FXPOSIX_PTHREAD_H
#define FREAX_FXPOSIX_PTHREAD_H

/*
 * pthread.h for the Freax fxposix layer.
 *
 * The types below mirror usr/lib/fxthread.h (the implementation that is
 * linked into /data/fxposix.o as fxthread_* symbols).  Calls are mapped to
 * those fxthread_* entry points through macros, so source compiled by the
 * guest TCC produces direct references to the Freax ABI symbols with no
 * libc/libpthread dependency.
 *
 * Limitations (see usr/lib/fxthread.h and Documentation/
 * linux-src-packages.md): threads are FX clone + futex threads without
 * %fs-based TLS (__thread is unsupported), cancellation, atfork handlers,
 * robust/priority mutexes or cross-thread join (join must be called by the
 * creating thread).
 */

#include "fxlibc.h"

#ifndef FXLIB_FXTHREAD_H

typedef struct fxthread *pthread_t;
typedef unsigned int pthread_key_t;
typedef unsigned long pthread_id_t;

/* Attribute/object layouts must stay identical to usr/lib/fxthread.h. */
typedef struct {
    int detachstate;
    fx_size stacksize;
} pthread_attr_t;

typedef struct {
    int type;
} pthread_mutexattr_t;

typedef struct {
    int state;
    int owner;
    int depth;
    int type;
} pthread_mutex_t;

typedef struct {
    unsigned int seq;
} pthread_cond_t;

typedef struct {
    int clock;
} pthread_condattr_t;

typedef struct {
    unsigned int state;
} pthread_rwlock_t;

typedef struct {
    int kind;
} pthread_rwlockattr_t;

typedef struct {
    int state;
} pthread_spinlock_t;

typedef struct {
    unsigned long long seq;
    unsigned int total;
} pthread_barrier_t;

typedef struct {
    int count;
} pthread_barrierattr_t;

typedef struct {
    int state;
} pthread_once_t;

#endif /* !FXLIB_FXTHREAD_H */

#ifndef FXLIB_FXTHREAD_H

/* Values match FXTHREAD_* in usr/lib/fxthread.h. */
#define PTHREAD_CREATE_JOINABLE 0
#define PTHREAD_CREATE_DETACHED 1

#define PTHREAD_MUTEX_NORMAL 0
#define PTHREAD_MUTEX_RECURSIVE 1
#define PTHREAD_MUTEX_ERRORCHECK 2
#define PTHREAD_MUTEX_DEFAULT PTHREAD_MUTEX_NORMAL
#define PTHREAD_MUTEX_RECURSIVE_NP PTHREAD_MUTEX_RECURSIVE
#define PTHREAD_MUTEX_ERRORCHECK_NP PTHREAD_MUTEX_ERRORCHECK

#define PTHREAD_MUTEX_INITIALIZER { 0, 0, 0, 0 }
#define PTHREAD_COND_INITIALIZER { 0 }
#define PTHREAD_RWLOCK_INITIALIZER { 0 }
#define PTHREAD_ONCE_INIT { 0 }

#define PTHREAD_PROCESS_PRIVATE 0
#define PTHREAD_PROCESS_SHARED 1
#define PTHREAD_RWLOCK_PREFER_READER_NP 0
#define PTHREAD_RWLOCK_PREFER_WRITER_NP 1
#define PTHREAD_BARRIER_SERIAL_THREAD (-1)
#define PTHREAD_DESTRUCTOR_ITERATIONS 4
#define PTHREAD_KEYS_MAX 16
#define PTHREAD_STACK_MIN 16384

#endif /* !FXLIB_FXTHREAD_H */

/* Thread management. */
int fxthread_create(pthread_t *thread, const pthread_attr_t *attr,
                    void *(*start)(void *), void *arg);
int fxthread_join(pthread_t thread, void **retval);
int fxthread_detach(pthread_t thread);
pthread_t fxthread_self(void);
int fxthread_equal(pthread_t a, pthread_t b);
unsigned long fxthread_id(pthread_t thread);
void fxthread_exit(void *retval);
void fxthread_yield(void);

/* Thread attributes. */
int fxthread_attr_init(pthread_attr_t *attr);
int fxthread_attr_destroy(pthread_attr_t *attr);
int fxthread_attr_setdetachstate(pthread_attr_t *attr, int state);
int fxthread_attr_getdetachstate(const pthread_attr_t *attr, int *state);
int fxthread_attr_setstacksize(pthread_attr_t *attr, fx_size size);
int fxthread_attr_getstacksize(const pthread_attr_t *attr, fx_size *size);

/* Mutexes. */
int fxthread_mutexattr_init(pthread_mutexattr_t *attr);
int fxthread_mutexattr_destroy(pthread_mutexattr_t *attr);
int fxthread_mutexattr_settype(pthread_mutexattr_t *attr, int type);
int fxthread_mutexattr_gettype(const pthread_mutexattr_t *attr, int *type);
int fxthread_mutex_init(pthread_mutex_t *mutex, const pthread_mutexattr_t *attr);
int fxthread_mutex_destroy(pthread_mutex_t *mutex);
int fxthread_mutex_lock(pthread_mutex_t *mutex);
int fxthread_mutex_trylock(pthread_mutex_t *mutex);
int fxthread_mutex_unlock(pthread_mutex_t *mutex);

/* Condition variables. */
int fxthread_condattr_init(pthread_condattr_t *attr);
int fxthread_condattr_destroy(pthread_condattr_t *attr);
int fxthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr);
int fxthread_cond_destroy(pthread_cond_t *cond);
int fxthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex);
int fxthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
                            const struct timespec *abstime);
int fxthread_cond_signal(pthread_cond_t *cond);
int fxthread_cond_broadcast(pthread_cond_t *cond);

/* Reader/writer locks. */
int fxthread_rwlockattr_init(pthread_rwlockattr_t *attr);
int fxthread_rwlockattr_destroy(pthread_rwlockattr_t *attr);
int fxthread_rwlockattr_setkind(pthread_rwlockattr_t *attr, int kind);
int fxthread_rwlockattr_getkind(const pthread_rwlockattr_t *attr, int *kind);
int fxthread_rwlock_init(pthread_rwlock_t *lock, const pthread_rwlockattr_t *attr);
int fxthread_rwlock_destroy(pthread_rwlock_t *lock);
int fxthread_rwlock_rdlock(pthread_rwlock_t *lock);
int fxthread_rwlock_tryrdlock(pthread_rwlock_t *lock);
int fxthread_rwlock_wrlock(pthread_rwlock_t *lock);
int fxthread_rwlock_trywrlock(pthread_rwlock_t *lock);
int fxthread_rwlock_unlock(pthread_rwlock_t *lock);

/* Spin locks. */
int fxthread_spin_init(pthread_spinlock_t *lock);
int fxthread_spin_destroy(pthread_spinlock_t *lock);
int fxthread_spin_lock(pthread_spinlock_t *lock);
int fxthread_spin_trylock(pthread_spinlock_t *lock);
int fxthread_spin_unlock(pthread_spinlock_t *lock);

/* Barriers. */
int fxthread_barrierattr_init(pthread_barrierattr_t *attr);
int fxthread_barrierattr_destroy(pthread_barrierattr_t *attr);
int fxthread_barrier_init(pthread_barrier_t *barrier,
                          const pthread_barrierattr_t *attr, unsigned int count);
int fxthread_barrier_destroy(pthread_barrier_t *barrier);
int fxthread_barrier_wait(pthread_barrier_t *barrier);

/* One-time initialization. */
int fxthread_once(pthread_once_t *once, void (*init)(void));

/* Thread-specific data. */
int fxthread_key_create(pthread_key_t *key, void (*destructor)(void *));
int fxthread_key_delete(pthread_key_t key);
int fxthread_setspecific(pthread_key_t key, const void *value);
void *fxthread_getspecific(pthread_key_t key);

#define pthread_create fxthread_create
#define pthread_join fxthread_join
#define pthread_detach fxthread_detach
#define pthread_self fxthread_self
#define pthread_equal fxthread_equal
#define pthread_exit fxthread_exit
#define pthread_yield fxthread_yield
#define pthread_attr_init fxthread_attr_init
#define pthread_attr_destroy fxthread_attr_destroy
#define pthread_attr_setdetachstate fxthread_attr_setdetachstate
#define pthread_attr_getdetachstate fxthread_attr_getdetachstate
#define pthread_attr_setstacksize fxthread_attr_setstacksize
#define pthread_attr_getstacksize fxthread_attr_getstacksize
#define pthread_mutexattr_init fxthread_mutexattr_init
#define pthread_mutexattr_destroy fxthread_mutexattr_destroy
#define pthread_mutexattr_settype fxthread_mutexattr_settype
#define pthread_mutexattr_gettype fxthread_mutexattr_gettype
#define pthread_mutex_init fxthread_mutex_init
#define pthread_mutex_destroy fxthread_mutex_destroy
#define pthread_mutex_lock fxthread_mutex_lock
#define pthread_mutex_trylock fxthread_mutex_trylock
#define pthread_mutex_unlock fxthread_mutex_unlock
#define pthread_condattr_init fxthread_condattr_init
#define pthread_condattr_destroy fxthread_condattr_destroy
#define pthread_cond_init fxthread_cond_init
#define pthread_cond_destroy fxthread_cond_destroy
#define pthread_cond_wait fxthread_cond_wait
#define pthread_cond_timedwait fxthread_cond_timedwait
#define pthread_cond_signal fxthread_cond_signal
#define pthread_cond_broadcast fxthread_cond_broadcast
#define pthread_rwlockattr_init fxthread_rwlockattr_init
#define pthread_rwlockattr_destroy fxthread_rwlockattr_destroy
#define pthread_rwlockattr_setkind_np fxthread_rwlockattr_setkind
#define pthread_rwlockattr_getkind_np fxthread_rwlockattr_getkind
#define pthread_rwlock_init fxthread_rwlock_init
#define pthread_rwlock_destroy fxthread_rwlock_destroy
#define pthread_rwlock_rdlock fxthread_rwlock_rdlock
#define pthread_rwlock_tryrdlock fxthread_rwlock_tryrdlock
#define pthread_rwlock_wrlock fxthread_rwlock_wrlock
#define pthread_rwlock_trywrlock fxthread_rwlock_trywrlock
#define pthread_rwlock_unlock fxthread_rwlock_unlock
#define pthread_spin_init fxthread_spin_init
#define pthread_spin_destroy fxthread_spin_destroy
#define pthread_spin_lock fxthread_spin_lock
#define pthread_spin_trylock fxthread_spin_trylock
#define pthread_spin_unlock fxthread_spin_unlock
#define pthread_barrierattr_init fxthread_barrierattr_init
#define pthread_barrierattr_destroy fxthread_barrierattr_destroy
#define pthread_barrier_init fxthread_barrier_init
#define pthread_barrier_destroy fxthread_barrier_destroy
#define pthread_barrier_wait fxthread_barrier_wait
#define pthread_once fxthread_once
#define pthread_key_create fxthread_key_create
#define pthread_key_delete fxthread_key_delete
#define pthread_setspecific fxthread_setspecific
#define pthread_getspecific fxthread_getspecific

/* sched_yield is provided by usr/lib/fxposix.c; declared here too because
 * pthreads code often calls it with only <pthread.h> included. */
int sched_yield(void);

/* Best-effort no-ops (Freax threads have no per-thread name yet). */
static inline int pthread_setname_np(pthread_t thread, const char *name)
{
    (void)thread;
    (void)name;
    return 0;
}

static inline int pthread_getname_np(pthread_t thread, char *name, fx_size len)
{
    (void)thread;
    if (name && len)
        name[0] = '\0';
    return 0;
}

#endif /* FREAX_FXPOSIX_PTHREAD_H */
