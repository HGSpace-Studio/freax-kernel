#include <freax/net.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/sched.h>
#include <asm/cpu.h>
#include <freax/spinlock.h>
#include <freax/time.h>

#define TCP_CONNS   16
#define TCP_RX_MAX  65535
#define TCP_MSS     1400
#define TCP_RETRIES 6

enum tcp_state {
    TCP_CLOSED = 0,
    TCP_LISTEN,
    TCP_SYN_SENT,
    TCP_SYN_RCVD,
    TCP_ESTABLISHED,
    TCP_FIN_WAIT,
    TCP_CLOSE_WAIT,
    TCP_LAST_ACK,
    TCP_TIME_WAIT,
};

struct tcp_conn {
    int state;
    u16 lport;
    u16 rport;
    u32 rip;
    u32 snd_una;
    u32 snd_nxt;
    u32 snd_wnd;
    u32 rcv_nxt;
    u8 rx[TCP_RX_MAX];
    u32 rx_len;
    bool accepted;
    bool fin_seen;
    u32 iss;
    u64 syn_sent_ms;
    int syn_attempts;
    int connect_error;
};

static struct tcp_conn tcp_conns[TCP_CONNS];

#define SEQ_LT(a, b) ((s32)((a) - (b)) < 0)
#define SEQ_LE(a, b) ((s32)((a) - (b)) <= 0)

static struct tcp_conn *conn_find(u32 rip, u16 lport, u16 rport)
{
    for (int i = 0; i < TCP_CONNS; i++) {
        struct tcp_conn *c = &tcp_conns[i];

        if (c->state == TCP_CLOSED || c->state == TCP_LISTEN)
            continue;
        if (c->lport == lport && c->rport == rport && c->rip == rip)
            return c;
    }
    return NULL;
}

static struct tcp_conn *conn_listener(u16 lport)
{
    for (int i = 0; i < TCP_CONNS; i++)
        if (tcp_conns[i].state == TCP_LISTEN && tcp_conns[i].lport == lport)
            return &tcp_conns[i];
    return NULL;
}

static struct tcp_conn *conn_alloc(void)
{
    for (int i = 0; i < TCP_CONNS; i++) {
        struct tcp_conn *c = &tcp_conns[i];

        if (c->state == TCP_CLOSED) {
            memset(c, 0, sizeof(*c));
            c->state = TCP_CLOSED;
            return c;
        }
    }
    return NULL;
}

static int conn_index(struct tcp_conn *c)
{
    return (int)(c - tcp_conns);
}

static u32 tcp_iss(void)
{
    static u32 counter = 0x13579BDF;

    counter += 0x9E3779B9u;
    return counter ^ (u32)read_tsc();
}

static int tcp_emit(struct tcp_conn *c, u8 flags, const void *data, usize len)
{
    struct netdev *dev = netdev_default();
    u8 pkt[NET_MAX_FRAME];
    struct tcp_hdr *tcp = (struct tcp_hdr *)pkt;
    usize total = sizeof(*tcp) + len;
    u16 sum;
    u32 seq = c->snd_nxt;

    if (!dev)
        return -ENODEV;
    if (total > sizeof(pkt))
        return -EMSGSIZE;
    memset(tcp, 0, sizeof(*tcp));
    tcp->sport = net_htons(c->lport);
    tcp->dport = net_htons(c->rport);
    tcp->seq = net_htonl(seq);
    tcp->ack = net_htonl((flags & TCP_F_ACK) ? c->rcv_nxt : 0);
    tcp->off_flags = 5 << 4;
    tcp->flags = flags;
    tcp->window = net_htons((u16)(TCP_RX_MAX - c->rx_len));
    if (len)
        memcpy(pkt + sizeof(*tcp), data, len);
    sum = net_checksum_pseudo(ipv4_local_ip(), c->rip, IP_PROTO_TCP, pkt, total);
    tcp->checksum = net_htons(sum ? sum : 0xFFFF);
    if (flags & (TCP_F_SYN | TCP_F_FIN))
        c->snd_nxt = seq + 1;
    else
        c->snd_nxt = seq + (u32)len;
    return ipv4_send(dev, c->rip, IP_PROTO_TCP, pkt, total);
}

static bool wait_ack(struct tcp_conn *c, u32 target, u32 timeout_ms)
{
    for (u32 i = 0; i < timeout_ms; i++) {
        net_poll();
        if (!SEQ_LT(c->snd_una, target))
            return true;
        if (c->state == TCP_CLOSED)
            return false;
        sched_sleep_ms(1);
    }
    return !SEQ_LT(c->snd_una, target);
}

static int send_reliable(struct tcp_conn *c, const void *data, usize len)
{
    u32 start = c->snd_nxt;

    for (int attempt = 0; attempt < TCP_RETRIES; attempt++) {
        u32 target;

        c->snd_nxt = start;
        if (tcp_emit(c, TCP_F_ACK | TCP_F_PSH, data, len) != 0)
            return -EHOSTUNREACH;
        target = c->snd_nxt;
        if (wait_ack(c, target, 400))
            return 0;
        if (SEQ_LT(c->snd_una, start)) {
            c->snd_nxt = start;
            continue;
        }
        return 0;
    }
    return -ETIMEDOUT;
}

void tcp_input(struct netdev *dev, u32 src, const void *data, usize len)
{
    const struct tcp_hdr *tcp = data;
    struct tcp_conn *c;
    u16 sport;
    u16 dport;
    u16 hlen;
    usize plen;
    bool payload_complete;
    u32 seq;
    u32 ack;
    u8 flags;

    (void)dev;
    if (len < sizeof(*tcp))
        return;
    sport = net_ntohs(tcp->sport);
    dport = net_ntohs(tcp->dport);
    hlen = (u16)(tcp->off_flags >> 4) * 4;
    if (hlen < sizeof(*tcp) || hlen > len)
        return;
    if (!net_loopback_active &&
        net_checksum_pseudo(src, ipv4_local_ip(), IP_PROTO_TCP, data, len) != 0)
        return;
    seq = net_ntohl(tcp->seq);
    ack = net_ntohl(tcp->ack);
    flags = tcp->flags;
    plen = len - hlen;
    payload_complete = plen == 0;
    c = conn_find(src, dport, sport);
    if (!c) {
        struct tcp_conn *l;

        if (!(flags & TCP_F_SYN))
            return;
        l = conn_listener(dport);
        if (!l)
            return;
        c = conn_alloc();
        if (!c)
            return;
        c->state = TCP_SYN_RCVD;
        c->lport = dport;
        c->rport = sport;
        c->rip = src;
        c->rcv_nxt = seq + 1;
        c->iss = tcp_iss();
        c->snd_una = c->iss;
        c->snd_nxt = c->iss;
        c->snd_wnd = TCP_RX_MAX;
        tcp_emit(c, TCP_F_SYN | TCP_F_ACK, NULL, 0);
        return;
    }
    if (flags & TCP_F_RST) {
        if (c->state == TCP_SYN_SENT)
            c->connect_error = -ECONNREFUSED;
        c->state = TCP_CLOSED;
        return;
    }
    if (c->state == TCP_SYN_SENT) {
        if ((flags & (TCP_F_SYN | TCP_F_ACK)) == (TCP_F_SYN | TCP_F_ACK)) {
            c->rcv_nxt = seq + 1;
            c->snd_una = ack;
            c->snd_wnd = net_ntohs(tcp->window);
            c->state = TCP_ESTABLISHED;
            tcp_emit(c, TCP_F_ACK, NULL, 0);
        }
        return;
    }
    if (c->state == TCP_SYN_RCVD) {
        if ((flags & TCP_F_ACK) && ack == c->snd_nxt) {
            c->snd_una = ack;
            c->state = TCP_ESTABLISHED;
        }
        return;
    }
    if (flags & TCP_F_ACK) {
        if (SEQ_LT(c->snd_una, ack) && SEQ_LE(ack, c->snd_nxt))
            c->snd_una = ack;
        if (c->state == TCP_FIN_WAIT && ack == c->snd_nxt)
            c->state = TCP_CLOSED;
        if (c->state == TCP_LAST_ACK && ack == c->snd_nxt)
            c->state = TCP_CLOSED;
    }
    if (plen > 0) {
        usize received = 0;

        if (seq == c->rcv_nxt) {
            usize space = TCP_RX_MAX - c->rx_len;

            received = plen < space ? plen : space;
            if (received == plen)
                payload_complete = true;
            if (received) {
                memcpy(c->rx + c->rx_len, (const u8 *)data + hlen,
                       received);
                c->rx_len += (u32)received;
                c->rcv_nxt += (u32)received;
            }
        } else if (SEQ_LT(seq, c->rcv_nxt)) {
            u32 drop = c->rcv_nxt - seq;

            if (drop < plen) {
                usize append = plen - drop;
                usize space = TCP_RX_MAX - c->rx_len;

                received = append < space ? append : space;
                if (received) {
                    memcpy(c->rx + c->rx_len,
                           (const u8 *)data + hlen + drop, received);
                    c->rx_len += (u32)received;
                    c->rcv_nxt += (u32)received;
                }
                if (received == append)
                    payload_complete = true;
            } else {
                payload_complete = true;
            }
        } else {
            payload_complete = false;
        }
        /* ACK only the contiguous payload retained by the receive buffer. */
        if (!(flags & TCP_F_FIN))
            tcp_emit(c, TCP_F_ACK, NULL, 0);
    } else {
        payload_complete = true;
    }
    if (flags & TCP_F_FIN) {
        if (payload_complete && seq + (u32)plen == c->rcv_nxt) {
            c->rcv_nxt++;
            c->fin_seen = true;
            if (c->state == TCP_ESTABLISHED)
                c->state = TCP_CLOSE_WAIT;
        }
        tcp_emit(c, TCP_F_ACK, NULL, 0);
    }
}

int tcp_connect_start(u32 dst, u16 dport)
{
    struct netdev *dev = netdev_default();
    struct tcp_conn *c;

    if (!dev)
        return -ENODEV;
    c = conn_alloc();
    if (!c)
        return -ENOSPC;
    c->state = TCP_SYN_SENT;
    c->lport = (u16)(40000 + (tcp_iss() & 0x3FFF));
    c->rport = dport;
    c->rip = dst;
    c->iss = tcp_iss();
    c->snd_una = c->iss;
    c->snd_nxt = c->iss;
    c->connect_error = 0;
    if (tcp_emit(c, TCP_F_SYN, NULL, 0) != 0) {
        c->state = TCP_CLOSED;
        c->connect_error = -EHOSTUNREACH;
        return -EHOSTUNREACH;
    }
    c->syn_attempts = 1;
    c->syn_sent_ms = time_uptime_ms();
    return conn_index(c);
}

int tcp_connect(u32 dst, u16 dport)
{
    int conn = tcp_connect_start(dst, dport);
    struct tcp_conn *c;

    if (conn < 0)
        return conn;
    c = &tcp_conns[conn];
    for (u32 i = 0; i < (u32)TCP_RETRIES * 450u + 100u; i++) {
        net_poll();
        if (c->state == TCP_ESTABLISHED)
            return conn;
        if (c->state == TCP_CLOSED) {
            int err = c->connect_error;

            return err ? err : -ECONNREFUSED;
        }
        sched_sleep_ms(1);
    }
    c->state = TCP_CLOSED;
    c->connect_error = -ETIMEDOUT;
    return -ETIMEDOUT;
}

int tcp_connect_status(int conn, int *err_out)
{
    struct tcp_conn *c;

    if (conn < 0 || conn >= TCP_CONNS)
        return -1;
    c = &tcp_conns[conn];
    if (c->state == TCP_ESTABLISHED)
        return 1;
    if (c->state == TCP_CLOSED || c->state == TCP_LISTEN) {
        if (err_out)
            *err_out = c->connect_error ? c->connect_error : -ECONNREFUSED;
        return -1;
    }
    return 0;
}

u16 tcp_local_port(int conn)
{
    if (conn < 0 || conn >= TCP_CONNS)
        return 0;
    return tcp_conns[conn].lport;
}

void tcp_timer_tick(void)
{
    u64 now = time_uptime_ms();

    for (int i = 0; i < TCP_CONNS; i++) {
        struct tcp_conn *c = &tcp_conns[i];

        if (c->state != TCP_SYN_SENT)
            continue;
        if (now - c->syn_sent_ms < 400)
            continue;
        if (c->syn_attempts >= TCP_RETRIES) {
            c->state = TCP_CLOSED;
            c->connect_error = -ETIMEDOUT;
            continue;
        }
        c->snd_nxt = c->iss;
        if (tcp_emit(c, TCP_F_SYN, NULL, 0) != 0) {
            c->state = TCP_CLOSED;
            c->connect_error = -EHOSTUNREACH;
            continue;
        }
        c->syn_attempts++;
        c->syn_sent_ms = now;
    }
}

int tcp_listen(u16 port)
{
    struct tcp_conn *c;

    if (port == 0)
        return -EINVAL;
    if (conn_listener(port))
        return -EADDRINUSE;
    c = conn_alloc();
    if (!c)
        return -ENOSPC;
    c->state = TCP_LISTEN;
    c->lport = port;
    return conn_index(c);
}

int tcp_accept(int conn, u64 timeout_ms)
{
    struct tcp_conn *l;

    if (conn < 0 || conn >= TCP_CONNS)
        return -EINVAL;
    l = &tcp_conns[conn];
    if (l->state != TCP_LISTEN)
        return -EINVAL;
    for (u32 i = 0; i < timeout_ms; i++) {
        net_poll();
        for (int k = 0; k < TCP_CONNS; k++) {
            struct tcp_conn *c = &tcp_conns[k];

            if (c == l || c->state != TCP_ESTABLISHED || c->accepted)
                continue;
            if (c->lport != l->lport)
                continue;
            c->accepted = true;
            return k;
        }
        sched_sleep_ms(1);
    }
    return -ETIMEDOUT;
}

int tcp_send(int conn, const void *data, usize len)
{
    struct tcp_conn *c;
    const u8 *p = data;
    usize off = 0;

    if (conn < 0 || conn >= TCP_CONNS)
        return -EINVAL;
    c = &tcp_conns[conn];
    if (c->state != TCP_ESTABLISHED && c->state != TCP_CLOSE_WAIT)
        return -ENOTCONN;
    while (off < len) {
        usize chunk = len - off;
        int ret;

        if (chunk > TCP_MSS)
            chunk = TCP_MSS;
        ret = send_reliable(c, p + off, chunk);
        if (ret)
            return ret;
        off += chunk;
    }
    return (int)len;
}

int tcp_recv(int conn, void *buf, usize cap)
{
    return tcp_recv_mode(conn, buf, cap, true);
}

int tcp_recv_mode(int conn, void *buf, usize cap, bool blocking)
{
    struct tcp_conn *c;
    int state = -1;

    if (conn < 0 || conn >= TCP_CONNS)
        return -EINVAL;
    c = &tcp_conns[conn];
    for (u32 i = 0; i < (blocking ? 5000u : 1u); i++) {
        u64 flags;

        net_poll();
        flags = spin_lock_irqsave(&net_lock);
        if (c->rx_len) {
            usize n = c->rx_len < cap ? c->rx_len : cap;

            memcpy(buf, c->rx, n);
            memmove(c->rx, c->rx + n, c->rx_len - n);
            c->rx_len -= (u32)n;
            if (c->state == TCP_ESTABLISHED || c->state == TCP_CLOSE_WAIT)
                tcp_emit(c, TCP_F_ACK, NULL, 0);
            state = (int)n;
            spin_unlock_irqrestore(&net_lock, flags);
            return state;
        }
        if (c->state == TCP_CLOSED)
            state = 0;
        else if (c->fin_seen && c->rx_len == 0 && i > 50)
            state = 0;
        else if (!blocking)
            state = -EAGAIN;
        spin_unlock_irqrestore(&net_lock, flags);
        if (state >= 0)
            return state;
        if (state == -EAGAIN)
            return state;
        if (!blocking)
            return -EAGAIN;
        sched_sleep_ms(1);
    }
    return -ETIMEDOUT;
}

int tcp_poll_ready(int conn)
{
    struct tcp_conn *c;
    u32 mask = 0;

    if (conn < 0 || conn >= TCP_CONNS)
        return FX_EPOLLERR;
    c = &tcp_conns[conn];
    if (c->state == TCP_LISTEN) {
        for (int k = 0; k < TCP_CONNS; k++) {
            struct tcp_conn *o = &tcp_conns[k];

            if (o == c || o->state != TCP_ESTABLISHED || o->accepted)
                continue;
            if (o->lport == c->lport) {
                mask |= FX_EPOLLIN;
                break;
            }
        }
        return mask;
    }
    if (c->state == TCP_CLOSED)
        return FX_EPOLLHUP;
    if (c->rx_len)
        mask |= FX_EPOLLIN;
    if (c->state == TCP_ESTABLISHED)
        mask |= FX_EPOLLOUT;
    if (c->fin_seen || c->state == TCP_CLOSE_WAIT)
        mask |= FX_EPOLLHUP;
    return mask;
}

void tcp_peer(int conn, u32 *ip, u16 *port)
{
    if (conn < 0 || conn >= TCP_CONNS)
        return;
    if (ip)
        *ip = tcp_conns[conn].rip;
    if (port)
        *port = tcp_conns[conn].rport;
}

int tcp_close(int conn)
{
    struct tcp_conn *c;

    if (conn < 0 || conn >= TCP_CONNS)
        return -EINVAL;
    c = &tcp_conns[conn];
    if (c->state == TCP_LISTEN) {
        c->state = TCP_CLOSED;
        return 0;
    }
    if (c->state != TCP_ESTABLISHED && c->state != TCP_CLOSE_WAIT) {
        c->state = TCP_CLOSED;
        return 0;
    }
    c->state = TCP_FIN_WAIT;
    tcp_emit(c, TCP_F_FIN | TCP_F_ACK, NULL, 0);
    for (u32 i = 0; i < 200; i++) {
        net_poll();
        if (c->state == TCP_CLOSED)
            break;
        sched_sleep_ms(1);
    }
    c->state = TCP_CLOSED;
    return 0;
}
