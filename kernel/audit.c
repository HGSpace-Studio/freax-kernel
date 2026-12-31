#include <freax/audit.h>
#include <freax/printk.h>
#include <freax/string.h>
#include <freax/spinlock.h>
#include <freax/time.h>
#include <freax/sched.h>

struct audit_state {
    struct spinlock lock;
    struct audit_entry ring[AUDIT_RING_SIZE];
    u32 head;
    u32 total;
};

static struct audit_state audit;

void audit_log(const char *fmt, ...)
{
    struct audit_entry e;
    struct task *t = sched_current();
    __builtin_va_list ap;
    u64 flags;
    u32 slot;

    memset(&e, 0, sizeof(e));
    e.ns = time_uptime_ns();
    e.pid = t ? (u32)t->pid : 0;
    e.uid = t ? t->uid : 0;
    __builtin_va_start(ap, fmt);
    vsnprintf(e.text, sizeof(e.text) - 1, fmt, ap);
    __builtin_va_end(ap);
    flags = spin_lock_irqsave(&audit.lock);
    slot = audit.head % AUDIT_RING_SIZE;
    audit.ring[slot] = e;
    audit.head++;
    audit.total++;
    spin_unlock_irqrestore(&audit.lock, flags);
}

u32 audit_count(void)
{
    return audit.total;
}

int audit_read(u32 index, struct audit_entry *out)
{
    u64 flags;

    if (!out || index >= audit.total)
        return -1;
    if (audit.total - index > AUDIT_RING_SIZE)
        return -1;
    flags = spin_lock_irqsave(&audit.lock);
    *out = audit.ring[index % AUDIT_RING_SIZE];
    spin_unlock_irqrestore(&audit.lock, flags);
    return 0;
}

void audit_dump(void)
{
    u32 total = audit.total;
    u32 start = total > AUDIT_RING_SIZE ? total - AUDIT_RING_SIZE : 0;

    for (u32 i = start; i < total; i++) {
        struct audit_entry e;

        if (audit_read(i, &e) != 0)
            continue;
        pr_info("audit[%u] pid=%u uid=%u %s\n", i, e.pid, e.uid, e.text);
    }
}
