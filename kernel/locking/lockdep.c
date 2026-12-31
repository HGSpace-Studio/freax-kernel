#include <freax/types.h>
#pragma GCC diagnostic ignored "-Wframe-address"
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/panic.h>
#include <freax/lockdep.h>
#include <freax/spinlock.h>
#include <asm/cpu.h>
#include <asm/percpu.h>

#if defined(CONFIG_LOCKDEP)

struct lock_class {
    const char *name;
    u64 edges[LOCKDEP_EDGE_WORDS];
    u32 uses;
    bool irq_on;
    bool irq_off;
};

struct lockdep_cpu {
    struct lock_class *held[LOCKDEP_MAX_HELD];
    struct spinlock *held_lock[LOCKDEP_MAX_HELD];
    u32 depth;
};

static struct lock_class classes[LOCKDEP_MAX_CLASSES];
static u32 class_count;
static bool lockdep_ready;

DEFINE_PER_CPU(struct lockdep_cpu, lockdep_state);

static struct lock_class *class_get(struct spinlock *lock)
{
    struct lock_class *c;
    const char *nm = lock->name ? lock->name : "?";

    if (lock->class)
        return lock->class;
    for (u32 i = 0; i < class_count; i++) {
        if (!strcmp(classes[i].name, nm)) {
            classes[i].uses++;
            lock->class = &classes[i];
            lockdep_ready = true;
            return &classes[i];
        }
    }
    if (class_count >= LOCKDEP_MAX_CLASSES)
        panic("lockdep: too many lock classes");
    c = &classes[class_count++];
    c->name = nm;
    c->uses = 1;
    lock->class = c;
    lockdep_ready = true;
    return c;
}

static bool edge_test(const struct lock_class *from, const struct lock_class *to)
{
    u32 bit = (u32)(to - classes);

    return (from->edges[bit / 64] >> (bit % 64)) & 1u;
}

static void edge_set(struct lock_class *from, struct lock_class *to)
{
    u32 bit = (u32)(to - classes);

    from->edges[bit / 64] |= 1ull << (bit % 64);
}

static bool cycle_exists(struct lock_class *start, struct lock_class *target,
                         struct lock_class **path, u32 *path_len, u32 depth)
{
    if (depth >= LOCKDEP_MAX_CLASSES)
        return false;
    if (start == target) {
        path[(*path_len)++] = start;
        return true;
    }
    for (u32 i = 0; i < class_count; i++) {
        struct lock_class *next = &classes[i];

        if (!edge_test(start, next))
            continue;
        for (u32 j = 0; j < *path_len; j++)
            if (path[j] == next && next != target)
                goto skip;
        path[(*path_len)++] = start;
        if (cycle_exists(next, target, path, path_len, depth + 1))
            return true;
        (*path_len)--;
skip:
        ;
    }
    return false;
}

void lockdep_acquire(struct spinlock *lock, bool irqs_on)
{
    struct lock_class *c;
    struct lockdep_cpu *st;
    struct lock_class *path[LOCKDEP_MAX_CLASSES];
    u32 path_len = 0;

    if (!percpu_ready())
        return;
    c = class_get(lock);
    st = this_cpu_ptr(lockdep_state);
    if (irqs_on)
        c->irq_on = true;
    else
        c->irq_off = true;
    for (u32 i = 0; i < st->depth; i++) {
        struct lock_class *h = st->held[i];

        if (h == c) {
            u64 *bp = __builtin_frame_address(0);
            pr_err("lockdep: recursive lock '%s' lock=%lx inner=%lx outer=%lx ret=%lx held=%u\n",
                   c->name, (u64)(uintptr_t)lock,
                   (u64)(uintptr_t)lock, (u64)(uintptr_t)st->held_lock[i],
                   (u64)(uintptr_t)__builtin_return_address(0), st->depth);
            for (int f = 0; f < 10 && bp; f++) {
                pr_err("lockdep: frame %d rbp=%lx ret=%lx\n", f,
                       (unsigned long)bp,
                       (unsigned long)bp[1]);
                if (bp[0] <= (u64)(uintptr_t)bp)
                    break;
                bp = (u64 *)(uintptr_t)bp[0];
            }
            panic("lockdep: recursive lock '%s'", c->name);
        }
        if (edge_test(c, h)) {
            path[path_len++] = c;
            if (cycle_exists(h, c, path, &path_len, 0)) {
                pr_err("lockdep: circular dependency involving '%s'\n", c->name);
                for (u32 k = 0; k < path_len; k++)
                    pr_err("lockdep:   %s\n", path[k]->name);
                panic("lockdep: circular dependency");
            }
            path_len = 0;
        }
        edge_set(h, c);
    }
    if (st->depth >= LOCKDEP_MAX_HELD)
        panic("lockdep: held stack overflow");
    st->held[st->depth] = c;
    st->held_lock[st->depth] = lock;
    st->depth++;
}

void lockdep_release(struct spinlock *lock)
{
    struct lock_class *c = lock->class;
    struct lockdep_cpu *st;

    if (!c || !percpu_ready())
        return;
    st = this_cpu_ptr(lockdep_state);
    if (!st->depth || st->held[st->depth - 1] != c)
        panic("lockdep: bad unlock order for '%s'", c->name);
    st->depth--;
}

void lockdep_dump(void)
{
    pr_info("lockdep: classes=%u\n", class_count);
    for (u32 i = 0; i < class_count; i++) {
        struct lock_class *c = &classes[i];

        pr_info("lockdep: [%u] %s uses=%u irq=%s%s\n", i, c->name, c->uses,
                c->irq_on ? "on" : "", c->irq_off ? "off" : "");
        for (u32 j = 0; j < class_count; j++) {
            if (!edge_test(c, &classes[j]))
                continue;
            pr_info("lockdep:     -> %s\n", classes[j].name);
        }
    }
}

#endif
