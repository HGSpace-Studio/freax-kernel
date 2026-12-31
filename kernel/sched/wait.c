#include <freax/types.h>
#include <freax/wait.h>
#include <freax/sched.h>
#include <freax/spinlock.h>
#include <asm/percpu.h>

static void wait_link(struct wait_queue *wq, struct wait_node *n)
{
    n->task = sched_current();
    n->queued = true;
    list_add_tail(&n->node, &wq->list);
}

static void wait_unlink(struct wait_queue *wq, struct wait_node *n)
{
    u64 flags = spin_lock_irqsave(&wq->lock);

    if (n->queued) {
        list_del_init(&n->node);
        n->queued = false;
    }
    spin_unlock_irqrestore(&wq->lock, flags);
}

void wait_cancel(struct wait_queue *wq, struct wait_node *n)
{
    if (!wq || !n)
        return;
    wait_unlink(wq, n);
}

void wait_queue_init(struct wait_queue *wq, const char *name)
{
    if (!wq)
        return;
    wq->list.next = &wq->list;
    wq->list.prev = &wq->list;
    spin_init(&wq->lock, name);
}

void wait_queue_wake_all(struct wait_queue *wq)
{
    struct wait_node *n;
    u64 flags;

    if (!wq)
        return;
    flags = spin_lock_irqsave(&wq->lock);
    while (!list_empty(&wq->list)) {
        n = list_first_entry(&wq->list, struct wait_node, node);
        list_del_init(&n->node);
        n->queued = false;
        sched_wake(n->task);
    }
    spin_unlock_irqrestore(&wq->lock, flags);
}

void wait_queue_wake_one(struct wait_queue *wq)
{
    struct wait_node *n;
    u64 flags;

    if (!wq)
        return;
    flags = spin_lock_irqsave(&wq->lock);
    if (!list_empty(&wq->list)) {
        n = list_first_entry(&wq->list, struct wait_node, node);
        list_del_init(&n->node);
        n->queued = false;
        sched_wake(n->task);
    }
    spin_unlock_irqrestore(&wq->lock, flags);
}

u32 wait_queue_waiters(struct wait_queue *wq)
{
    u32 count = 0;
    struct list_head *pos;
    u64 flags;

    if (!wq)
        return 0;
    flags = spin_lock_irqsave(&wq->lock);
    list_for_each(pos, &wq->list)
        count++;
    spin_unlock_irqrestore(&wq->lock, flags);
    return count;
}

static bool wait_enter(struct wait_queue *wq, struct wait_node *n)
{
    u64 flags;

    n->node.next = &n->node;
    n->node.prev = &n->node;
    n->task = NULL;
    n->queued = false;
    if (!percpu_ready() || !sched_current())
        return false;
    flags = spin_lock_irqsave(&wq->lock);
    wait_link(wq, n);
    sched_prepare_block();
    spin_unlock_irqrestore(&wq->lock, flags);
    return true;
}

bool wait_prepare_block(struct wait_queue *wq, struct wait_node *n)
{
    u64 flags;
    bool ok = true;

    if (!wq || !n)
        return false;
    n->node.next = &n->node;
    n->node.prev = &n->node;
    n->task = NULL;
    n->queued = false;
    flags = spin_lock_irqsave(&wq->lock);
    if (!percpu_ready() || !sched_current()) {
        ok = false;
    } else {
        wait_link(wq, n);
        sched_prepare_block();
    }
    spin_unlock_irqrestore(&wq->lock, flags);
    return ok;
}

void wait_sleep_locked(struct wait_queue *wq, struct spinlock *obj_lock,
                       u64 *flags)
{
    struct wait_node n;

    if (!obj_lock || !flags)
        return;
    if (!wait_enter(wq, &n))
        return;
    spin_unlock_irqrestore(obj_lock, *flags);
    schedule();
    wait_unlink(wq, &n);
    *flags = spin_lock_irqsave(obj_lock);
}

void wait_sleep_locked_timeout(struct wait_queue *wq, struct spinlock *obj_lock,
                               u64 *flags, u64 ms)
{
    struct wait_node n;

    if (!obj_lock || !flags)
        return;
    if (!wait_enter(wq, &n))
        return;
    spin_unlock_irqrestore(obj_lock, *flags);
    sched_sleep_ms(ms ? ms : 1);
    wait_unlink(wq, &n);
    *flags = spin_lock_irqsave(obj_lock);
}
