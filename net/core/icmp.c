#include <freax/net.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/sched.h>

#define ICMP_ECHO_REPLY   0
#define ICMP_ECHO_REQUEST 8

static volatile u32 ping_reply_seq;
static volatile bool ping_reply_ok;

static void icmp_reply(struct netdev *dev, u32 src, const struct icmp_hdr *req,
                       usize len)
{
    u8 pkt[NET_MAX_FRAME];
    struct icmp_hdr *out = (struct icmp_hdr *)pkt;

    if (len > sizeof(pkt))
        return;
    memcpy(pkt, req, len);
    out->type = ICMP_ECHO_REPLY;
    out->code = 0;
    out->checksum = 0;
    out->checksum = net_htons(net_checksum(pkt, len));
    ipv4_send(dev, src, IP_PROTO_ICMP, pkt, len);
}

void icmp_input(struct netdev *dev, u32 src, const void *data, usize len)
{
    const struct icmp_hdr *icmp = data;

    if (len < sizeof(*icmp))
        return;
    if (net_checksum(data, len) != 0)
        return;
    if (icmp->type == ICMP_ECHO_REQUEST && icmp->code == 0) {
        icmp_reply(dev, src, icmp, len);
        return;
    }
    if (icmp->type == ICMP_ECHO_REPLY && icmp->code == 0) {
        ping_reply_seq = net_ntohs(icmp->seq);
        ping_reply_ok = true;
    }
}

int icmp_ping(u32 dst, u16 seq)
{
    struct netdev *dev = netdev_default();
    u8 pkt[64];
    struct icmp_hdr *icmp = (struct icmp_hdr *)pkt;

    if (!dev)
        return -ENODEV;
    memset(pkt, 0, sizeof(pkt));
    icmp->type = ICMP_ECHO_REQUEST;
    icmp->code = 0;
    icmp->id = net_htons(0x4658);
    icmp->seq = net_htons(seq);
    for (usize i = sizeof(*icmp); i < sizeof(pkt); i++)
        pkt[i] = (u8)(i + seq);
    icmp->checksum = 0;
    icmp->checksum = net_htons(net_checksum(pkt, sizeof(pkt)));
    return ipv4_send(dev, dst, IP_PROTO_ICMP, pkt, sizeof(pkt));
}

int net_ping_test(u32 dst)
{
    struct netdev *dev = netdev_default();

    if (!dev)
        return -ENODEV;
    ping_reply_ok = false;
    for (u16 seq = 0; seq < 4; seq++) {
        if (icmp_ping(dst, seq) != 0)
            continue;
        for (int i = 0; i < 200; i++) {
            net_poll();
            if (ping_reply_ok && ping_reply_seq == seq)
                break;
            sched_sleep_ms(1);
        }
        if (ping_reply_ok && ping_reply_seq == seq)
            return 0;
    }
    return -ETIMEDOUT;
}
