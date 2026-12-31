#include <freax/types.h>
#include <freax/printk.h>
#include <freax/panic.h>
#include <freax/sched.h>
#include <freax/spinlock.h>
#include <freax/rcu.h>
#include <freax/time.h>
#include <asm/percpu.h>

#define RCU_GP_POLL_MS 10

DEFINE_PER_CPU(u32, rcu_qs_seq);

static struct spinlock rcu_lock = SPINLOCK_INITIALIZER("rcu");
static struct rcu_head *rcu_callbacks;
static struct rcu_head *rcu_callbacks_tail;
static volatile u32 rcu_gp;
static volatile u32 rcu_gp_done;
static u64 callbacks_done;

void rcu_read_lock(void)
{
    preempt_disable();
}

void rcu_read_unlock(void)
{
    preempt_enable();
}

void rcu_note_qs(void)
{
    if (!percpu_ready())
        return;
    *this_cpu_ptr(rcu_qs_seq) = READ_ONCE(rcu_gp) + 1;
}

static bool rcu_all_reported(u32 target)
{
    u32 cpus = percpu_cpu_count();

    for (u32 i = 0; i < cpus; i++)
        if (*per_cpu_ptr(rcu_qs_seq, i) < target)
            return false;
    return true;
}

static void rcu_run_callbacks(u32 target)
{
    u64 flags = spin_lock_irqsave(&rcu_lock);

    while (rcu_callbacks && rcu_callbacks->target <= target) {
        struct rcu_head *head = rcu_callbacks;

        rcu_callbacks = head->next;
        if (!rcu_callbacks)
            rcu_callbacks_tail = NULL;
        head->next = NULL;
        spin_unlock_irqrestore(&rcu_lock, flags);
        head->func(head);
        callbacks_done++;
        flags = spin_lock_irqsave(&rcu_lock);
    }
    spin_unlock_irqrestore(&rcu_lock, flags);
}

static void rcu_kthread(void *arg)
{
    (void)arg;
    for (;;) {
        u32 target = READ_ONCE(rcu_gp) + 1;

        if (rcu_all_reported(target)) {
            WRITE_ONCE(rcu_gp, target);
            WRITE_ONCE(rcu_gp_done, target);
            rcu_run_callbacks(target);
        }
        sched_sleep_ms(RCU_GP_POLL_MS);
        schedule();
    }
}

void call_rcu(struct rcu_head *head, void (*func)(struct rcu_head *head))
{
    u64 flags = spin_lock_irqsave(&rcu_lock);

    head->func = func;
    head->target = READ_ONCE(rcu_gp) + 1;
    head->next = NULL;
    if (rcu_callbacks_tail)
        rcu_callbacks_tail->next = head;
    else
        rcu_callbacks = head;
    rcu_callbacks_tail = head;
    spin_unlock_irqrestore(&rcu_lock, flags);
}

void synchronize_rcu(void)
{
    u32 target = READ_ONCE(rcu_gp) + 1;

    rcu_note_qs();
    while (READ_ONCE(rcu_gp_done) < target)
        sched_sleep_ms(RCU_GP_POLL_MS);
}

u32 rcu_gp_completed(void)
{
    return READ_ONCE(rcu_gp_done);
}

u64 rcu_callbacks_done(void)
{
    return callbacks_done;
}

void rcu_init(void)
{
    WRITE_ONCE(rcu_gp, 0);
    WRITE_ONCE(rcu_gp_done, 0);
    for (u32 i = 0; i < percpu_cpu_count(); i++)
        *per_cpu_ptr(rcu_qs_seq, i) = 1;
    WRITE_ONCE(rcu_gp, 1);
    WRITE_ONCE(rcu_gp_done, 1);
    if (!kthread_create("rcu", rcu_kthread, NULL))
        panic("rcu: cannot create grace period thread");
    pr_info("rcu: ready\n");
}
