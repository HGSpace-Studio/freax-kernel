#include <freax/types.h>
#include <freax/pidns.h>
#include <freax/errno.h>
#include <freax/spinlock.h>

static struct pid_ns pidns_tab[PIDNS_MAX];
static struct spinlock pidns_lock = SPINLOCK_INITIALIZER("pidns");

struct pid_ns *pidns_create(struct pid_ns *parent)
{
    struct pid_ns *ns = NULL;
    u64 flags = spin_lock_irqsave(&pidns_lock);

    for (u32 i = 0; i < PIDNS_MAX; i++) {
        if (pidns_tab[i].used)
            continue;
        ns = &pidns_tab[i];
        for (u32 j = 0; j < PIDNS_MAP_SIZE; j++) {
            ns->map[j].global = 0;
            ns->map[j].local = 0;
        }
        ns->used = true;
        ns->id = i + 1;
        ns->refs = 1;
        ns->next_local = 1;
        ns->parent = parent;
        if (parent)
            parent->refs++;
        break;
    }
    spin_unlock_irqrestore(&pidns_lock, flags);
    return ns;
}

void pidns_get(struct pid_ns *ns)
{
    if (!ns)
        return;
    u64 flags = spin_lock_irqsave(&pidns_lock);
    ns->refs++;
    spin_unlock_irqrestore(&pidns_lock, flags);
}

void pidns_put(struct pid_ns *ns)
{
    u64 flags;

    if (!ns)
        return;
    flags = spin_lock_irqsave(&pidns_lock);
    while (ns && --ns->refs == 0) {
        struct pid_ns *parent = ns->parent;

        ns->used = false;
        ns->parent = NULL;
        ns = parent;
    }
    spin_unlock_irqrestore(&pidns_lock, flags);
}

pid_t pidns_register(struct pid_ns *ns, pid_t global)
{
    pid_t local = global;
    u64 flags;

    if (!ns)
        return global;
    flags = spin_lock_irqsave(&pidns_lock);
    for (struct pid_ns *cur = ns; cur; cur = cur->parent) {
        bool available = false;

        for (u32 i = 0; i < PIDNS_MAP_SIZE; i++) {
            if (!cur->map[i].global) {
                available = true;
                break;
            }
        }
        if (!available || cur->next_local > __INT_MAX__) {
            spin_unlock_irqrestore(&pidns_lock, flags);
            return -ENOSPC;
        }
    }
    for (struct pid_ns *cur = ns; cur; cur = cur->parent) {
        for (u32 i = 0; i < PIDNS_MAP_SIZE; i++) {
            if (cur->map[i].global)
                continue;
            cur->map[i].global = global;
            cur->map[i].local = (pid_t)cur->next_local++;
            if (cur == ns)
                local = cur->map[i].local;
            break;
        }
    }
    spin_unlock_irqrestore(&pidns_lock, flags);
    return local;
}

void pidns_unregister(struct pid_ns *ns, pid_t global)
{
    u64 flags;

    if (!ns)
        return;
    flags = spin_lock_irqsave(&pidns_lock);
    for (struct pid_ns *cur = ns; cur; cur = cur->parent) {
        for (u32 i = 0; i < PIDNS_MAP_SIZE; i++) {
            if (cur->map[i].global == global) {
                cur->map[i].global = 0;
                cur->map[i].local = 0;
                break;
            }
        }
    }
    spin_unlock_irqrestore(&pidns_lock, flags);
}

pid_t pidns_to_local(struct pid_ns *ns, pid_t global)
{
    pid_t local = global;
    u64 flags;

    if (!ns)
        return global;
    flags = spin_lock_irqsave(&pidns_lock);
    for (u32 i = 0; i < PIDNS_MAP_SIZE; i++) {
        if (ns->map[i].global == global) {
            local = ns->map[i].local;
            break;
        }
    }
    spin_unlock_irqrestore(&pidns_lock, flags);
    return local;
}

bool pidns_contains(struct pid_ns *ns, pid_t global)
{
    bool found = false;
    u64 flags;

    if (!ns)
        return true;
    flags = spin_lock_irqsave(&pidns_lock);
    for (u32 i = 0; i < PIDNS_MAP_SIZE; i++) {
        if (ns->map[i].global == global) {
            found = true;
            break;
        }
    }
    spin_unlock_irqrestore(&pidns_lock, flags);
    return found;
}

pid_t pidns_to_global(struct pid_ns *ns, pid_t local)
{
    pid_t global = local;
    u64 flags;

    if (!ns)
        return local;
    flags = spin_lock_irqsave(&pidns_lock);
    for (u32 i = 0; i < PIDNS_MAP_SIZE; i++) {
        if (ns->map[i].local == local) {
            global = ns->map[i].global;
            break;
        }
    }
    spin_unlock_irqrestore(&pidns_lock, flags);
    return global;
}

bool pidns_lookup_global(struct pid_ns *ns, pid_t local, pid_t *global)
{
    u64 flags;

    if (!global || local <= 0)
        return false;
    if (!ns) {
        *global = local;
        return true;
    }
    flags = spin_lock_irqsave(&pidns_lock);
    for (u32 i = 0; i < PIDNS_MAP_SIZE; i++) {
        if (ns->map[i].global && ns->map[i].local == local) {
            *global = ns->map[i].global;
            spin_unlock_irqrestore(&pidns_lock, flags);
            return true;
        }
    }
    spin_unlock_irqrestore(&pidns_lock, flags);
    return false;
}
