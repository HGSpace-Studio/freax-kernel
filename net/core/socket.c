#include <freax/net.h>
#include <freax/ipc.h>
#include <freax/sched.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/mm.h>
#include <freax/filter.h>
#include <freax/security.h>
#include <freax/time.h>
#include <freax/printk.h>
#include <uapi/freax/syscall.h>

#define KSOCK_MAX 64
#define KSOCK_IO_MAX 4096

struct ksock {
    bool used;
    pid_t owner;
    int type;
    u16 lport;
    u32 peer_ip;
    u16 peer_port;
    int tcp_conn;
    int listen_id;
    bool bound;
    bool connected;
    u32 rcvtimeo_ms;
    u32 sndtimeo_ms;
    bool nonblocking;
    bool connecting;
    int connect_err;
    bool shut_rd;
    bool shut_wr;
    struct fx_filter *filter;
};

static struct ksock ksock_table[KSOCK_MAX];

static struct ksock *ksock_get(long handle)
{
    u32 idx;

    if (handle < (long)FREAX_SOCKET_BASE || !sched_current())
        return NULL;
    idx = (u32)(handle - (long)FREAX_SOCKET_BASE);
    if (idx >= KSOCK_MAX)
        return NULL;
    if (!ksock_table[idx].used)
        return NULL;
    if (ksock_table[idx].owner != sched_current()->tgid)
        return NULL;
    return &ksock_table[idx];
}

static void ksock_sync_connect(struct ksock *s)
{
    int err = 0;
    int st;

    if (!s || !s->connecting)
        return;
    st = tcp_connect_status(s->tcp_conn, &err);
    if (st == 0)
        return;
    s->connecting = false;
    if (st > 0) {
        s->connected = true;
        s->connect_err = 0;
    } else {
        s->connected = false;
        s->connect_err = err ? err : -ECONNREFUSED;
        s->tcp_conn = -1;
    }
}

static long ksock_alloc(int type)
{
    for (int i = 0; i < KSOCK_MAX; i++) {
        struct ksock *s = &ksock_table[i];

        if (s->used)
            continue;
        memset(s, 0, sizeof(*s));
        s->used = true;
        s->owner = sched_current()->tgid;
        s->type = type;
        s->tcp_conn = -1;
        s->listen_id = -1;
        return (long)FREAX_SOCKET_BASE + i;
    }
    return -ENOSPC;
}

long sys_setsockopt(long handle, int level, int optname,
                    const void *uval, int len)
{
    struct ksock *s = ksock_get(handle);
    u32 val;

    if (!s)
        return -EBADF;
    if (level != FX_SOL_SOCKET)
        return -ENOPROTOOPT;
    if (optname != FX_SO_RCVTIMEO && optname != FX_SO_SNDTIMEO)
        return -ENOPROTOOPT;
    if (!uval || len < (int)sizeof(u32))
        return -EINVAL;
    if (copy_from_user(&val, uval, sizeof(val)) != 0)
        return -EFAULT;
    if (optname == FX_SO_RCVTIMEO)
        s->rcvtimeo_ms = val;
    else
        s->sndtimeo_ms = val;
    return 0;
}

long sys_getsockopt(long handle, int level, int optname, void *uval, int *ulen)
{
    struct ksock *s = ksock_get(handle);
    u32 val;

    if (!s)
        return -EBADF;
    if (!uval || !ulen)
        return -EFAULT;
    if (level != FX_SOL_SOCKET)
        return -ENOPROTOOPT;
    if (optname == FX_SO_TYPE)
        val = (u32)s->type;
    else if (optname == FX_SO_ERROR) {
        ksock_sync_connect(s);
        val = (u32)(s->connect_err < 0 ? -s->connect_err : 0);
        s->connect_err = 0;
    } else if (optname == FX_SO_RCVTIMEO)
        val = s->rcvtimeo_ms;
    else if (optname == FX_SO_SNDTIMEO)
        val = s->sndtimeo_ms;
    else
        return -ENOPROTOOPT;
    if (copy_to_user(uval, &val, sizeof(val)) != 0)
        return -EFAULT;
    if (copy_to_user(ulen, &(int){ (int)sizeof(val) }, sizeof(int)) != 0)
        return -EFAULT;
    return 0;
}

long sys_socket_shutdown(long handle, int how)
{
    struct ksock *s = ksock_get(handle);

    if (!s)
        return -EBADF;
    if (how != FX_SHUT_RD && how != FX_SHUT_WR && how != FX_SHUT_RDWR)
        return -EINVAL;
    if (how == FX_SHUT_RD || how == FX_SHUT_RDWR)
        s->shut_rd = true;
    if (how == FX_SHUT_WR || how == FX_SHUT_RDWR)
        s->shut_wr = true;
    return 0;
}

long sys_getsockname(long handle, struct freax_sockaddr *user)
{
    struct ksock *s = ksock_get(handle);
    struct freax_sockaddr sa;

    if (!s)
        return -EBADF;
    if (!user)
        return -EFAULT;
    memset(&sa, 0, sizeof(sa));
    sa.addr = ipv4_local_ip();
    sa.port = s->lport;
    if (copy_to_user(user, &sa, sizeof(sa)) != 0)
        return -EFAULT;
    return 0;
}

long sys_getpeername(long handle, struct freax_sockaddr *user)
{
    struct ksock *s = ksock_get(handle);
    struct freax_sockaddr sa;

    if (!s)
        return -EBADF;
    if (!s->connected || !s->peer_port || !s->peer_ip)
        return -ENOTCONN;
    if (!user)
        return -EFAULT;
    memset(&sa, 0, sizeof(sa));
    sa.addr = s->peer_ip;
    sa.port = s->peer_port;
    if (copy_to_user(user, &sa, sizeof(sa)) != 0)
        return -EFAULT;
    return 0;
}

long sys_socket(int type)
{
    if (type != FREAX_SOCK_STREAM && type != FREAX_SOCK_DGRAM)
        return -EINVAL;
    if (!netdev_default())
        return -ENODEV;
    return ksock_alloc(type);
}

long sys_bind(long handle, u32 port)
{
    struct ksock *s = ksock_get(handle);

    if (!s)
        return -EBADF;
    if (port == 0 || port > 65535)
        return -EINVAL;
    if (s->bound)
        return -EINVAL;
    {
        int ret = security_socket_bind(port);

        if (ret != 0)
            return ret;
    }
    if (s->type == FREAX_SOCK_DGRAM) {
        int ret = udp_bind((u16)port);

        if (ret)
            return ret;
    }
    s->lport = (u16)port;
    s->bound = true;
    return 0;
}

long sys_connect(long handle, const struct freax_sockaddr *user)
{
    struct ksock *s = ksock_get(handle);
    struct freax_sockaddr sa;
    struct netdev *dev = netdev_default();
    int ret;

    if (!s)
        return -EBADF;
    if (copy_from_user(&sa, user, sizeof(sa)) != 0)
        return -EFAULT;
    if (!dev)
        return -ENODEV;
    if (s->type == FREAX_SOCK_DGRAM) {
        if (!s->bound) {
            u16 port = (u16)(42000 + ((u32)handle * 37u) % 18000u);

            if (udp_bind(port) != 0)
                return -EADDRINUSE;
            s->lport = port;
            s->bound = true;
        }
        s->peer_ip = sa.addr;
        s->peer_port = sa.port;
        s->connected = true;
        return 0;
    }
    if (s->connecting)
        return -EALREADY;
    if (s->connected)
        return -EISCONN;
    if (s->tcp_conn >= 0) {
        tcp_close(s->tcp_conn);
        s->tcp_conn = -1;
    }
    s->connect_err = 0;
    if (s->nonblocking) {
        ret = tcp_connect_start(sa.addr, sa.port);
        if (ret < 0)
            return ret;
        s->tcp_conn = ret;
        s->peer_ip = sa.addr;
        s->peer_port = sa.port;
        s->connected = false;
        s->connecting = true;
        if (!s->bound) {
            s->lport = tcp_local_port(ret);
            s->bound = true;
        }
        return -EINPROGRESS;
    }
    ret = tcp_connect(sa.addr, sa.port);
    if (ret < 0)
        return ret;
    s->tcp_conn = ret;
    s->peer_ip = sa.addr;
    s->peer_port = sa.port;
    s->connected = true;
    s->connecting = false;
    if (!s->bound) {
        s->lport = tcp_local_port(ret);
        s->bound = true;
    }
    return 0;
}

long sys_listen(long handle, int backlog)
{
    struct ksock *s = ksock_get(handle);
    int ret;

    (void)backlog;
    if (!s)
        return -EBADF;
    if (s->type != FREAX_SOCK_STREAM)
        return -EOPNOTSUPP;
    if (!s->bound || s->lport == 0)
        return -EINVAL;
    ret = tcp_listen(s->lport);
    if (ret < 0)
        return ret;
    s->listen_id = ret;
    return 0;
}

long sys_accept(long handle)
{
    struct ksock *s = ksock_get(handle);
    long nh;
    struct ksock *ns;
    u32 peer_ip = 0;
    u16 peer_port = 0;
    int conn;

    if (!s)
        return -EBADF;
    if (s->listen_id < 0)
        return -EINVAL;
    conn = tcp_accept(s->listen_id, 30000);
    if (conn < 0)
        return conn;
    nh = ksock_alloc(FREAX_SOCK_STREAM);
    if (nh < 0) {
        tcp_close(conn);
        return nh;
    }
    ns = ksock_get(nh);
    ns->tcp_conn = conn;
    ns->connected = true;
    ns->bound = true;
    ns->lport = s->lport;
    tcp_peer(conn, &peer_ip, &peer_port);
    ns->peer_ip = peer_ip;
    ns->peer_port = peer_port;
    return nh;
}

long sys_send(long handle, const void *ubuf, usize len)
{
    struct ksock *s = ksock_get(handle);
    struct netdev *dev = netdev_default();
    u8 buf[KSOCK_IO_MAX];

    if (!s || !dev)
        return -EBADF;
    if (s->shut_wr)
        return -EPIPE;
    if (len > sizeof(buf))
        return -EMSGSIZE;
    if (copy_from_user(buf, ubuf, len) != 0)
        return -EFAULT;
    if (s->type == FREAX_SOCK_STREAM) {
        ksock_sync_connect(s);
        if (s->connecting)
            return -EAGAIN;
        if (s->connect_err) {
            int err = s->connect_err;

            return err;
        }
        if (s->tcp_conn < 0)
            return -ENOTCONN;
        return tcp_send(s->tcp_conn, buf, len);
    }
    if (!s->connected)
        return -ENOTCONN;
    if (udp_send(dev, s->peer_ip, s->lport, s->peer_port, buf, len) != 0)
        return -EHOSTUNREACH;
    return (long)len;
}

long sys_sendto(long handle, const void *ubuf, usize len,
                const struct freax_sockaddr *user)
{
    struct ksock *s = ksock_get(handle);
    struct netdev *dev = netdev_default();
    struct freax_sockaddr sa;
    u8 buf[KSOCK_IO_MAX];

    if (!s || !dev)
        return -EBADF;
    if (s->type != FREAX_SOCK_DGRAM)
        return -EOPNOTSUPP;
    if (len > sizeof(buf))
        return -EMSGSIZE;
    if (copy_from_user(&sa, user, sizeof(sa)) != 0)
        return -EFAULT;
    if (copy_from_user(buf, ubuf, len) != 0)
        return -EFAULT;
    if (!s->bound) {
        int ret = udp_bind((u16)(40000 + (u32)(handle % 1000)));

        if (ret)
            return ret;
        s->lport = (u16)(40000 + (u32)(handle % 1000));
        s->bound = true;
    }
    if (udp_send(dev, sa.addr, s->lport, sa.port, buf, len) != 0)
        return -EHOSTUNREACH;
    return (long)len;
}

long sys_recv(long handle, void *ubuf, usize cap)
{
    struct ksock *s = ksock_get(handle);
    u8 buf[KSOCK_IO_MAX];
    int n;

    if (!s)
        return -EBADF;
    if (cap > sizeof(buf))
        cap = sizeof(buf);
    if (s->type == FREAX_SOCK_STREAM) {
        ksock_sync_connect(s);
        if (s->connecting)
            return -EAGAIN;
        if (s->connect_err) {
            int err = s->connect_err;

            return err;
        }
        if (s->tcp_conn < 0)
            return -ENOTCONN;
        n = tcp_recv_mode(s->tcp_conn, buf, cap, !s->nonblocking);
        if (n < 0)
            return n;
        if (n == 0)
            return 0;
        if (copy_to_user(ubuf, buf, (usize)n) != 0)
            return -EFAULT;
        return n;
    }
    if (!s->bound)
        return -EINVAL;
    {
        u64 deadline = time_uptime_ms() + 5000;

        n = -ETIMEDOUT;
        while (time_uptime_ms() < deadline) {
            n = udp_recv(s->lport, buf, cap, NULL, NULL,
                                s->rcvtimeo_ms ? s->rcvtimeo_ms : 5000);
            if (n < 0)
                return n;
            if (!s->filter || fx_filter_run(s->filter, buf, (usize)n) > 0)
                break;
        }
        if (n < 0)
            return n;
    }
    if (copy_to_user(ubuf, buf, (usize)n) != 0)
        return -EFAULT;
    return n;
}

long sys_recvfrom(long handle, void *ubuf, usize cap,
                  struct freax_sockaddr *user)
{
    struct ksock *s = ksock_get(handle);
    struct freax_sockaddr sa;
    u8 buf[KSOCK_IO_MAX];
    int n;

    if (!s)
        return -EBADF;
    if (s->type != FREAX_SOCK_DGRAM)
        return -EOPNOTSUPP;
    if (!s->bound)
        return -EINVAL;
    if (cap > sizeof(buf))
        cap = sizeof(buf);
    {
        u64 deadline = time_uptime_ms() + 5000;

        n = -ETIMEDOUT;
        while (time_uptime_ms() < deadline) {
            n = udp_recv(s->lport, buf, cap, &sa.addr, &sa.port,
                                s->rcvtimeo_ms ? s->rcvtimeo_ms : 5000);
            if (n < 0)
                return n;
            if (!s->filter || fx_filter_run(s->filter, buf, (usize)n) > 0)
                break;
        }
        if (n < 0)
            return n;
    }
    sa.pad = 0;
    if (copy_to_user(ubuf, buf, (usize)n) != 0)
        return -EFAULT;
    if (user && copy_to_user(user, &sa, sizeof(sa)) != 0)
        return -EFAULT;
    return n;
}

long sys_filter(long handle, const void *uprog, u32 count)
{
    struct ksock *s = ksock_get(handle);
    struct fx_filter_insn insn[FX_FILTER_MAX_INSNS];
    struct fx_filter *f = NULL;

    if (!s)
        return -EBADF;
    if (count) {
        if (!uprog || count > FX_FILTER_MAX_INSNS)
            return -EINVAL;
        if (copy_from_user(insn, uprog, (usize)count * sizeof(insn[0])) != 0)
            return -EFAULT;
        f = fx_filter_create(insn, count);
        if (!f)
            return -ENOMEM;
    }
    fx_filter_destroy(s->filter);
    s->filter = f;
    return 0;
}

long sys_netinfo(struct freax_netinfo *user)
{
    struct netdev *dev = netdev_default();
    struct freax_netinfo info;

    if (!dev)
        return -ENODEV;
    memset(&info, 0, sizeof(info));
    strncpy(info.name, dev->name, sizeof(info.name) - 1);
    memcpy(info.mac, dev->mac, 6);
    info.mtu = (freax_u16)dev->mtu;
    info.ip = ipv4_local_ip();
    info.mask = ipv4_netmask();
    info.gateway = ipv4_gateway();
    info.rx_packets = dev->rx_packets;
    info.tx_packets = dev->tx_packets;
    if (copy_to_user(user, &info, sizeof(info)) != 0)
        return -EFAULT;
    return 0;
}

long sys_ping(u32 dst)
{
    if (!netdev_default())
        return -ENODEV;
    return net_ping_test(dst) == 0 ? 0 : -ETIMEDOUT;
}

int sys_socket_close(long handle)
{
    struct ksock *s = ksock_get(handle);

    if (!s)
        return -EBADF;
    if (s->type == FREAX_SOCK_STREAM) {
        if (s->tcp_conn >= 0)
            tcp_close(s->tcp_conn);
        if (s->listen_id >= 0)
            tcp_close(s->listen_id);
    } else if (s->bound) {
        udp_unbind(s->lport);
    }
    fx_filter_destroy(s->filter);
    s->filter = NULL;
    s->used = false;
    lx_epoll_forget_fd(handle, NULL);
    return 0;
}

long sys_socket_fcntl(long handle, int cmd, long arg)
{
    struct ksock *s = ksock_get(handle);

    if (!s)
        return -EBADF;
    if (cmd == FX_F_GETFL)
        return s->nonblocking ? FX_O_NONBLOCK : 0;
    if (cmd == FX_F_SETFL) {
        s->nonblocking = (arg & FX_O_NONBLOCK) != 0;
        return 0;
    }
    return -EINVAL;
}

int sys_socket_ready(long handle, u32 *revents)
{
    struct ksock *s = ksock_get(handle);
    u32 ev = 0;

    if (!s)
        return -EBADF;
    net_poll();
    if (s->type == FREAX_SOCK_STREAM) {
        ksock_sync_connect(s);
        if (s->connecting)
            ev = 0;
        else if (s->listen_id >= 0)
            ev = (u32)tcp_poll_ready(s->listen_id);
        else if (s->connect_err)
            ev = FX_EPOLLOUT | FX_EPOLLERR | FX_EPOLLHUP;
        else if (s->tcp_conn >= 0)
            ev = (u32)tcp_poll_ready(s->tcp_conn);
        else
            ev = FX_EPOLLERR;
    } else {
        if (s->bound && udp_pending(s->lport))
            ev |= FX_EPOLLIN;
    }
    if (!s->connecting &&
        (s->type == FREAX_SOCK_DGRAM || s->connected || s->listen_id >= 0))
        ev |= FX_EPOLLOUT;
    if (revents)
        *revents = ev;
    return 0;
}

bool sys_socket_handle(long handle)
{
    u32 idx;

    if (handle < (long)FREAX_SOCKET_BASE)
        return false;
    idx = (u32)(handle - (long)FREAX_SOCKET_BASE);
    return idx < KSOCK_MAX;
}

void sys_socket_release_pid(pid_t pid)
{
    fx_epoll_release_pid(pid);
    for (int i = 0; i < KSOCK_MAX; i++) {
        struct ksock *s = &ksock_table[i];

        if (!s->used || s->owner != pid)
            continue;
        if (s->type == FREAX_SOCK_STREAM) {
            if (s->tcp_conn >= 0)
                tcp_close(s->tcp_conn);
            if (s->listen_id >= 0)
                tcp_close(s->listen_id);
        } else if (s->bound) {
            udp_unbind(s->lport);
        }
        fx_filter_destroy(s->filter);
        s->filter = NULL;
        s->used = false;
    }
}
