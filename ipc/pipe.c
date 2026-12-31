#include <freax/types.h>
#include <freax/string.h>
#include <freax/fs.h>
#include <freax/mm.h>
#include <freax/sched.h>
#include <freax/spinlock.h>
#include <freax/wait.h>
#include <freax/errno.h>
#include <freax/printk.h>
#include <freax/panic.h>

#define PIPE_CAP 4096

struct fx_pipe {
    u8 buf[PIPE_CAP];
    u32 head;
    u32 tail;
    u32 used;
    int readers;
    int writers;
    struct spinlock lock;
    struct wait_queue rd_wait;
    struct wait_queue wr_wait;
};

struct fx_pipe *fx_pipe_create(void)
{
    struct fx_pipe *p = kzalloc(sizeof(*p));

    if (!p)
        return NULL;
    spin_init(&p->lock, "pipe");
    wait_queue_init(&p->rd_wait, "pipe-read");
    wait_queue_init(&p->wr_wait, "pipe-write");
    p->readers = 1;
    p->writers = 1;
    return p;
}

void fx_pipe_get(struct fx_pipe *p, bool write_end)
{
    u64 irq;

    if (!p)
        return;
    irq = spin_lock_irqsave(&p->lock);
    if (write_end)
        p->writers++;
    else
        p->readers++;
    spin_unlock_irqrestore(&p->lock, irq);
}

void fx_pipe_put(struct fx_pipe *p, bool write_end)
{
    u64 irq;
    bool dead;

    if (!p)
        return;
    irq = spin_lock_irqsave(&p->lock);
    if (write_end) {
        if (p->writers > 0)
            p->writers--;
    } else {
        if (p->readers > 0)
            p->readers--;
    }
    dead = (p->readers == 0 && p->writers == 0);
    spin_unlock_irqrestore(&p->lock, irq);
    wait_queue_wake_all(&p->rd_wait);
    wait_queue_wake_all(&p->wr_wait);
    if (dead)
        kfree(p);
}

int fx_pipe_read(struct fx_pipe *p, void *buf, usize len, bool nonblock)
{
    u8 *out = buf;
    usize got = 0;
    int wake = 0;
    u64 flags;

    if (!p || !buf)
        return -EINVAL;
    if (!len)
        return 0;
    flags = spin_lock_irqsave(&p->lock);
    if (!p->readers) {
        spin_unlock_irqrestore(&p->lock, flags);
        return -EPIPE;
    }
    for (;;) {
        while (got < len && p->used > 0) {
            out[got++] = p->buf[p->tail];
            p->tail = (p->tail + 1) % PIPE_CAP;
            p->used--;
            wake = 1;
        }
        if (got >= len)
            break;
        if (!p->writers && p->used == 0)
            break;
        if (got)
            break;
        if (nonblock) {
            spin_unlock_irqrestore(&p->lock, flags);
            return -EAGAIN;
        }
        if (sched_fatal_signal(sched_current())) {
            spin_unlock_irqrestore(&p->lock, flags);
            wait_queue_wake_all(&p->wr_wait);
            return -EINTR;
        }
        if (!sched_current()) {
            spin_unlock_irqrestore(&p->lock, flags);
            return -EINTR;
        }
        wait_sleep_locked_timeout(&p->rd_wait, &p->lock, &flags, 1);
    }
    spin_unlock_irqrestore(&p->lock, flags);
    if (wake)
        wait_queue_wake_all(&p->wr_wait);
    return (int)got;
}

int fx_pipe_write(struct fx_pipe *p, const void *buf, usize len, bool nonblock)
{
    const u8 *in = buf;
    usize put = 0;
    int wake = 0;
    u64 flags;

    if (!p || !buf)
        return -EINVAL;
    if (!len)
        return 0;
    flags = spin_lock_irqsave(&p->lock);
    if (!p->readers) {
        spin_unlock_irqrestore(&p->lock, flags);
        return -EPIPE;
    }
    for (;;) {
        while (put < len && p->used < PIPE_CAP) {
            p->buf[p->head] = in[put++];
            p->head = (p->head + 1) % PIPE_CAP;
            p->used++;
            wake = 1;
        }
        if (put >= len)
            break;
        if (!p->readers) {
            spin_unlock_irqrestore(&p->lock, flags);
            if (wake)
                wait_queue_wake_all(&p->rd_wait);
            return put ? (int)put : -EPIPE;
        }
        if (nonblock) {
            spin_unlock_irqrestore(&p->lock, flags);
            if (wake)
                wait_queue_wake_all(&p->rd_wait);
            return put ? (int)put : -EAGAIN;
        }
        if (sched_fatal_signal(sched_current())) {
            spin_unlock_irqrestore(&p->lock, flags);
            if (wake)
                wait_queue_wake_all(&p->rd_wait);
            return put ? (int)put : -EINTR;
        }
        if (!sched_current()) {
            spin_unlock_irqrestore(&p->lock, flags);
            return put ? (int)put : -EINTR;
        }
        wait_sleep_locked_timeout(&p->wr_wait, &p->lock, &flags, 1);
    }
    spin_unlock_irqrestore(&p->lock, flags);
    if (wake)
        wait_queue_wake_all(&p->rd_wait);
    return (int)put;
}

int fx_pipe_pending(struct fx_pipe *p)
{
    u64 irq;
    int n;

    if (!p)
        return 0;
    irq = spin_lock_irqsave(&p->lock);
    n = (int)p->used;
    spin_unlock_irqrestore(&p->lock, irq);
    return n;
}

int fx_pipe_space(struct fx_pipe *p)
{
    u64 irq;
    int n;

    if (!p)
        return 0;
    irq = spin_lock_irqsave(&p->lock);
    n = (int)(PIPE_CAP - p->used);
    spin_unlock_irqrestore(&p->lock, irq);
    return n;
}
