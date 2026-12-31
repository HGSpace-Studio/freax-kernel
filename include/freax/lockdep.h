#ifndef FREAX_LOCKDEP_H
#define FREAX_LOCKDEP_H

#include <freax/types.h>

struct spinlock;

#define LOCKDEP_MAX_CLASSES 64
#define LOCKDEP_MAX_HELD    16
#define LOCKDEP_EDGE_WORDS  ((LOCKDEP_MAX_CLASSES + 63) / 64)

#if defined(CONFIG_LOCKDEP)

void lockdep_acquire(struct spinlock *lock, bool irqs_on);
void lockdep_release(struct spinlock *lock);
void lockdep_dump(void);

#else

static inline void lockdep_acquire(struct spinlock *lock, bool irqs_on)
{
    (void)lock;
    (void)irqs_on;
}

static inline void lockdep_release(struct spinlock *lock)
{
    (void)lock;
}

static inline void lockdep_dump(void) { }

#endif

#endif
