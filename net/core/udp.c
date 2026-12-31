#include <freax/net.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/sched.h>

#define UDP_PORTS 8
#define UDP_RX_MAX 2048

struct udp_port {
    bool used;
    u16 port;
    u8 rx[UDP_RX_MAX];
    u32 rx_len;
    u32 src_ip;
    u16 src_port;
    bool ready;
};

static struct udp_port udp_ports[UDP_PORTS];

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

    if (port == 0)
        return -EINVAL;
    if (udp_find(port))
        return -EADDRINUSE;
    for (int i = 0; i < UDP_PORTS; i++) {
        if (udp_ports[i].used)
            continue;
        p = &udp_ports[i];
        p->used = true;
        p->port = port;
        p->rx_len = 0;
        p->ready = false;
        return 0;
    }
    return -ENOSPC;
}

void udp_unbind(u16 port)
{
    struct udp_port *p = udp_find(port);

    if (p)
        p->used = false;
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
    p = udp_find(net_ntohs(udp->dport));
    if (!p)
        return;
    plen -= sizeof(*udp);
    if (plen > UDP_RX_MAX)
        plen = UDP_RX_MAX;
    memcpy(p->rx, (const u8 *)data + sizeof(*udp), plen);
    p->rx_len = (u32)plen;
    p->src_ip = src;
    p->src_port = net_ntohs(udp->sport);
    p->ready = true;
}

int udp_pending(u16 port)
{
    struct udp_port *p = udp_find(port);

    return p && p->ready;
}

int udp_recv(u16 port, void *buf, usize cap, u32 *src_ip, u16 *src_port,
             u64 timeout_ms)
{
    struct udp_port *p = udp_find(port);
    u32 waited = 0;

    if (!p || !buf)
        return -EINVAL;
    while (!p->ready) {
        if (waited >= timeout_ms)
            return -ETIMEDOUT;
        net_poll();
        sched_sleep_ms(1);
        waited++;
    }
    if (p->rx_len < cap)
        cap = p->rx_len;
    memcpy(buf, p->rx, cap);
    if (src_ip)
        *src_ip = p->src_ip;
    if (src_port)
        *src_port = p->src_port;
    p->ready = false;
    return (int)cap;
}
