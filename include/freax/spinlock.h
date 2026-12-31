#ifndef FREAX_SPINLOCK_H
#define FREAX_SPINLOCK_H

#include <freax/types.h>
#include <freax/compiler.h>
#include <freax/lockdep.h>
#include <asm/cpu.h>

/* 契约（锁）：每个锁在定义处注明其保护的数据；获取顺序为
 * slab cache 锁 -> mm 锁 -> printk 锁，禁止反向获取。
 * 获取使用 acquire、释放使用 release，x86 上二者均编译为带 lock 前缀的指令，
 * 足以保证临界区内的读写不会被重排到锁外；跨 CPU 可见性由该前缀保证。
 */
struct spinlock {
    volatile u32 locked;
    const char *name;
    u32 irq_flags;
    void *class;
};

#define SPINLOCK_INITIALIZER(nm) { .locked = 0, .name = (nm), .irq_flags = 0, .class = 0 }

void spin_lock_slow(struct spinlock *lock);
u64 spin_slow_count(void);
void spin_lock(struct spinlock *lock);
int spin_trylock(struct spinlock *lock);
void spin_unlock(struct spinlock *lock);
u64 spin_lock_irqsave(struct spinlock *lock);
void spin_unlock_irqrestore(struct spinlock *lock, u64 flags);

static inline void spin_init(struct spinlock *lock, const char *name)
{
    lock->locked = 0;
    lock->name = name;
    lock->irq_flags = 0;
    lock->class = 0;
}

struct rwlock {
    volatile s32 count;
    const char *name;
};

#define RWLOCK_INITIALIZER(nm) { .count = 0, .name = (nm) }

void rwlock_read_lock(struct rwlock *lock);
void rwlock_read_unlock(struct rwlock *lock);
void rwlock_write_lock(struct rwlock *lock);
void rwlock_write_unlock(struct rwlock *lock);

#endif
