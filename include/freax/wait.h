#ifndef FREAX_WAIT_H
#define FREAX_WAIT_H

#include <freax/types.h>
#include <freax/list.h>
#include <freax/spinlock.h>

struct task;

struct wait_node {
    struct list_head node;
    struct task *task;
    bool queued;
};

struct wait_queue {
    struct list_head list;
    struct spinlock lock;
};

#define WAIT_QUEUE_INITIALIZER(name) \
    { .list = LIST_HEAD_INIT(name.list), .lock = SPINLOCK_INITIALIZER(#name) }

void wait_queue_init(struct wait_queue *wq, const char *name);
void wait_queue_wake_all(struct wait_queue *wq);
void wait_queue_wake_one(struct wait_queue *wq);
u32 wait_queue_waiters(struct wait_queue *wq);
bool wait_prepare_block(struct wait_queue *wq, struct wait_node *n);
void wait_cancel(struct wait_queue *wq, struct wait_node *n);
void wait_sleep_locked(struct wait_queue *wq, struct spinlock *obj_lock,
                       u64 *flags);
void wait_sleep_locked_timeout(struct wait_queue *wq, struct spinlock *obj_lock,
                               u64 *flags, u64 ms);

#endif
