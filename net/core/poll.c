#include <freax/net.h>
#include <freax/fs.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/sched.h>
#include <freax/time.h>

#define FX_EPOLL_MAX   16
#define FX_EPOLL_ENT   32
#define FX_EPOLL_BASE  0x8000

struct epoll_entry {
    long handle;
    u32 events;
};

struct epoll_set {
    bool used;
    pid_t owner;
    u32 count;
    struct epoll_entry entries[FX_EPOLL_ENT];
};

static struct epoll_set epoll_sets[FX_EPOLL_MAX];

bool fx_epoll_handle(int ep)
{
    u32 idx;

    if (ep < FX_EPOLL_BASE)
        return false;
    idx = (u32)(ep - FX_EPOLL_BASE);
    return idx < FX_EPOLL_MAX && epoll_sets[idx].used;
}

int fx_epoll_close(int ep)
{
    if (!fx_epoll_handle(ep))
        return -EBADF;
    memset(&epoll_sets[(u32)(ep - FX_EPOLL_BASE)], 0,
           sizeof(epoll_sets[0]));
    return 0;
}

int fx_epoll_create(int flags)
{
    struct task *t = sched_current();

    (void)flags;
    for (u32 i = 0; i < FX_EPOLL_MAX; i++) {
        if (epoll_sets[i].used)
            continue;
        memset(&epoll_sets[i], 0, sizeof(epoll_sets[i]));
        epoll_sets[i].used = true;
        epoll_sets[i].owner = t ? t->tgid : 0;
        return (int)(FX_EPOLL_BASE + i);
    }
    return -ENOSPC;
}

int fx_epoll_ctl(int ep, int op, long handle, u32 events)
{
    struct epoll_set *set;

    if (!fx_epoll_handle(ep))
        return -EBADF;
    set = &epoll_sets[(u32)(ep - FX_EPOLL_BASE)];
    for (u32 i = 0; i < set->count; i++) {
        if (set->entries[i].handle != handle)
            continue;
        if (op == 1)
            return -EEXIST;
        if (op == 2) {
            for (u32 j = i + 1; j < set->count; j++)
                set->entries[j - 1] = set->entries[j];
            set->count--;
            return 0;
        }
        if (op == 3) {
            set->entries[i].events = events;
            return 0;
        }
        return -EINVAL;
    }
    if (op != 1)
        return -ENOENT;
    if (set->count >= FX_EPOLL_ENT)
        return -ENOSPC;
    set->entries[set->count].handle = handle;
    set->entries[set->count].events = events;
    set->count++;
    return 0;
}

u32 fx_handle_ready(long handle)
{
    if (handle >= 0 && handle < FS_MAX_FDS) {
        int r = fs_poll((int)handle);

        if (r < 0)
            return FX_EPOLLERR;
        return r ? FX_EPOLLIN : 0;
    }
    if (sys_socket_handle(handle)) {
        u32 revents = 0;

        if (sys_socket_ready(handle, &revents) != 0)
            return FX_EPOLLERR;
        return revents;
    }
    return FX_EPOLLERR;
}

int fx_epoll_wait(int ep, struct fx_epoll_event *events, int maxevents,
                  int timeout_ms)
{
    struct epoll_set *set;
    u64 deadline = 0;

    if (!fx_epoll_handle(ep) || !events || maxevents <= 0)
        return -EINVAL;
    set = &epoll_sets[(u32)(ep - FX_EPOLL_BASE)];
    if (timeout_ms > 0)
        deadline = time_uptime_ms() + (u64)timeout_ms;
    for (;;) {
        int n = 0;

        for (u32 i = 0; i < set->count && n < maxevents; i++) {
            u32 ready = fx_handle_ready(set->entries[i].handle) &
                        (set->entries[i].events | FX_EPOLLERR | FX_EPOLLHUP);

            if (!ready)
                continue;
            events[n].events = ready;
            events[n].pad = 0;
            events[n].data = (u64)set->entries[i].handle;
            n++;
        }
        if (n)
            return n;
        if (timeout_ms == 0 || (deadline && time_uptime_ms() >= deadline))
            return 0;
        sched_sleep_ms(1);
        net_poll();
    }
}

void fx_epoll_release_pid(pid_t pid)
{
    for (u32 i = 0; i < FX_EPOLL_MAX; i++) {
        if (!epoll_sets[i].used || epoll_sets[i].owner != pid)
            continue;
        memset(&epoll_sets[i], 0, sizeof(epoll_sets[i]));
    }
}