#include <freax/spinlock.h>
#include <freax/printk.h>
#include <asm/percpu.h>
#include <asm/smp.h>

static inline void cpu_pause_n(u32 n)
{
    while (n--)
        cpu_relax();
}

/* 契约（内存序）：__atomic_exchange_n(ACQUIRE) 进入临界区，
 * __atomic_store_n(RELEASE) 离开；x86 的 TSO 已保证读读/写写有序，
 * lock 前缀补足读写重排，因此不需要额外的 mfence。
 */
DEFINE_PER_CPU(u64, spin_slow_calls);

u64 spin_slow_count(void)
{
    return *this_cpu_ptr(spin_slow_calls);
}

void spin_lock_slow(struct spinlock *lock)
{
    u32 spins = 0;

    (*this_cpu_ptr(spin_slow_calls))++;
    for (;;) {
        if (__atomic_exchange_n(&lock->locked, 1u, __ATOMIC_ACQUIRE) == 0)
            return;
        while (__atomic_load_n(&lock->locked, __ATOMIC_RELAXED)) {
            smp_tlb_poll();
            cpu_pause_n(spins < 64 ? 1u << (spins >> 3) : 64);
            if (spins < 1u << 20)
                spins++;
        }
    }
}

void spin_lock(struct spinlock *lock)
{
    if (__atomic_exchange_n(&lock->locked, 1u, __ATOMIC_ACQUIRE) != 0)
        spin_lock_slow(lock);
    lockdep_acquire(lock, irqs_enabled());
}

int spin_trylock(struct spinlock *lock)
{
    return __atomic_exchange_n(&lock->locked, 1u, __ATOMIC_ACQUIRE) == 0;
}

void spin_unlock(struct spinlock *lock)
{
    lockdep_release(lock);
    __atomic_store_n(&lock->locked, 0u, __ATOMIC_RELEASE);
}

u64 spin_lock_irqsave(struct spinlock *lock)
{
    u64 flags = irq_save();

    spin_lock(lock);
    return flags;
}

void spin_unlock_irqrestore(struct spinlock *lock, u64 flags)
{
    spin_unlock(lock);
    irq_restore(flags);
}

void rwlock_read_lock(struct rwlock *lock)
{
    for (;;) {
        s32 v = __atomic_load_n(&lock->count, __ATOMIC_RELAXED);

        if (v >= 0 && __atomic_compare_exchange_n(&lock->count, &v, v + 1, false,
                                                 __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
            return;
        smp_tlb_poll();
        cpu_relax();
    }
}

void rwlock_read_unlock(struct rwlock *lock)
{
    __atomic_fetch_sub(&lock->count, 1, __ATOMIC_RELEASE);
}

void rwlock_write_lock(struct rwlock *lock)
{
    s32 expected;

    for (;;) {
        expected = 0;
        if (__atomic_compare_exchange_n(&lock->count, &expected, -1, false,
                                        __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
            return;
        smp_tlb_poll();
        cpu_relax();
    }
}

void rwlock_write_unlock(struct rwlock *lock)
{
    __atomic_store_n(&lock->count, 0, __ATOMIC_RELEASE);
}
