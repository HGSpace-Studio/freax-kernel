#include <freax/net.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/sched.h>
#include <freax/spinlock.h>

#define UDP_PORTS 8
#define UDP_RX_MAX 2048
#define UDP_RX_QUEUE_LEN 4

struct udp_datagram {
    u8 data[UDP_RX_MAX];
    u32 len;
    u32 src_ip;
    u16 src_port;
};

struct udp_port {
    bool used;
    u16 port;
    struct udp_datagram rx[UDP_RX_QUEUE_LEN];
    u32 head;
    u32 count;
};

static struct udp_port udp_ports[UDP_PORTS];
static struct spinlock udp_lock = SPINLOCK_INITIALIZER("udp");

static struct udp_port *udp_find(u16 port)
{
    for (int i = 0; i < UDP_PORTS; i++)
        if (udp_ports[i].used && udp_ports[i].port == port)
            return &udp_ports[i];
    return NULL;
}

int udp_bind(u16 port)
{
    struct udp_port *p;
    u64 flags;
    int ret = -ENOSPC;

    if (port == 0)
        return -EINVAL;
    flags = spin_lock_irqsave(&udp_lock);
    if (udp_find(port)) {
        ret = -EADDRINUSE;
        goto out;
    }
    for (int i = 0; i < UDP_PORTS; i++) {
        if (udp_ports[i].used)
            continue;
        p = &udp_ports[i];
        p->port = port;
        p->head = 0;
        p->count = 0;
        p->used = true;
        ret = 0;
        break;
    }
out:
    spin_unlock_irqrestore(&udp_lock, flags);
    return ret;
}

void udp_unbind(u16 port)
{
    u64 flags = spin_lock_irqsave(&udp_lock);
    struct udp_port *p = udp_find(port);

    if (p) {
        p->used = false;
        p->count = 0;
    }
    spin_unlock_irqrestore(&udp_lock, flags);
}

int udp_send(struct netdev *dev, u32 dst, u16 sport, u16 dport,
             const void *data, usize len)
{
    u8 pkt[NET_MAX_FRAME];
    struct udp_hdr *udp = (struct udp_hdr *)pkt;
    usize total = sizeof(*udp) + len;
    u16 sum;

    if (!dev)
        return -EINVAL;
    if (total > sizeof(pkt))
        return -EMSGSIZE;
    memset(udp, 0, sizeof(*udp));
    udp->sport = net_htons(sport);
    udp->dport = net_htons(dport);
    udp->len = net_htons((u16)total);
    udp->checksum = 0;
    if (len)
        memcpy(pkt + sizeof(*udp), data, len);
    sum = net_checksum_pseudo(ipv4_local_ip(), dst, IP_PROTO_UDP, pkt, total);
    if (sum == 0)
        sum = 0xFFFF;
    udp->checksum = net_htons(sum);
    return ipv4_send(dev, dst, IP_PROTO_UDP, pkt, total);
}

void udp_input(struct netdev *dev, u32 src, u32 dst, const void *data, usize len)
{
    const struct udp_hdr *udp = data;
    struct udp_port *p;
    usize plen;

    if (len < sizeof(*udp))
        return;
    plen = net_ntohs(udp->len);
    if (plen < sizeof(*udp) || plen > len)
        return;
    if (!net_loopback_active && udp->checksum != 0 &&
        net_checksum_pseudo(src, dst, IP_PROTO_UDP, data, plen) != 0)
        return;
    plen -= sizeof(*udp);
    if (plen > UDP_RX_MAX)
        plen = UDP_RX_MAX;
    {
        u64 flags = spin_lock_irqsave(&udp_lock);

        p = udp_find(net_ntohs(udp->dport));
        if (p) {
            if (p->count < UDP_RX_QUEUE_LEN) {
                u32 tail = (p->head + p->count) % UDP_RX_QUEUE_LEN;
                struct udp_datagram *packet = &p->rx[tail];

                memcpy(packet->data, (const u8 *)data + sizeof(*udp), plen);
                packet->len = (u32)plen;
                packet->src_ip = src;
                packet->src_port = net_ntohs(udp->sport);
                p->count++;
            }
        }
        spin_unlock_irqrestore(&udp_lock, flags);
    }
}

int udp_pending(u16 port)
{
    u64 flags = spin_lock_irqsave(&udp_lock);
    struct udp_port *p = udp_find(port);
    int pending = p && p->count != 0;

    spin_unlock_irqrestore(&udp_lock, flags);
    return pending;
}

int udp_recv(u16 port, void *buf, usize cap, u32 *src_ip, u16 *src_port,
             u64 timeout_ms)
{
    u32 waited = 0;

    if (!buf)
        return -EINVAL;
    for (;;) {
        struct udp_port *p;
        struct udp_datagram *packet;
        u32 packet_len;
        u64 flags = spin_lock_irqsave(&udp_lock);

        p = udp_find(port);
        if (!p) {
            spin_unlock_irqrestore(&udp_lock, flags);
            return -EINVAL;
        }
        if (p->count) {
            packet = &p->rx[p->head];
            packet_len = packet->len;
            if (packet_len > cap)
                packet_len = (u32)cap;
            memcpy(buf, packet->data, packet_len);
            if (src_ip)
                *src_ip = packet->src_ip;
            if (src_port)
                *src_port = packet->src_port;
            p->head = (p->head + 1) % UDP_RX_QUEUE_LEN;
            p->count--;
            spin_unlock_irqrestore(&udp_lock, flags);
            return (int)packet_len;
        }
        spin_unlock_irqrestore(&udp_lock, flags);
        if (waited >= timeout_ms)
            return -ETIMEDOUT;
        net_poll();
        sched_sleep_ms(1);
        waited++;
    }
}
