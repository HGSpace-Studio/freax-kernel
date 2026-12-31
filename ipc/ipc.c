#include <freax/types.h>
#include <freax/printk.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/spinlock.h>
#include <freax/sched.h>
#include <freax/wait.h>
#include <freax/fs.h>
#include <freax/mm.h>
#include <freax/mm_types.h>
#include <freax/time.h>
#include <freax/ipc.h>
#include <asm/pgtable.h>
#include <uapi/freax/syscall.h>

#define FX_IPC_UNIX_MAX     128
#define FX_IPC_STREAM_CAP   (1u << 20)
#define FX_IPC_DGRAM_SLOTS  64
#define FX_IPC_DGRAM_MAX    (4u << 20)
#define FX_IPC_DGRAM_QUEUE_MAX (8u << 20)
#define FX_IPC_PENDING_MAX  8
#define FX_IPC_SCM_SLOTS    8
#define FX_IPC_EVENTFD_MAX  128
#define FX_IPC_TIMERFD_MAX  64
#define FX_IPC_SIGNALFD_MAX 64
#define FX_IPC_SEM_MAX      16
#define FX_IPC_SEM_NAME     32
#define FX_IPC_IO_MAX       (1u << 20)

struct ipc_dgram {
    u32 len;
    u32 nfds;
    struct freax_fd **fds;
    s32 sender_pid;
    u32 sender_uid;
    u32 sender_gid;
    u8 *data;
};

static void dgram_clear(struct ipc_dgram *m)
{
    if (m && m->fds) {
        for (u32 i = 0; i < m->nfds; i++)
            fs_fd_export_put(m->fds[i]);
        kfree(m->fds);
    }
    if (m) {
        if (m->data)
            kfree(m->data);
        m->data = NULL;
        m->fds = NULL;
        m->nfds = 0;
        m->len = 0;
    }
}

struct ipc_scm {
    u32 nfds;
    struct freax_fd **fds;
    u64 start;  /* stream byte offset where this sendmsg began */
    u64 end;    /* stream byte offset after this sendmsg's data */
};

struct fx_unix {
    struct ipc_hdr hdr;
    int type;
    bool bound;
    bool listening;
    bool connected;
    bool peer_closed;
    bool passcred;
    char path[FX_UNIX_PATH_MAX];
    struct fx_unix *peer;
    struct wait_queue rd_wait;
    struct wait_queue wr_wait;
    struct wait_queue acc_wait;
    u8 *rbuf;
    u32 rcap;
    u32 rused;
    u32 rhead;
    u64 rtotal;
    u64 rread;
    struct ipc_dgram dq[FX_IPC_DGRAM_SLOTS];
    u32 dq_head;
    u32 dq_count;
    u32 dq_bytes;
    struct fx_unix *pending[FX_IPC_PENDING_MAX];
    u32 npending;
    /* Ancillary fd batches queued on this socket by SOCK_STREAM sendmsg. */
    struct ipc_scm scm_q[FX_IPC_SCM_SLOTS];
    u32 scm_head;
    u32 scm_count;
    bool scm_seen;
};

struct fx_eventfd {
    struct ipc_hdr hdr;
    u64 count;
    bool semaphore;
    struct wait_queue wait;
};

struct fx_timerfd {
    struct ipc_hdr hdr;
    u32 clockid;
    u64 interval_ns;
    u64 next_ns;
    bool armed;
};

struct fx_signalfd {
    struct ipc_hdr hdr;
    u32 mask;
};

struct fx_sem {
    struct ipc_hdr hdr;
    char name[FX_IPC_SEM_NAME];
    int value;
    struct wait_queue wait;
};

static struct spinlock ipc_lock = SPINLOCK_INITIALIZER("ipc");
static struct fx_unix unix_pool[FX_IPC_UNIX_MAX];
static struct fx_unix *unix_paths[FX_IPC_UNIX_MAX];
static struct fx_eventfd eventfd_pool[FX_IPC_EVENTFD_MAX];
static struct fx_timerfd timerfd_pool[FX_IPC_TIMERFD_MAX];
static struct fx_signalfd signalfd_pool[FX_IPC_SIGNALFD_MAX];
static struct fx_sem sem_pool[FX_IPC_SEM_MAX];
static bool shm_ready;

static struct fx_unix *unix_alloc_locked(int type)
{
    for (u32 i = 0; i < FX_IPC_UNIX_MAX; i++) {
        struct fx_unix *u = &unix_pool[i];

        if (u->hdr.used)
            continue;
        memset(u, 0, sizeof(*u));
        u->hdr.used = true;
        u->hdr.type = FX_IPC_UNIX;
        u->hdr.refs = 1;
        u->type = type;
        wait_queue_init(&u->rd_wait, "ipc-read");
        wait_queue_init(&u->wr_wait, "ipc-write");
        wait_queue_init(&u->acc_wait, "ipc-accept");
        return u;
    }
    return NULL;
}

static struct fx_unix *unix_alloc(int type)
{
    struct fx_unix *u;
    u64 flags = spin_lock_irqsave(&ipc_lock);

    u = unix_alloc_locked(type);
    spin_unlock_irqrestore(&ipc_lock, flags);
    return u;
}

static void unix_free_locked(struct fx_unix *u)
{
    struct fx_unix *peer;
    struct fx_unix *orphans[FX_IPC_PENDING_MAX];
    u32 norphans = 0;

    if (!u)
        return;
    for (u32 i = 0; i < u->npending; i++)
        orphans[norphans++] = u->pending[i];
    u->npending = 0;
    peer = u->peer;
    if (peer && peer->peer == u) {
        peer->peer = NULL;
        peer->peer_closed = true;
        wait_queue_wake_all(&peer->rd_wait);
        wait_queue_wake_all(&peer->wr_wait);
    }
    for (u32 i = 0; i < FX_IPC_UNIX_MAX; i++) {
        struct fx_unix *l = &unix_pool[i];

        if (!l->hdr.used || !l->npending)
            continue;
        for (u32 j = 0; j < l->npending; j++) {
            if (l->pending[j] != u)
                continue;
            for (u32 k = j + 1; k < l->npending; k++)
                l->pending[k - 1] = l->pending[k];
            l->npending--;
            break;
        }
    }
    for (u32 i = 0; i < FX_IPC_UNIX_MAX; i++)
        if (unix_paths[i] == u)
            unix_paths[i] = NULL;
    for (u32 i = 0; i < FX_IPC_DGRAM_SLOTS; i++)
        dgram_clear(&u->dq[i]);
    u->dq_count = 0;
    u->dq_head = 0;
    u->dq_bytes = 0;
    while (u->scm_count) {
        struct ipc_scm *m = &u->scm_q[u->scm_head % FX_IPC_SCM_SLOTS];

        if (m->fds) {
            for (u32 i = 0; i < m->nfds; i++)
                fs_fd_export_put(m->fds[i]);
            kfree(m->fds);
        }
        m->fds = NULL;
        m->nfds = 0;
        u->scm_head++;
        u->scm_count--;
    }
    u->scm_head = 0;
    if (u->rbuf)
        kfree(u->rbuf);
    u->rbuf = NULL;
    u->rcap = 0;
    u->rused = 0;
    u->rhead = 0;
    u->rtotal = 0;
    u->rread = 0;
    u->npending = 0;
    u->peer = NULL;
    u->bound = false;
    u->listening = false;
    u->connected = false;
    u->hdr.used = false;
    u->hdr.refs = 0;
    for (u32 i = 0; i < norphans; i++)
        unix_free_locked(orphans[i]);
}

static void unix_destroy(struct fx_unix *u)
{
    u64 flags = spin_lock_irqsave(&ipc_lock);

    unix_free_locked(u);
    spin_unlock_irqrestore(&ipc_lock, flags);
}

static struct fx_unix *unix_lookup_locked(const char *path)
{
    for (u32 i = 0; i < FX_IPC_UNIX_MAX; i++) {
        if (unix_paths[i] && !strcmp(unix_paths[i]->path, path))
            return unix_paths[i];
    }
    return NULL;
}

static int unix_path_add_locked(struct fx_unix *u, const char *path)
{
    if (unix_lookup_locked(path))
        return -EADDRINUSE;
    for (u32 i = 0; i < FX_IPC_UNIX_MAX; i++) {
        if (unix_paths[i])
            continue;
        strlcpy(u->path, path, sizeof(u->path));
        unix_paths[i] = u;
        u->bound = true;
        return 0;
    }
    return -ENOSPC;
}


static int unix_stream_push_msg(struct fx_unix *s, const void *buf,
                                usize len, struct freax_fd **fds, int nfds,
                                int status)
{
    const u8 *in = buf;
    usize done = 0;
    (void)in;
    u64 flags;
    struct fx_unix *peer = NULL;

    flags = spin_lock_irqsave(&ipc_lock);
    for (;;) {
        peer = s->peer;
        if (!peer || !s->connected) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return done ? (int)done : -ENOTCONN;
        }
        if (nfds > 0 && peer->scm_count >= FX_IPC_SCM_SLOTS) {
            if (status & FS_O_NONBLOCK) {
                spin_unlock_irqrestore(&ipc_lock, flags);
                return done ? (int)done : -EAGAIN;
            }
            if (sched_fatal_signal(sched_current()) || !sched_current()) {
                spin_unlock_irqrestore(&ipc_lock, flags);
                return done ? (int)done : -EINTR;
            }
            wait_sleep_locked_timeout(&s->wr_wait, &ipc_lock, &flags, 1);
            continue;
        }
        if (!peer->rbuf) {
            peer->rbuf = kmalloc(FX_IPC_STREAM_CAP);
            if (!peer->rbuf) {
                spin_unlock_irqrestore(&ipc_lock, flags);
                return done ? (int)done : -ENOMEM;
            }
            peer->rcap = FX_IPC_STREAM_CAP;
        }
        if (nfds > 0 && peer->rused + len > peer->rcap) {
            if (peer->peer_closed) {
                spin_unlock_irqrestore(&ipc_lock, flags);
                return done ? (int)done : -EPIPE;
            }
            if (status & FS_O_NONBLOCK) {
                spin_unlock_irqrestore(&ipc_lock, flags);
                return done ? (int)done : -EAGAIN;
            }
            if (sched_fatal_signal(sched_current()) || !sched_current()) {
                spin_unlock_irqrestore(&ipc_lock, flags);
                return done ? (int)done : -EINTR;
            }
            wait_sleep_locked_timeout(&s->wr_wait, &ipc_lock, &flags, 1);
            continue;
        }
        while (done < len && peer->rused < peer->rcap) {
            u32 idx = (peer->rhead + peer->rused) % peer->rcap;
            usize chunk = peer->rcap - idx;

            if (chunk > peer->rcap - peer->rused)
                chunk = peer->rcap - peer->rused;
            if (chunk > len - done)
                chunk = len - done;
            memcpy(peer->rbuf + idx, in + done, chunk);
            done += chunk;
            peer->rused += (u32)chunk;
        }
        if (done >= len) {
            u64 seg_start = peer->rtotal;

            peer->rtotal += done;
            if (nfds > 0 && fds) {
                struct ipc_scm *m =
                    &peer->scm_q[(peer->scm_head + peer->scm_count) %
                                 FX_IPC_SCM_SLOTS];

                m->fds = fds;
                m->nfds = (u32)nfds;
                m->start = seg_start;
                m->end = peer->rtotal;
                peer->scm_count++;
                peer->scm_seen = true;
            }
            break;
        }
        if (done > 0)
            wait_queue_wake_all(&peer->rd_wait);
        if (peer->peer_closed) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return done ? (int)done : -EPIPE;
        }
        if (status & FS_O_NONBLOCK) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return done ? (int)done : -EAGAIN;
        }
        if (sched_fatal_signal(sched_current()) || !sched_current()) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return done ? (int)done : -EINTR;
        }
        wait_sleep_locked_timeout(&s->wr_wait, &ipc_lock, &flags, 1);
    }
    wait_queue_wake_all(&peer->rd_wait);
    spin_unlock_irqrestore(&ipc_lock, flags);
    return (int)done;
}

static int unix_stream_push(struct fx_unix *s, const void *buf, usize len,
                            int status)
{
    return unix_stream_push_msg(s, buf, len, NULL, 0, status);
}

static int unix_stream_pull(struct fx_unix *s, void *buf, usize len, int status)
{
    u8 *out = buf;
    u64 flags;

    if (!len)
        return 0;
    flags = spin_lock_irqsave(&ipc_lock);
    for (;;) {
        if (s->rused) {
            usize n = len < s->rused ? len : s->rused;
            usize done = 0;

            while (done < n) {
                usize chunk = s->rcap - s->rhead;

                if (chunk > n - done)
                    chunk = n - done;
                memcpy(out + done, s->rbuf + s->rhead, chunk);
                s->rhead = (s->rhead + (u32)chunk) % s->rcap;
                done += chunk;
            }
            s->rused -= (u32)n;
            s->rread += n;
            wait_queue_wake_all(&s->wr_wait);
            spin_unlock_irqrestore(&ipc_lock, flags);
            return (int)n;
        }
        if (!s->peer || s->peer_closed) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return 0;
        }
        if (status & FS_O_NONBLOCK) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return -EAGAIN;
        }
        if (sched_fatal_signal(sched_current()) || !sched_current()) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return -EINTR;
        }
        wait_sleep_locked_timeout(&s->rd_wait, &ipc_lock, &flags, 1);
    }
}

/* Stream SCM_RIGHTS alignment: a recvmsg returns at most the data segment
 * belonging to the next queued ancillary batch, so handles never get paired
 * with the wrong message bytes. */
static usize unix_stream_recv_limit(struct fx_unix *u, usize maxlen,
                                    u64 *rbefore)
{
    u64 flags = spin_lock_irqsave(&ipc_lock);
    usize lim = maxlen;

    *rbefore = u->rread;
    if (u->scm_count) {
        struct ipc_scm *m = &u->scm_q[u->scm_head % FX_IPC_SCM_SLOTS];

        if (u->rread < m->start) {
            u64 gap = m->start - u->rread;

            if (gap < lim)
                lim = (usize)gap;
        } else if (u->rread < m->end) {
            u64 seg = m->end - u->rread;

            if (seg < lim)
                lim = (usize)seg;
        } else {
            lim = 0;
        }
    }
    spin_unlock_irqrestore(&ipc_lock, flags);
    return lim;
}

static void unix_stream_discard_scm(struct fx_unix *u)
{
    struct ipc_scm dropped[FX_IPC_SCM_SLOTS];
    u32 ndrop = 0;
    u64 flags = spin_lock_irqsave(&ipc_lock);

    while (u->scm_count) {
        struct ipc_scm *m = &u->scm_q[u->scm_head % FX_IPC_SCM_SLOTS];

        if (m->start == m->end) {
            if (u->rread <= m->start)
                break;
        } else if (u->rread <= m->start) {
            break;
        }
        dropped[ndrop++] = *m;
        m->fds = NULL;
        m->nfds = 0;
        u->scm_head++;
        u->scm_count--;
    }
    if (ndrop)
        wait_queue_wake_all(&u->wr_wait);
    spin_unlock_irqrestore(&ipc_lock, flags);
    for (u32 i = 0; i < ndrop; i++) {
        if (dropped[i].fds) {
            for (u32 j = 0; j < dropped[i].nfds; j++)
                fs_fd_export_put(dropped[i].fds[j]);
            kfree(dropped[i].fds);
        }
    }
}

static int unix_dgram_push_msg(struct fx_unix *s, const void *buf, usize len,
                               struct freax_fd **fds, int nfds, int status)
{
    u64 flags;
    struct fx_unix *peer;
    struct task *ct;
    u8 *copy = NULL;

    if (len > FX_IPC_DGRAM_MAX)
        return -EMSGSIZE;
    if (len) {
        copy = kmalloc(len);
        if (!copy)
            return -ENOMEM;
        memcpy(copy, buf, len);
    }
    flags = spin_lock_irqsave(&ipc_lock);
    for (;;) {
        peer = s->peer;
        if (!peer || !s->connected) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            if (copy)
                kfree(copy);
            return -ENOTCONN;
        }
        if (peer->dq_count < FX_IPC_DGRAM_SLOTS &&
            (u64)peer->dq_bytes + len <= FX_IPC_DGRAM_QUEUE_MAX) {
            u32 slot = (peer->dq_head + peer->dq_count) % FX_IPC_DGRAM_SLOTS;
            struct ipc_dgram *m = &peer->dq[slot];

            m->len = (u32)len;
            m->data = copy;
            copy = NULL;
            m->nfds = (u32)nfds;
            m->fds = fds;
            fds = NULL;
            ct = sched_current();
            m->sender_pid = ct ? ct->tgid : 0;
            m->sender_uid = ct ? ct->uid : 0;
            m->sender_gid = ct ? ct->gid : 0;
            peer->dq_count++;
            peer->dq_bytes += (u32)len;
            wait_queue_wake_all(&peer->rd_wait);
            spin_unlock_irqrestore(&ipc_lock, flags);
            return (int)len;
        }
        if (status & FS_O_NONBLOCK) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            if (copy)
                kfree(copy);
            if (fds) {
                for (int i = 0; i < nfds; i++)
                    fs_fd_export_put(fds[i]);
                kfree(fds);
            }
            return -EAGAIN;
        }
        if (sched_fatal_signal(sched_current()) || !sched_current()) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            if (copy)
                kfree(copy);
            if (fds) {
                for (int i = 0; i < nfds; i++)
                    fs_fd_export_put(fds[i]);
                kfree(fds);
            }
            return -EINTR;
        }
        wait_sleep_locked_timeout(&s->wr_wait, &ipc_lock, &flags, 1);
    }
}

static int unix_dgram_push(struct fx_unix *s, const void *buf, usize len,
                           int status)
{
    return unix_dgram_push_msg(s, buf, len, NULL, 0, status);
}

static int unix_dgram_pull_msg(struct fx_unix *s, void *buf, usize len,
                               int status, struct freax_fd ***out_fds,
                               int *out_nfds, s32 *spid, u32 *suid,
                               u32 *sgid)
{
    u64 flags;

    if (out_fds)
        *out_fds = NULL;
    if (out_nfds)
        *out_nfds = 0;
    flags = spin_lock_irqsave(&ipc_lock);
    for (;;) {
        if (s->dq_count) {
            struct ipc_dgram *m = &s->dq[s->dq_head];
            usize n = len < m->len ? len : m->len;

            if (n && m->data)
                memcpy(buf, m->data, n);
            if (out_fds) {
                *out_fds = m->fds;
                if (out_nfds)
                    *out_nfds = (int)m->nfds;
            } else if (m->fds) {
                for (u32 i = 0; i < m->nfds; i++)
                    fs_fd_export_put(m->fds[i]);
                kfree(m->fds);
            }
            if (spid)
                *spid = m->sender_pid;
            if (suid)
                *suid = m->sender_uid;
            if (sgid)
                *sgid = m->sender_gid;
            m->fds = NULL;
            m->nfds = 0;
            if (m->data)
                kfree(m->data);
            m->data = NULL;
            if (s->dq_bytes >= m->len)
                s->dq_bytes -= m->len;
            else
                s->dq_bytes = 0;
            m->len = 0;
            s->dq_head = (s->dq_head + 1) % FX_IPC_DGRAM_SLOTS;
            s->dq_count--;
            wait_queue_wake_all(&s->wr_wait);
            spin_unlock_irqrestore(&ipc_lock, flags);
            return (int)n;
        }
        if (!s->peer || s->peer_closed) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return 0;
        }
        if (status & FS_O_NONBLOCK) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return -EAGAIN;
        }
        if (sched_fatal_signal(sched_current()) || !sched_current()) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return -EINTR;
        }
        wait_sleep_locked_timeout(&s->rd_wait, &ipc_lock, &flags, 1);
    }
}

static int unix_dgram_pull(struct fx_unix *s, void *buf, usize len, int status)
{
    return unix_dgram_pull_msg(s, buf, len, status, NULL, NULL, NULL, NULL,
                               NULL);
}

static int unix_read(struct fx_unix *u, void *buf, usize len, int status)
{
    int r;
    struct task *ct = sched_current();

    if (!buf)
        return -EINVAL;
    if (u->type == FREAX_SOCK_DGRAM)
        return unix_dgram_pull(u, buf, len, status);
    r = unix_stream_pull(u, buf, len, status);
    if (r >= 0)
        unix_stream_discard_scm(u);
    (void)ct;
    return r;
}

static int unix_write(struct fx_unix *u, const void *buf, usize len, int status)
{
    int r;
    struct task *ct = sched_current();

    if (!buf)
        return -EINVAL;
    if (u->type == FREAX_SOCK_DGRAM)
        return unix_dgram_push(u, buf, len, status);
    r = unix_stream_push(u, buf, len, status);
    (void)ct;
    return r;
}

static int unix_poll(struct fx_unix *u)
{
    u64 flags = spin_lock_irqsave(&ipc_lock);
    int ready = 0;

    if (u->type == FREAX_SOCK_DGRAM)
        ready = u->dq_count > 0 || u->peer_closed;
    else if (u->listening)
        ready = u->npending > 0;
    else
        ready = u->rused > 0 || u->peer_closed;
    spin_unlock_irqrestore(&ipc_lock, flags);
    return ready;
}

static int eventfd_read(struct fx_eventfd *e, void *buf, usize len, int status)
{
    u64 value;
    u64 flags;

    if (!buf || len < sizeof(value))
        return -EINVAL;
    flags = spin_lock_irqsave(&ipc_lock);
    for (;;) {
        if (e->count)
            break;
        if (status & FS_O_NONBLOCK) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return -EAGAIN;
        }
        if (sched_fatal_signal(sched_current()) || !sched_current()) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return -EINTR;
        }
        wait_sleep_locked_timeout(&e->wait, &ipc_lock, &flags, 1);
    }
    value = e->count;
    if (e->semaphore)
        e->count--;
    else
        e->count = 0;
    spin_unlock_irqrestore(&ipc_lock, flags);
    memcpy(buf, &value, sizeof(value));
    return (int)sizeof(value);
}

static int eventfd_write(struct fx_eventfd *e, const void *buf, usize len)
{
    u64 value;
    u64 flags;

    if (!buf || len < sizeof(value))
        return -EINVAL;
    memcpy(&value, buf, sizeof(value));
    if (value == 0 || value == ~0ull)
        return -EINVAL;
    flags = spin_lock_irqsave(&ipc_lock);
    if (~0ull - e->count < value) {
        spin_unlock_irqrestore(&ipc_lock, flags);
        return -EAGAIN;
    }
    e->count += value;
    wait_queue_wake_all(&e->wait);
    spin_unlock_irqrestore(&ipc_lock, flags);
    return (int)sizeof(value);
}

static int eventfd_poll(struct fx_eventfd *e)
{
    u64 flags = spin_lock_irqsave(&ipc_lock);
    int ready = e->count > 0;

    spin_unlock_irqrestore(&ipc_lock, flags);
    return ready;
}

static u64 timerfd_now_ns(u32 clockid)
{
    if (clockid == FREAX_CLOCK_REALTIME) {
        u64 up = time_uptime_ns();

        return time_wall_unix() * NSEC_PER_SEC + up % NSEC_PER_SEC;
    }
    return time_uptime_ns();
}

static int timerfd_read(struct fx_timerfd *t, void *buf, usize len, int status)
{
    u64 flags;

    if (!buf || len < sizeof(u64))
        return -EINVAL;
    for (;;) {
        u64 now = timerfd_now_ns(t->clockid);

        flags = spin_lock_irqsave(&ipc_lock);
        if (t->armed && now >= t->next_ns) {
            u64 count = 1;
            u64 value;

            if (t->interval_ns) {
                count += (now - t->next_ns) / t->interval_ns;
                t->next_ns += count * t->interval_ns;
            } else {
                t->armed = false;
            }
            value = count;
            spin_unlock_irqrestore(&ipc_lock, flags);
            memcpy(buf, &value, sizeof(value));
            return (int)sizeof(value);
        }
        if (!t->armed || (status & FS_O_NONBLOCK)) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return -EAGAIN;
        }
        {
            u64 remain = t->next_ns - now;
            u64 ms = remain / NSEC_PER_MSEC;

            spin_unlock_irqrestore(&ipc_lock, flags);
            if (!ms)
                ms = 1;
            if (ms > 50)
                ms = 50;
            if (sched_fatal_signal(sched_current()) || !sched_current())
                return -EINTR;
            sched_sleep_ms(ms);
        }
    }
}

static int timerfd_poll(struct fx_timerfd *t)
{
    u64 flags = spin_lock_irqsave(&ipc_lock);
    int ready = t->armed && timerfd_now_ns(t->clockid) >= t->next_ns;

    spin_unlock_irqrestore(&ipc_lock, flags);
    return ready;
}

static int signalfd_read(struct fx_signalfd *s, void *buf, usize len, int status)
{
    struct task *t = sched_current();
    struct freax_siginfo info;

    if (!t)
        return -ESRCH;
    if (!buf || len < sizeof(info))
        return -EINVAL;
    for (;;) {
        u32 pend = __atomic_load_n(&t->sig_pending, __ATOMIC_ACQUIRE) & s->mask;

        if (pend) {
            int sig = 1;

            while (sig < 32 && !(pend & (1u << (u32)(sig - 1))))
                sig++;
            if (sig >= 32)
                return -EINVAL;
            __atomic_fetch_and(&t->sig_pending, ~(1u << (u32)(sig - 1)),
                               __ATOMIC_ACQ_REL);
            memset(&info, 0, sizeof(info));
            info.signo = sig;
            info.code = 1;
            memcpy(buf, &info, sizeof(info));
            return (int)sizeof(info);
        }
        if (status & FS_O_NONBLOCK)
            return -EAGAIN;
        if (sched_fatal_signal(t))
            return -EINTR;
        sched_sleep_ms(10);
    }
}

static int signalfd_poll(struct fx_signalfd *s)
{
    struct task *t = sched_current();

    if (!t)
        return 0;
    return (__atomic_load_n(&t->sig_pending, __ATOMIC_ACQUIRE) & s->mask) != 0;
}

void ipc_get(void *obj)
{
    struct ipc_hdr *h = obj;

    if (h)
        __atomic_add_fetch(&h->refs, 1, __ATOMIC_ACQ_REL);
}

void ipc_put(void *obj)
{
    struct ipc_hdr *h = obj;

    if (!h)
        return;
    if (__atomic_sub_fetch(&h->refs, 1, __ATOMIC_ACQ_REL))
        return;
    switch (h->type) {
    case FX_IPC_UNIX:
        unix_destroy((struct fx_unix *)h);
        break;
    case FX_IPC_EVENTFD:
        h->used = false;
        break;
    case FX_IPC_TIMERFD:
        h->used = false;
        break;
    case FX_IPC_SIGNALFD:
        h->used = false;
        break;
    case FX_IPC_EPOLL:
        lx_epoll_ipc_release(h);
        break;
    default:
        break;
    }
}

int ipc_read(void *obj, u32 type, void *buf, usize len, int status)
{
    switch (type) {
    case FX_IPC_UNIX:
        return unix_read(obj, buf, len, status);
    case FX_IPC_EVENTFD:
        return eventfd_read(obj, buf, len, status);
    case FX_IPC_TIMERFD:
        return timerfd_read(obj, buf, len, status);
    case FX_IPC_SIGNALFD:
        return signalfd_read(obj, buf, len, status);
    default:
        return -EBADF;
    }
}

int ipc_write(void *obj, u32 type, const void *buf, usize len, int status)
{
    switch (type) {
    case FX_IPC_UNIX:
        return unix_write(obj, buf, len, status);
    case FX_IPC_EVENTFD:
        return eventfd_write(obj, buf, len);
    default:
        return -EINVAL;
    }
}

int ipc_poll(void *obj, u32 type)
{
    switch (type) {
    case FX_IPC_UNIX:
        return unix_poll(obj);
    case FX_IPC_EVENTFD:
        return eventfd_poll(obj);
    case FX_IPC_TIMERFD:
        return timerfd_poll(obj);
    case FX_IPC_SIGNALFD:
        return signalfd_poll(obj);
    case FX_IPC_EPOLL:
        return lx_epoll_ipc_poll(obj);
    default:
        return 0;
    }
}

static long unix_new_fd(struct fx_unix *u)
{
    int fd = fs_fd_alloc_ipc(u, FX_IPC_UNIX, FS_O_CREAT, 0);

    if (fd < 0)
        ipc_put(u);
    return fd;
}

long sys_unix_socket(int type)
{
    struct fx_unix *u;

    if (type != FREAX_SOCK_STREAM && type != FREAX_SOCK_DGRAM)
        return -EINVAL;
    u = unix_alloc(type);
    if (!u)
        return -ENOSPC;
    return unix_new_fd(u);
}

long sys_unix_socketpair(int type, int *ufds)
{
    struct fx_unix *a;
    struct fx_unix *b;
    int fds[2];
    u64 flags;

    if (!ufds)
        return -EFAULT;
    if (type != FREAX_SOCK_STREAM && type != FREAX_SOCK_DGRAM)
        return -EINVAL;
    a = unix_alloc(type);
    if (!a)
        return -ENOSPC;
    b = unix_alloc(type);
    if (!b) {
        ipc_put(a);
        return -ENOSPC;
    }
    flags = spin_lock_irqsave(&ipc_lock);
    a->peer = b;
    b->peer = a;
    a->connected = true;
    b->connected = true;
    spin_unlock_irqrestore(&ipc_lock, flags);
    fds[0] = fs_fd_alloc_ipc(a, FX_IPC_UNIX, FS_O_CREAT, 0);
    if (fds[0] < 0) {
        ipc_put(b);
        ipc_put(a);
        return fds[0];
    }
    fds[1] = fs_fd_alloc_ipc(b, FX_IPC_UNIX, FS_O_CREAT, 0);
    if (fds[1] < 0) {
        fs_close(fds[0]);
        ipc_put(b);
        return fds[1];
    }
    if (copy_to_user(ufds, fds, sizeof(fds)) != 0) {
        fs_close(fds[0]);
        fs_close(fds[1]);
        return -EFAULT;
    }
    return 0;
}

long sys_unix_bind(int fd, const char *path)
{
    void *obj;
    struct fx_unix *u;
    u64 flags;
    int ret;

    if (!path || !path[0])
        return -EINVAL;
    if (strlen(path) >= FX_UNIX_PATH_MAX)
        return -ENAMETOOLONG;
    ret = fs_fd_ipc(fd, &obj, NULL, NULL);
    if (ret)
        return ret;
    u = obj;
    flags = spin_lock_irqsave(&ipc_lock);
    if (u->bound) {
        spin_unlock_irqrestore(&ipc_lock, flags);
        return -EINVAL;
    }
    ret = unix_path_add_locked(u, path);
    spin_unlock_irqrestore(&ipc_lock, flags);
    return ret;
}

long sys_unix_connect(int fd, const char *path)
{
    void *obj;
    struct fx_unix *u;
    struct fx_unix *lst;
    struct fx_unix *srv;
    u64 flags;
    int ret;

    if (!path || !path[0])
        return -EINVAL;
    ret = fs_fd_ipc(fd, &obj, NULL, NULL);
    if (ret)
        return ret;
    u = obj;
    flags = spin_lock_irqsave(&ipc_lock);
    if (u->connected || u->peer) {
        spin_unlock_irqrestore(&ipc_lock, flags);
        return -EISCONN;
    }
    lst = unix_lookup_locked(path);
    if (!lst || !lst->listening) {
        spin_unlock_irqrestore(&ipc_lock, flags);
        return -ECONNREFUSED;
    }
    if (lst->type != u->type) {
        spin_unlock_irqrestore(&ipc_lock, flags);
        return -EINVAL;
    }
    if (u->type == FREAX_SOCK_DGRAM) {
        u->peer = lst;
        if (!lst->peer)
            lst->peer = u;
        u->connected = true;
        spin_unlock_irqrestore(&ipc_lock, flags);
        return 0;
    }
    if (lst->npending >= FX_IPC_PENDING_MAX) {
        spin_unlock_irqrestore(&ipc_lock, flags);
        return -ENOSPC;
    }
    srv = unix_alloc_locked(FREAX_SOCK_STREAM);
    if (!srv) {
        spin_unlock_irqrestore(&ipc_lock, flags);
        return -ENOSPC;
    }
    srv->connected = true;
    u->connected = true;
    u->peer = srv;
    srv->peer = u;
    lst->pending[lst->npending++] = srv;
    wait_queue_wake_all(&lst->acc_wait);
    spin_unlock_irqrestore(&ipc_lock, flags);
    return 0;
}

long sys_unix_listen(int fd, int backlog)
{
    void *obj;
    struct fx_unix *u;
    u64 flags;
    int ret;

    (void)backlog;
    ret = fs_fd_ipc(fd, &obj, NULL, NULL);
    if (ret)
        return ret;
    u = obj;
    flags = spin_lock_irqsave(&ipc_lock);
    if (u->type != FREAX_SOCK_STREAM || !u->bound) {
        spin_unlock_irqrestore(&ipc_lock, flags);
        return -EINVAL;
    }
    u->listening = true;
    spin_unlock_irqrestore(&ipc_lock, flags);
    return 0;
}

long sys_unix_accept(int fd)
{
    void *obj;
    struct fx_unix *u;
    struct fx_unix *srv;
    int status;
    u64 flags;
    int ret;

    ret = fs_fd_ipc(fd, &obj, NULL, &status);
    if (ret)
        return ret;
    u = obj;
    flags = spin_lock_irqsave(&ipc_lock);
    for (;;) {
        if (!u->listening) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return -EINVAL;
        }
        if (u->npending) {
            srv = u->pending[0];
            for (u32 i = 1; i < u->npending; i++)
                u->pending[i - 1] = u->pending[i];
            u->npending--;
            spin_unlock_irqrestore(&ipc_lock, flags);
            ret = fs_fd_alloc_ipc(srv, FX_IPC_UNIX, FS_O_CREAT, 0);
            if (ret < 0)
                ipc_put(srv);
            return ret;
        }
        if (status & FS_O_NONBLOCK) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return -EAGAIN;
        }
        if (sched_fatal_signal(sched_current()) || !sched_current()) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return -EINTR;
        }
        wait_sleep_locked_timeout(&u->acc_wait, &ipc_lock, &flags, 1);
    }
}

long sys_unix_send(int fd, const void *ubuf, usize len)
{
    void *obj;
    u32 type;
    int status;
    u8 *kbuf;
    long ret;
    int rc;

    if (!ubuf)
        return -EFAULT;
    rc = fs_fd_ipc(fd, &obj, &type, &status);
    if (rc)
        return rc;
    if (type == FX_IPC_UNIX) {
        struct fx_unix *u = obj;
        if (u->type != FREAX_SOCK_DGRAM) {
            const usize chunk = 262144;
            usize done = 0;
            usize cap = len < chunk ? len : chunk;
            if (!len)
                return 0;
            kbuf = kmalloc(cap);
            if (!kbuf)
                return -ENOMEM;
            ret = 0;
            while (done < len) {
                usize n = len - done;
                if (n > chunk)
                    n = chunk;
                if (copy_from_user(kbuf,
                                   (const u8 *)ubuf + done, n) != 0) {
                    ret = done ? (long)done : -EFAULT;
                    break;
                }
                {
                    long r = unix_stream_push_msg(u, kbuf, n, NULL, 0,
                                                  status);
                    if (r < 0) {
                        ret = done ? (long)done : r;
                        break;
                    }
                    done += (usize)r;
                    if ((usize)r < n) {
                        ret = (long)done;
                        break;
                    }
                }
                ret = (long)done;
            }
            kfree(kbuf);
            return ret;
        }
    }
    if (len > FX_IPC_IO_MAX)
        return -EMSGSIZE;
    kbuf = kmalloc(len ? len : 1);
    if (!kbuf)
        return -ENOMEM;
    if (copy_from_user(kbuf, ubuf, len) != 0) {
        kfree(kbuf);
        return -EFAULT;
    }
    ret = ipc_write(obj, type, kbuf, len, status);
    kfree(kbuf);
    return ret;
}

int sys_unix_fd_writable(int fd)
{
    void *obj;
    u32 type;
    int rc;

    rc = fs_fd_ipc(fd, &obj, &type, NULL);
    if (rc || type != FX_IPC_UNIX)
        return 1;
    struct fx_unix *u = obj;
    u64 flags = spin_lock_irqsave(&ipc_lock);
    struct fx_unix *peer = u->peer;
    int ok = 1;
    if (!peer || peer->peer_closed) {
        ok = 0;
    } else if (u->type == FREAX_SOCK_DGRAM) {
        if (peer->dq_count >= FX_IPC_DGRAM_SLOTS ||
            peer->dq_bytes >= FX_IPC_DGRAM_QUEUE_MAX)
            ok = 0;
    } else if (peer->rbuf && peer->rused >= peer->rcap) {
        ok = 0;
    }
    spin_unlock_irqrestore(&ipc_lock, flags);
    return ok;
}

int sys_unix_fd_is_dgram(int fd)
{
    void *obj;
    u32 type;
    struct fx_unix *u;

    if (fs_fd_ipc(fd, &obj, &type, NULL) != 0 || type != FX_IPC_UNIX)
        return 0;
    u = obj;
    return u->type == FREAX_SOCK_DGRAM;
}

long sys_unix_recv(int fd, void *ubuf, usize len)
{
    void *obj;
    u32 type;
    int status;
    u8 *kbuf;
    long ret;
    int rc;

    if (!ubuf)
        return -EFAULT;
    if (len > FX_IPC_IO_MAX)
        len = FX_IPC_IO_MAX;
    rc = fs_fd_ipc(fd, &obj, &type, &status);
    if (rc)
        return rc;
    kbuf = kmalloc(len ? len : 1);
    if (!kbuf)
        return -ENOMEM;
    ret = ipc_read(obj, type, kbuf, len, status);
    if (ret > 0 && copy_to_user(ubuf, kbuf, (usize)ret) != 0)
        ret = -EFAULT;
    kfree(kbuf);
    return ret;
}

long sys_unix_send_msg(int fd, const void *kbuf, usize len,
                       struct freax_fd **fds, int nfds)
{
    void *obj;
    u32 type;
    int status;
    int rc;
    struct fx_unix *u;

    if (!kbuf && len)
        return -EFAULT;
    rc = fs_fd_ipc(fd, &obj, &type, &status);
    if (rc)
        return rc;
    if (type != FX_IPC_UNIX)
        return -EBADF;
    u = obj;
    if (u->type != FREAX_SOCK_DGRAM) {
        rc = unix_stream_push_msg(u, kbuf, len, fds, nfds, status);
        if (rc >= 0 && (usize)rc == len)
            return rc; /* ancillaries (if any) are now owned by the peer */
        if (fds) {
            for (int i = 0; i < nfds; i++)
                fs_fd_export_put(fds[i]);
            kfree(fds);
        }
        return rc;
    }
    return unix_dgram_push_msg(u, kbuf, len, fds, nfds, status);
}

long sys_unix_set_passcred(int fd, int on)
{
    void *obj;
    u32 type;
    int rc;
    struct fx_unix *u;

    rc = fs_fd_ipc(fd, &obj, &type, NULL);
    if (rc)
        return rc;
    if (type != FX_IPC_UNIX)
        return -EBADF;
    u = obj;
    u->passcred = on ? true : false;
    return 0;
}

int sys_unix_get_passcred(int fd)
{
    void *obj;
    u32 type;
    int rc;
    struct fx_unix *u;

    rc = fs_fd_ipc(fd, &obj, &type, NULL);
    if (rc)
        return rc;
    if (type != FX_IPC_UNIX)
        return -EBADF;
    u = obj;
    return u->passcred ? 1 : 0;
}

long sys_unix_recv_msg(int fd, void *kbuf, usize maxlen,
                       struct freax_fd ***out_fds, int *out_nfds,
                       s32 *spid, u32 *suid, u32 *sgid, int *passcred)
{
    void *obj;
    u32 type;
    int status;
    int rc;
    struct fx_unix *u;

    if (!kbuf && maxlen)
        return -EFAULT;
    rc = fs_fd_ipc(fd, &obj, &type, &status);
    if (rc)
        return rc;
    if (type != FX_IPC_UNIX)
        return -EBADF;
    u = obj;
    if (passcred)
        *passcred = u->passcred ? 1 : 0;
    if (u->type != FREAX_SOCK_DGRAM) {
        int r;

        if (out_fds)
            *out_fds = NULL;
        if (out_nfds)
            *out_nfds = 0;
        if (spid)
            *spid = 0;
        if (suid)
            *suid = 0;
        if (sgid)
            *sgid = 0;
        {
            u64 rbefore = 0;
            usize lim = unix_stream_recv_limit(u, maxlen, &rbefore);

            r = unix_stream_pull(u, kbuf, lim, status);
            if (r >= 0) {
                u64 flags = spin_lock_irqsave(&ipc_lock);

                if (u->scm_count) {
                    struct ipc_scm *m =
                        &u->scm_q[u->scm_head % FX_IPC_SCM_SLOTS];
                    bool got = (m->start == m->end) ?
                               (rbefore == m->start) :
                               (rbefore < m->end && u->rread > m->start);

                    if (got) {
                        if (out_fds)
                            *out_fds = m->fds;
                        else if (m->fds) {
                            for (u32 i = 0; i < m->nfds; i++)
                                fs_fd_export_put(m->fds[i]);
                            kfree(m->fds);
                        }
                        if (out_nfds)
                            *out_nfds = (int)m->nfds;
                        m->fds = NULL;
                        m->nfds = 0;
                        u->scm_head++;
                        u->scm_count--;
                        wait_queue_wake_all(&u->wr_wait);
                    }
                }
                spin_unlock_irqrestore(&ipc_lock, flags);
            }
        }
        return r;
    }
    return unix_dgram_pull_msg(u, kbuf, maxlen, status, out_fds, out_nfds,
                               spid, suid, sgid);
}

long sys_unix_unlink(const char *path)
{
    struct fx_unix *u = NULL;
    u64 flags;

    if (!path || !path[0])
        return -EINVAL;
    flags = spin_lock_irqsave(&ipc_lock);
    for (u32 i = 0; i < FX_IPC_UNIX_MAX; i++) {
        if (!unix_paths[i] || strcmp(unix_paths[i]->path, path))
            continue;
        u = unix_paths[i];
        unix_paths[i] = NULL;
        break;
    }
    if (u) {
        u->bound = false;
        u->listening = false;
        u->path[0] = 0;
    }
    spin_unlock_irqrestore(&ipc_lock, flags);
    return u ? 0 : -ENOENT;
}

long sys_eventfd(int initval, int flags)
{
    struct fx_eventfd *e = NULL;
    u64 irq;
    int fd;

    if (initval < 0)
        return -EINVAL;
    if (flags & ~(FX_EFD_NONBLOCK | FX_EFD_SEMAPHORE))
        return -EINVAL;
    irq = spin_lock_irqsave(&ipc_lock);
    for (u32 i = 0; i < FX_IPC_EVENTFD_MAX; i++) {
        if (eventfd_pool[i].hdr.used)
            continue;
        e = &eventfd_pool[i];
        memset(e, 0, sizeof(*e));
        e->hdr.used = true;
        e->hdr.type = FX_IPC_EVENTFD;
        e->hdr.refs = 1;
        e->count = (u64)initval;
        e->semaphore = (flags & FX_EFD_SEMAPHORE) != 0;
        wait_queue_init(&e->wait, "eventfd");
        break;
    }
    spin_unlock_irqrestore(&ipc_lock, irq);
    if (!e)
        return -ENOSPC;
    fd = fs_fd_alloc_ipc(e, FX_IPC_EVENTFD, FS_O_CREAT,
                         (flags & FX_EFD_NONBLOCK) ? FS_O_NONBLOCK : 0);
    if (fd < 0)
        ipc_put(e);
    return fd;
}

long sys_timerfd_create(int clockid, int flags)
{
    struct fx_timerfd *t = NULL;
    u64 irq;
    int fd;

    if (clockid != FREAX_CLOCK_MONOTONIC && clockid != FREAX_CLOCK_REALTIME)
        return -EINVAL;
    if (flags & ~FX_TFD_NONBLOCK)
        return -EINVAL;
    irq = spin_lock_irqsave(&ipc_lock);
    for (u32 i = 0; i < FX_IPC_TIMERFD_MAX; i++) {
        if (timerfd_pool[i].hdr.used)
            continue;
        t = &timerfd_pool[i];
        memset(t, 0, sizeof(*t));
        t->hdr.used = true;
        t->hdr.type = FX_IPC_TIMERFD;
        t->hdr.refs = 1;
        t->clockid = (u32)clockid;
        break;
    }
    spin_unlock_irqrestore(&ipc_lock, irq);
    if (!t)
        return -ENOSPC;
    fd = fs_fd_alloc_ipc(t, FX_IPC_TIMERFD, FS_O_CREAT,
                         (flags & FX_TFD_NONBLOCK) ? FS_O_NONBLOCK : 0);
    if (fd < 0)
        ipc_put(t);
    return fd;
}

long sys_timerfd_settime_abs(int fd, int flags, u64 value_ns,
                            u64 interval_ns)
{
    void *obj;
    struct fx_timerfd *t;
    u64 irq;
    int rc;

    rc = fs_fd_ipc(fd, &obj, NULL, NULL);
    if (rc)
        return rc;
    t = obj;
    if (!obj)
        return -EBADF;
    irq = spin_lock_irqsave(&ipc_lock);
    if (!value_ns) {
        t->armed = false;
        t->next_ns = 0;
        t->interval_ns = interval_ns;
    } else {
        u64 now = timerfd_now_ns(t->clockid);

        t->interval_ns = interval_ns;
        if (flags & 1) /* TFD_TIMER_ABSTIME */
            t->next_ns = value_ns;
        else
            t->next_ns = now + value_ns;
        t->armed = true;
    }
    spin_unlock_irqrestore(&ipc_lock, irq);
    return 0;
}

long sys_timerfd_settime(int fd, u64 initial_ns, u64 interval_ns)
{
    return sys_timerfd_settime_abs(fd, 0, initial_ns, interval_ns);
}

long sys_timerfd_gettime_ns(int fd, u64 *remaining_ns, u64 *interval_ns)
{
    void *obj;
    struct fx_timerfd *t;
    u64 rem = 0;
    u64 now;
    int rc;

    rc = fs_fd_ipc(fd, &obj, NULL, NULL);
    if (rc)
        return rc;
    t = obj;
    if (!obj)
        return -EBADF;
    now = timerfd_now_ns(t->clockid);
    if (t->armed && t->next_ns > now)
        rem = t->next_ns - now;
    if (remaining_ns)
        *remaining_ns = rem;
    if (interval_ns)
        *interval_ns = t->interval_ns;
    return 0;
}

long sys_timerfd_gettime(int fd, u64 *remaining_ns, u64 *interval_ns)
{
    u64 rem = 0;
    u64 interval = 0;
    int rc = sys_timerfd_gettime_ns(fd, &rem, &interval);

    if (rc)
        return rc;
    if (remaining_ns && copy_to_user(remaining_ns, &rem, sizeof(rem)) != 0)
        return -EFAULT;
    if (interval_ns && copy_to_user(interval_ns, &interval, sizeof(interval)) != 0)
        return -EFAULT;
    return 0;
}

long sys_signalfd(int mask, int flags)
{
    struct fx_signalfd *s = NULL;
    u64 irq;
    int fd;

    if (mask < 0 || (mask & ~0x7fffffffu))
        return -EINVAL;
    if (flags & ~FX_SFD_NONBLOCK)
        return -EINVAL;
    irq = spin_lock_irqsave(&ipc_lock);
    for (u32 i = 0; i < FX_IPC_SIGNALFD_MAX; i++) {
        if (signalfd_pool[i].hdr.used)
            continue;
        s = &signalfd_pool[i];
        memset(s, 0, sizeof(*s));
        s->hdr.used = true;
        s->hdr.type = FX_IPC_SIGNALFD;
        s->hdr.refs = 1;
        s->mask = (u32)mask;
        break;
    }
    spin_unlock_irqrestore(&ipc_lock, irq);
    if (!s)
        return -ENOSPC;
    fd = fs_fd_alloc_ipc(s, FX_IPC_SIGNALFD, FS_O_CREAT,
                         (flags & FX_SFD_NONBLOCK) ? FS_O_NONBLOCK : 0);
    if (fd < 0)
        ipc_put(s);
    return fd;
}

static void shm_ensure(void)
{
    usize size = 0;
    u32 type = 0;

    if (shm_ready)
        return;
    if (fs_stat("/dev/shm", &size, &type) != 0)
        (void)fs_mkdir("/dev/shm");
    (void)ramfs_mount_at("/dev/shm", 01777);
    shm_ready = true;
}

static int shm_path(const char *name, char *out, usize cap)
{
    const char *n = name;
    usize len;

    while (*n == '/')
        n++;
    len = strlen(n);
    if (!len || len >= FX_SHM_PATH_MAX)
        return -EINVAL;
    if (strchr(n, '/'))
        return -EINVAL;
    if (snprintf(out, cap, "/dev/shm/%s", n) <= 0)
        return -ENAMETOOLONG;
    return 0;
}

long sys_shm_open(const char *name, int flags)
{
    char path[FS_PATH_MAX];
    usize size = 0;
    u32 type = 0;
    int ret;

    if (!name)
        return -EINVAL;
    if (flags & ~(FX_SHM_CREAT | FX_SHM_EXCL))
        return -EINVAL;
    shm_ensure();
    ret = shm_path(name, path, sizeof(path));
    if (ret)
        return ret;
    if (fs_stat(path, &size, &type) == 0) {
        if (flags & FX_SHM_EXCL)
            return -EEXIST;
        return fs_open(path, (flags & FX_SHM_CREAT) ? FS_O_WRONLY : FS_O_RDONLY);
    }
    if (!(flags & FX_SHM_CREAT))
        return -ENOENT;
    return fs_open(path, FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
}

#define FX_SHM_MAX 16
#define FX_SHM_NAME 48
#define FX_SHM_LIMIT (64ull << 20)

struct fx_shm_obj {
    bool used;
    bool named;
    char name[FX_SHM_NAME];
    u64 size;
    u32 npages;
    struct page **pages;
};

static struct spinlock shm_lock = SPINLOCK_INITIALIZER("fxshm");
static struct fx_shm_obj shm_objs[FX_SHM_MAX];

static struct fx_shm_obj *shm_lookup(const char *name)
{
    if (!name)
        return NULL;
    while (*name == '/')
        name++;
    for (u32 i = 0; i < FX_SHM_MAX; i++)
        if (shm_objs[i].used && shm_objs[i].named &&
            !strcmp(shm_objs[i].name, name))
            return &shm_objs[i];
    return NULL;
}

static void shm_free_locked(struct fx_shm_obj *o)
{
    if (!o)
        return;
    for (u32 i = 0; i < o->npages; i++)
        if (o->pages[i])
            free_page(o->pages[i]);
    kfree(o->pages);
    memset(o, 0, sizeof(*o));
}

void fx_shm_gc(void)
{
    u64 flags = spin_lock_irqsave(&shm_lock);

    for (u32 i = 0; i < FX_SHM_MAX; i++) {
        struct fx_shm_obj *o = &shm_objs[i];
        bool release = true;

        if (!o->used || o->named)
            continue;
        for (u32 p = 0; p < o->npages; p++)
            if (o->pages[p] && o->pages[p]->refcount > 1)
                release = false;
        if (release)
            shm_free_locked(o);
    }
    spin_unlock_irqrestore(&shm_lock, flags);
}

long sys_shm_attach(const char *name, u64 size, u32 prot)
{
    struct task *t = sched_current();
    struct fx_shm_obj *o;
    char key[FX_SHM_NAME];
    u64 flags;
    u32 npages;
    u32 i;

    if (!t || !t->mm || !name || !name[0] || size == 0 || size > FX_SHM_LIMIT)
        return -EINVAL;
    if (prot & ~(FREAX_PROT_READ | FREAX_PROT_WRITE | FREAX_PROT_EXEC))
        return -EINVAL;
    while (*name == '/')
        name++;
    if (strlen(name) >= FX_SHM_NAME)
        return -ENAMETOOLONG;
    strlcpy(key, name, sizeof(key));
    npages = (u32)((size + PAGE_SIZE - 1) / PAGE_SIZE);
    flags = spin_lock_irqsave(&shm_lock);
    o = shm_lookup(key);
    spin_unlock_irqrestore(&shm_lock, flags);
    if (!o) {
        struct fx_shm_obj *cand = NULL;
        struct page **pages = kmalloc((usize)npages * sizeof(*pages));

        if (!pages)
            return -ENOMEM;
        memset(pages, 0, (usize)npages * sizeof(*pages));
        for (i = 0; i < npages; i++) {
            pages[i] = alloc_zeroed_page(MIGRATE_UNMOVABLE);
            if (!pages[i]) {
                for (u32 k = 0; k < i; k++)
                    free_page(pages[k]);
                kfree(pages);
                return -ENOMEM;
            }
        }
        flags = spin_lock_irqsave(&shm_lock);
        for (i = 0; i < FX_SHM_MAX; i++)
            if (!shm_objs[i].used) {
                cand = &shm_objs[i];
                break;
            }
        if (!cand) {
            spin_unlock_irqrestore(&shm_lock, flags);
            for (i = 0; i < npages; i++)
                free_page(pages[i]);
            kfree(pages);
            return -ENOSPC;
        }
        memset(cand, 0, sizeof(*cand));
        cand->used = 1;
        cand->named = 1;
        strlcpy(cand->name, key, sizeof(cand->name));
        cand->size = (u64)npages * PAGE_SIZE;
        cand->npages = npages;
        cand->pages = pages;
        o = cand;
        spin_unlock_irqrestore(&shm_lock, flags);
    }
    if (size > o->size)
        return -EINVAL;
    u64 addr = mm_mmap(t->mm, 0, o->size, prot, 0);

    if (!addr)
        return -ENOMEM;
    for (i = 0; i < o->npages; i++) {
        u64 pte = (prot & FREAX_PROT_WRITE) ? PTE_WRITABLE : 0;

        get_page(o->pages[i]);
        if (!mm_map_page(t->mm, addr + (u64)i * PAGE_SIZE,
                         __pa(page_address(o->pages[i])), pte)) {
            put_page(o->pages[i]);
            mm_munmap(t->mm, addr, o->size);
            return -ENOMEM;
        }
    }
    return (long)addr;
}

long sys_ftruncate(int fd, u64 size)
{
    if (size > FS_FILE_MAX)
        return -EFBIG;
    return fs_fd_truncate(fd, (usize)size);
}

long sys_shm_unlink(const char *name)
{
    char path[FS_PATH_MAX];
    int ret;

    if (!name)
        return -EINVAL;
    ret = shm_path(name, path, sizeof(path));
    if (ret)
        return ret;
    return fs_unlink(path);
}

static struct fx_sem *sem_lookup_name(const char *name)
{
    for (u32 i = 0; i < FX_IPC_SEM_MAX; i++) {
        if (sem_pool[i].hdr.used && sem_pool[i].name[0] &&
            !strcmp(sem_pool[i].name, name))
            return &sem_pool[i];
    }
    return NULL;
}

static struct fx_sem *sem_lookup_handle(int handle)
{
    if (handle < 0 || handle >= FX_IPC_SEM_MAX)
        return NULL;
    if (!sem_pool[handle].hdr.used)
        return NULL;
    return &sem_pool[handle];
}

long sys_sem_open(const char *name, int initial)
{
    const char *n = name;
    struct fx_sem *s;
    u64 flags;
    int handle = -1;

    if (!name || initial < 0)
        return -EINVAL;
    while (*n == '/')
        n++;
    if (!n[0] || strlen(n) >= FX_IPC_SEM_NAME || strchr(n, '/'))
        return -EINVAL;
    flags = spin_lock_irqsave(&ipc_lock);
    s = sem_lookup_name(n);
    if (s) {
        for (u32 i = 0; i < FX_IPC_SEM_MAX; i++)
            if (&sem_pool[i] == s)
                handle = (int)i;
    } else {
        for (u32 i = 0; i < FX_IPC_SEM_MAX; i++) {
            if (sem_pool[i].hdr.used)
                continue;
            s = &sem_pool[i];
            memset(s, 0, sizeof(*s));
            s->hdr.used = true;
            s->hdr.type = 0;
            s->hdr.refs = 1;
            strlcpy(s->name, n, sizeof(s->name));
            s->value = initial;
            wait_queue_init(&s->wait, "sem");
            handle = (int)i;
            break;
        }
    }
    spin_unlock_irqrestore(&ipc_lock, flags);
    return handle < 0 ? -ENOSPC : handle;
}

long sys_sem_wait(int handle)
{
    struct fx_sem *s;
    u64 flags;

    flags = spin_lock_irqsave(&ipc_lock);
    s = sem_lookup_handle(handle);
    if (!s) {
        spin_unlock_irqrestore(&ipc_lock, flags);
        return -EINVAL;
    }
    while (s->value <= 0) {
        if (sched_fatal_signal(sched_current()) || !sched_current()) {
            spin_unlock_irqrestore(&ipc_lock, flags);
            return -EINTR;
        }
        wait_sleep_locked_timeout(&s->wait, &ipc_lock, &flags, 1);
    }
    s->value--;
    spin_unlock_irqrestore(&ipc_lock, flags);
    return 0;
}

long sys_sem_trywait(int handle)
{
    struct fx_sem *s;
    u64 flags;

    flags = spin_lock_irqsave(&ipc_lock);
    s = sem_lookup_handle(handle);
    if (!s) {
        spin_unlock_irqrestore(&ipc_lock, flags);
        return -EINVAL;
    }
    if (s->value <= 0) {
        spin_unlock_irqrestore(&ipc_lock, flags);
        return -EAGAIN;
    }
    s->value--;
    spin_unlock_irqrestore(&ipc_lock, flags);
    return 0;
}

long sys_sem_post(int handle)
{
    struct fx_sem *s;
    u64 flags;

    flags = spin_lock_irqsave(&ipc_lock);
    s = sem_lookup_handle(handle);
    if (!s) {
        spin_unlock_irqrestore(&ipc_lock, flags);
        return -EINVAL;
    }
    s->value++;
    wait_queue_wake_all(&s->wait);
    spin_unlock_irqrestore(&ipc_lock, flags);
    return 0;
}

long sys_sem_unlink(const char *name)
{
    const char *n = name;
    struct fx_sem *s;
    u64 flags;
    int ret = -ENOENT;

    if (!name)
        return -EINVAL;
    while (*n == '/')
        n++;
    flags = spin_lock_irqsave(&ipc_lock);
    s = sem_lookup_name(n);
    if (s) {
        s->name[0] = 0;
        ret = 0;
    }
    spin_unlock_irqrestore(&ipc_lock, flags);
    return ret;
}

int sys_unix_debug_desc(void *obj, char *buf, usize cap)
{
    struct fx_unix *u = obj;

    if (!u || !buf || !cap)
        return 0;
    return snprintf(buf, cap, "t=%d ru=%u dq=%u li=%d conn=%d pc=%d",
                    u->type, u->rused, u->dq_count, u->listening ? 1 : 0,
                    u->connected ? 1 : 0, u->peer_closed ? 1 : 0);
}
