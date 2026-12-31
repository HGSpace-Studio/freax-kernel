#include <freax/futex.h>
#include <freax/types.h>
#include <freax/string.h>
#include <freax/list.h>
#include <freax/sched.h>
#include <freax/spinlock.h>
#include <freax/wait.h>
#include <freax/errno.h>
#include <freax/mm.h>
#include <freax/mm_types.h>
#include <freax/time.h>
#include <freax/signal.h>
#include <uapi/freax/syscall.h>
#include <asm/pgtable.h>

#define FUTEX_BUCKETS 64

struct futex_waiter {
    struct wait_node node;
    struct mm_struct *mm;
    u64 addr;
    bool shared;
    volatile bool woken;
};

static struct wait_queue futex_queues[FUTEX_BUCKETS];
static struct spinlock futex_lock = SPINLOCK_INITIALIZER("futex");

static bool futex_signal_handled(struct task *t)
{
    u32 pending = t->sig_pending & ~t->sig_blocked;

    for (int i = 1; i < 32; i++)
        if (i != FX_SIGCHLD && (pending & (1u << (i - 1))))
            return true;
    return false;
}

static u64 futex_shared_key(struct mm_struct *mm, u64 uaddr)
{
    u64 *pte = mm_walk_pte(mm, uaddr & ~0xFFFull);

    if (pte && (*pte & PTE_PRESENT) && !(*pte & PTE_SOFT_COW))
        return ((*pte & PTE_ADDR_MASK) & ~0xFFFull) | (uaddr & 0xFFFull);
    return ((u64)(uintptr_t)mm & ~0xFFFull) | (uaddr & 0xFFFull);
}

static u64 futex_key(struct mm_struct *mm, u64 uaddr, bool shared)
{
    return shared ? futex_shared_key(mm, uaddr) : uaddr;
}

static u32 futex_hash(u64 key, struct mm_struct *mm, bool shared)
{
    u64 k = shared ? key :
        (key ^ ((u64)(uintptr_t)mm * 0x9E3779B97F4A7C15ull));

    k ^= k >> 33;
    k *= 0xFF51AFD7ED558CCDull;
    k ^= k >> 33;
    return (u32)(k & (FUTEX_BUCKETS - 1));
}

static bool futex_waiter_match(const struct futex_waiter *w, bool shared,
                               struct mm_struct *mm, u64 key)
{
    if (w->shared != shared)
        return false;
    if (shared)
        return w->addr == key;
    return w->mm == mm && w->addr == key;
}

void futex_init(void)
{
    for (u32 i = 0; i < FUTEX_BUCKETS; i++)
        wait_queue_init(&futex_queues[i], "futex");
}


static int futex_value(u64 uaddr, u32 *value)
{
    int current;

    if (copy_from_user(&current, (const void *)(uintptr_t)uaddr, sizeof(current)) != 0)
        return -EFAULT;
    *value = (u32)current;
    return 0;
}

int futex_wait(struct mm_struct *mm, u64 uaddr, u32 value, bool shared)
{
    struct futex_waiter waiter;
    struct wait_queue *queue;
    u32 current;
    u64 flags;
    u64 key;
    int ret;

    if (!mm || (uaddr & 3))
        return -EINVAL;
    ret = futex_value(uaddr, &current);
    if (ret)
        return ret;
    if (current != value)
        return -EAGAIN;
    key = futex_key(mm, uaddr, shared);
    queue = &futex_queues[futex_hash(key, mm, shared)];
    memset(&waiter, 0, sizeof(waiter));
    waiter.mm = shared ? NULL : mm;
    waiter.addr = key;
    waiter.shared = shared;
    waiter.node.task = sched_current();
    flags = spin_lock_irqsave(&futex_lock);
    ret = futex_value(uaddr, &current);
    if (ret) {
        spin_unlock_irqrestore(&futex_lock, flags);
        return ret;
    }
    if (current != value) {
        spin_unlock_irqrestore(&futex_lock, flags);
        return -EAGAIN;
    }
    list_add_tail(&waiter.node.node, &queue->list);
    waiter.node.queued = true;
    sched_prepare_block();
    spin_unlock_irqrestore(&futex_lock, flags);
    schedule();
    flags = spin_lock_irqsave(&futex_lock);
    if (waiter.node.queued) {
        list_del_init(&waiter.node.node);
        waiter.node.queued = false;
    }
    spin_unlock_irqrestore(&futex_lock, flags);
    if (futex_signal_handled(sched_current()))
        return -EINTR;
    return 0;
}

int futex_wait_timeout(struct mm_struct *mm, u64 uaddr, u32 value,
                       u64 timeout_ms, bool shared)
{
    struct futex_waiter waiter;
    struct wait_queue *queue;
    u32 current;
    u64 flags;
    u64 key;
    int ret;

    if (!mm || (uaddr & 3) || !timeout_ms)
        return -EINVAL;
    ret = futex_value(uaddr, &current);
    if (ret)
        return ret;
    if (current != value)
        return -EAGAIN;
    key = futex_key(mm, uaddr, shared);
    queue = &futex_queues[futex_hash(key, mm, shared)];
    memset(&waiter, 0, sizeof(waiter));
    waiter.mm = shared ? NULL : mm;
    waiter.addr = key;
    waiter.shared = shared;
    waiter.node.task = sched_current();
    flags = spin_lock_irqsave(&futex_lock);
    ret = futex_value(uaddr, &current);
    if (ret) {
        spin_unlock_irqrestore(&futex_lock, flags);
        return ret;
    }
    if (current != value) {
        spin_unlock_irqrestore(&futex_lock, flags);
        return -EAGAIN;
    }
    list_add_tail(&waiter.node.node, &queue->list);
    waiter.node.queued = true;
    sched_prepare_block_timeout(timeout_ms);
    spin_unlock_irqrestore(&futex_lock, flags);
    schedule();
    flags = spin_lock_irqsave(&futex_lock);
    if (waiter.node.queued) {
        list_del_init(&waiter.node.node);
        waiter.node.queued = false;
    }
    ret = waiter.woken ? 0 : -ETIMEDOUT;
    spin_unlock_irqrestore(&futex_lock, flags);
    if (futex_signal_handled(sched_current()))
        return -EINTR;
    return ret;
}

int futex_set_robust_list(struct task *t, u64 head)
{
    if (!t)
        return -EINVAL;
    t->robust_list = head;
    return 0;
}

void futex_robust_exit(struct task *t)
{
    struct freax_robust_list head_entry;
    struct freax_robust_list entry;
    u64 head;
    u64 current;
    s64 futex_offset;
    u32 value = FX_FUTEX_OWNER_DIED;

    if (!t || !t->mm || !t->robust_list)
        return;
    head = t->robust_list;
    if (t->flags & TF_LINUX_ABI) {
        if (copy_from_user(&head_entry, (const void *)(uintptr_t)head,
                           sizeof(head_entry)) != 0) {
            t->robust_list = 0;
            return;
        }
        futex_offset = head_entry.futex_offset;
        current = head_entry.next;
        /* Linux ABI: head->list.next == &head->list means no robust futexes. */
        for (u32 i = 0; i < 128 && current && current != head; i++) {
            if (copy_from_user(&entry, (const void *)(uintptr_t)current,
                               sizeof(entry)) != 0)
                break;
            u64 address = (u64)((s64)current + futex_offset);

            copy_to_user((void *)(uintptr_t)address, &value, sizeof(value));
            futex_wake(t->mm, address, 0x7fffffffu, false);
            futex_wake(t->mm, address, 0x7fffffffu, true);
            current = entry.next;
        }
    } else {
        /* Native FX ABI: the head node itself describes the first lock. */
        current = head;
        for (u32 i = 0; i < 128; i++) {
            if (copy_from_user(&entry, (const void *)(uintptr_t)current,
                               sizeof(entry)) != 0)
                break;
            u64 address = current + (u64)entry.futex_offset;

            copy_to_user((void *)(uintptr_t)address, &value, sizeof(value));
            futex_wake(t->mm, address, 0x7fffffffu, false);
            if (entry.next == head || !entry.next)
                break;
            current = entry.next;
        }
    }
    t->robust_list = 0;
}

int futex_requeue(struct mm_struct *mm, u64 uaddr, u32 count, u64 uaddr2,
                  bool shared)
{
    struct futex_waiter *waiter;
    struct futex_waiter *moved[FUTEX_BUCKETS];
    struct wait_queue *from;
    struct wait_queue *to;
    struct list_head *pos;
    struct list_head *next;
    u32 moved_count = 0;
    u64 flags;
    u64 key;
    u64 key2;

    if (!mm || (uaddr & 3) || (uaddr2 & 3) || !count)
        return -EINVAL;
    key = futex_key(mm, uaddr, shared);
    key2 = futex_key(mm, uaddr2, shared);
    from = &futex_queues[futex_hash(key, mm, shared)];
    to = &futex_queues[futex_hash(key2, mm, shared)];
    flags = spin_lock_irqsave(&futex_lock);
    list_for_each_safe(pos, next, &from->list) {
        waiter = list_entry(pos, struct futex_waiter, node.node);
        if (!futex_waiter_match(waiter, shared, mm, key))
            continue;
        list_del_init(&waiter->node.node);
        waiter->node.queued = false;
        moved[moved_count++] = waiter;
        if (moved_count >= count || moved_count >= FUTEX_BUCKETS)
            break;
    }
    for (u32 i = 0; i < moved_count; i++) {
        moved[i]->addr = key2;
        list_add_tail(&moved[i]->node.node, &to->list);
        moved[i]->node.queued = true;
    }
    spin_unlock_irqrestore(&futex_lock, flags);
    return (int)moved_count;
}

int futex_wake(struct mm_struct *mm, u64 uaddr, u32 count, bool shared)
{
    struct futex_waiter *waiter;
    struct list_head *pos;
    struct list_head *next;
    struct wait_queue *queue;
    struct task *wake[FUTEX_BUCKETS];
    u32 woken = 0;
    u64 flags;
    u64 key;

    if (!mm || (uaddr & 3))
        return -EINVAL;
    if (!count)
        return 0;
    key = futex_key(mm, uaddr, shared);
    queue = &futex_queues[futex_hash(key, mm, shared)];
    flags = spin_lock_irqsave(&futex_lock);
    list_for_each_safe(pos, next, &queue->list) {
        waiter = list_entry(pos, struct futex_waiter, node.node);
        if (!futex_waiter_match(waiter, shared, mm, key))
            continue;
        list_del_init(&waiter->node.node);
        waiter->node.queued = false;
        waiter->woken = true;
        wake[woken++] = waiter->node.task;
        if (woken >= count || woken >= FUTEX_BUCKETS)
            break;
    }
    spin_unlock_irqrestore(&futex_lock, flags);
    for (u32 i = 0; i < woken; i++)
        sched_wake(wake[i]);
    return (int)woken;
}

int futex_requeue_wake(struct mm_struct *mm, u64 uaddr, u32 wake_count,
                       u32 requeue_count, u64 uaddr2, bool shared)
{
    struct futex_waiter *moved[FUTEX_BUCKETS];
    struct task *wake[FUTEX_BUCKETS];
    struct list_head *pos;
    struct list_head *next;
    struct wait_queue *from;
    struct wait_queue *to;
    u32 woken = 0;
    u32 moved_count = 0;
    u64 flags;
    u64 key;
    u64 key2;

    if (!mm || (uaddr & 3) || (uaddr2 & 3))
        return -EINVAL;
    key = futex_key(mm, uaddr, shared);
    key2 = futex_key(mm, uaddr2, shared);
    from = &futex_queues[futex_hash(key, mm, shared)];
    to = &futex_queues[futex_hash(key2, mm, shared)];
    flags = spin_lock_irqsave(&futex_lock);
    list_for_each_safe(pos, next, &from->list) {
        struct futex_waiter *waiter =
            list_entry(pos, struct futex_waiter, node.node);

        if (!futex_waiter_match(waiter, shared, mm, key))
            continue;
        if (woken < wake_count && woken < FUTEX_BUCKETS) {
            list_del_init(&waiter->node.node);
            waiter->node.queued = false;
            waiter->woken = true;
            wake[woken++] = waiter->node.task;
            continue;
        }
        if (moved_count < requeue_count && moved_count < FUTEX_BUCKETS) {
            list_del_init(&waiter->node.node);
            waiter->node.queued = false;
            moved[moved_count++] = waiter;
            continue;
        }
        break;
    }
    for (u32 i = 0; i < moved_count; i++) {
        moved[i]->addr = key2;
        list_add_tail(&moved[i]->node.node, &to->list);
        moved[i]->node.queued = true;
    }
    spin_unlock_irqrestore(&futex_lock, flags);
    for (u32 i = 0; i < woken; i++)
        sched_wake(wake[i]);
    return (int)(woken + moved_count);
}
