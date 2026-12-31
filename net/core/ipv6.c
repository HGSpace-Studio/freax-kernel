#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/net.h>
#include <freax/netdev.h>
#include <freax/sched.h>
#include <freax/time.h>

struct ip6_hdr {
    u32 vtcfl;
    u16 plen;
    u8 next;
    u8 hop;
    u8 src[16];
    u8 dst[16];
} __packed;

struct icmp6_hdr {
    u8 type;
    u8 code;
    u16 csum;
    u16 id;
    u16 seq;
} __packed;

static u32 sum16(const void *data, u32 len)
{
    const u8 *p = data;
    u32 sum = 0;

    while (len > 1) {
        sum += ((u32)p[0] << 8) | p[1];
        p += 2;
        len -= 2;
    }
    if (len)
        sum += (u32)p[0] << 8;
    return sum;
}

static u16 csum_finish(u32 sum)
{
    while (sum >> 16)
        sum = (sum & 0xffff) + (sum >> 16);
    return (u16)~sum;
}

static int ipv6_send_icmp6(struct netdev *dev, const u8 *dst_mac,
                           const u8 *dst_ip, u8 *icmp, u32 icmp_len);

static u8 ipv6_local[16] = { 0xfe, 0x80, 0, 0, 0, 0, 0, 0,
                             0, 0, 0, 0, 0, 0, 0, 0 };
static u8 ipv6_router[16];
static u8 ipv6_router_mac[6];
static bool ipv6_router_valid;
static volatile bool ipv6_ra_seen;
static volatile bool ipv6_na_seen;
static volatile bool ipv6_echo_seen;
static u16 ipv6_echo_id;

static void ipv6_build_local(struct netdev *dev)
{
    if (!dev)
        return;
    ipv6_local[8] = (u8)(dev->mac[0] ^ 0x02);
    ipv6_local[9] = dev->mac[1];
    ipv6_local[10] = dev->mac[2];
    ipv6_local[11] = 0xff;
    ipv6_local[12] = 0xfe;
    ipv6_local[13] = dev->mac[3];
    ipv6_local[14] = dev->mac[4];
    ipv6_local[15] = dev->mac[5];
}

void ipv6_init(void)
{
    ipv6_build_local(netdev_default());
    pr_info("ipv6: link-local %02x%02x:%02x%02x:%02x%02x:%02x%02x\n",
            ipv6_local[8], ipv6_local[9], ipv6_local[10], ipv6_local[11],
            ipv6_local[12], ipv6_local[13], ipv6_local[14], ipv6_local[15]);
}

void ipv6_input(struct netdev *dev, const void *frame, usize len,
                const u8 *src_mac)
{
    const struct ip6_hdr *ip = frame;
    const u8 *p;
    u32 sum;
    u8 pseudo[40];
    u16 csum;

    (void)dev;
    if (len < sizeof(*ip) || (ip->vtcfl >> 28) != 6 || ip->next != 58)
        return;
    if (net_ntohs(ip->plen) + sizeof(*ip) > len)
        return;
    p = (const u8 *)frame + sizeof(*ip);
    if (net_ntohs(ip->plen) < 8)
        return;
    if (p[0] == 134) {
        pr_info("ipv6: rx RA\n");
        ipv6_ra_seen = true;
        memcpy(ipv6_router, ip->src, 16);
        if (src_mac) {
            memcpy(ipv6_router_mac, src_mac, 6);
            ipv6_router_valid = true;
        }
        return;
    }
    if (p[0] == 136) {
        if (net_ntohs(ip->plen) < 24)
            return;
        pr_info("ipv6: rx NA\n");
        ipv6_na_seen = true;
        if (src_mac) {
            memcpy(ipv6_router_mac, src_mac, 6);
            memcpy(ipv6_router, ip->src, 16);
            ipv6_router_valid = true;
        }
        return;
    }
    if (p[0] == 135) {
        if (net_ntohs(ip->plen) < 24)
            return;
        if (memcmp(p + 8, ipv6_local, 16) == 0 && src_mac) {
            u8 na[32];

            memset(na, 0, sizeof(na));
            na[0] = 136;
            na[4] = 0x60;
            memcpy(na + 8, ipv6_local, 16);
            pr_info("ipv6: NS for local, send NA\n");
            (void)ipv6_send_icmp6(dev, src_mac, ip->src, na, sizeof(na));
        }
        return;
    }
    if (p[0] == 128) {
        if (src_mac) {
            u8 reply[64];
            u32 n = net_ntohs(ip->plen);

            if (n > sizeof(reply))
                n = sizeof(reply);
            memcpy(reply, p, n);
            reply[0] = 129;
            pr_info("ipv6: rx echo request, send reply\n");
            (void)ipv6_send_icmp6(dev, src_mac, ip->src, reply, n);
        }
        return;
    }
    if (p[0] == 129) {
        u16 id = (u16)((p[4] << 8) | p[5]);
        pr_info("ipv6: rx echo reply id=%x\n", id);

        if (id == ipv6_echo_id)
            ipv6_echo_seen = true;
        return;
    }
    memset(pseudo, 0, sizeof(pseudo));
    memcpy(pseudo, ip->src, 16);
    memcpy(pseudo + 16, ip->dst, 16);
    pseudo[34] = (u8)(net_ntohs(ip->plen) >> 8);
    pseudo[35] = (u8)net_ntohs(ip->plen);
    pseudo[39] = 58;
    sum = sum16(pseudo, sizeof(pseudo)) + sum16(p, net_ntohs(ip->plen));
    csum = csum_finish(sum);
    (void)csum;
}

static int ipv6_send_icmp6(struct netdev *dev, const u8 *dst_mac,
                           const u8 *dst_ip, u8 *icmp, u32 icmp_len)
{
    u8 pkt[sizeof(struct ip6_hdr) + 64];
    struct ip6_hdr *ip = (struct ip6_hdr *)pkt;
    u8 pseudo[40];
    u32 sum;
    u16 csum;

    if (icmp_len > 64)
        return -1;
    memset(pkt, 0, sizeof(pkt));
    ip->vtcfl = 0x60000000u;
    ip->plen = (u16)icmp_len;
    ip->next = 58;
    ip->hop = 255;
    memcpy(ip->src, ipv6_local, 16);
    memcpy(ip->dst, dst_ip, 16);
    memcpy(pkt + sizeof(*ip), icmp, icmp_len);
    memset(pseudo, 0, sizeof(pseudo));
    memcpy(pseudo, ip->src, 16);
    memcpy(pseudo + 16, ip->dst, 16);
    pseudo[34] = (u8)(icmp_len >> 8);
    pseudo[35] = (u8)icmp_len;
    pseudo[39] = 58;
    sum = sum16(pseudo, sizeof(pseudo)) + sum16(icmp, icmp_len);
    csum = csum_finish(sum);
    ((struct icmp6_hdr *)(pkt + sizeof(*ip)))->csum =
        (u16)((csum << 8) | (csum >> 8));
    return eth_send(dev, dst_mac, ETH_TYPE_IPV6, pkt,
                    sizeof(*ip) + icmp_len);
}

static int ipv6_wait(volatile bool *flag, u32 ms)
{
    for (u32 i = 0; i < ms; i++) {
        net_poll();
        if (*flag)
            return 0;
        sched_sleep_ms(1);
    }
    return -1;
}

int ipv6_ping_gateway(void)
{
    struct netdev *dev = netdev_default();
    u8 gw_mac[6];
    u8 gw[16] = { 0xfe, 0xc0, 0, 0, 0, 0, 0, 0,
                  0, 0, 0, 0, 0, 0, 0, 2 };
    u8 ns[32];
    u8 echo[8];
    u8 mcast[16] = { 0xff, 0x02, 0, 0, 0, 0, 0, 0,
                     0, 0, 0, 1, 0xff, 0, 0, 2 };
    u8 mcast_mac[6] = { 0x33, 0x33, 0xff, 0x00, 0x00, 0x02 };
    u8 rtr[16] = { 0xff, 0x02, 0, 0, 0, 0, 0, 0,
                   0, 0, 0, 0, 0, 0, 0, 2 };
    u8 rtr_mac[6] = { 0x33, 0x33, 0x00, 0x00, 0x00, 0x02 };

    if (!dev)
        return -1;
    if (ipv6_router_valid) {
        memcpy(gw_mac, ipv6_router_mac, 6);
    } else if (arp_lookup(dev, IP_ADDR(10, 0, 2, 2), gw_mac) != 0) {
        arp_request(dev, IP_ADDR(10, 0, 2, 2));
        for (u32 i = 0; i < 2000; i++) {
            net_poll();
            if (arp_lookup(dev, IP_ADDR(10, 0, 2, 2), gw_mac) == 0)
                break;
            sched_sleep_ms(1);
        }
    }
    if (arp_lookup(dev, IP_ADDR(10, 0, 2, 2), gw_mac) != 0)
        return -1;
    memset(echo, 0, sizeof(echo));
    echo[0] = 133;
    ipv6_send_icmp6(dev, rtr_mac, rtr, echo, sizeof(echo));
    ipv6_wait(&ipv6_ra_seen, 1000);
    memset(ns, 0, sizeof(ns));
    ns[0] = 135;
    memcpy(ns + 8, gw, 16);
    ns[24] = 1;
    ns[25] = 1;
    memcpy(ns + 26, dev->mac, 6);
    if (ipv6_send_icmp6(dev, mcast_mac, mcast, ns, sizeof(ns)) != 0) {
        pr_info("ipv6: ns send failed\n");
        return -1;
    }
    pr_info("ipv6: NS sent gw=%02x:%02x:%02x:%02x:%02x:%02x\n",
            gw_mac[0], gw_mac[1], gw_mac[2], gw_mac[3], gw_mac[4], gw_mac[5]);
    if (ipv6_wait(&ipv6_na_seen, 2000) != 0)
        return -1;
    memset(echo, 0, sizeof(echo));
    echo[0] = 128;
    ipv6_echo_id = 0x4658;
    echo[4] = (u8)(ipv6_echo_id >> 8);
    echo[5] = (u8)ipv6_echo_id;
    echo[6] = 0;
    echo[7] = 1;
    if (ipv6_send_icmp6(dev, gw_mac, gw, echo, sizeof(echo)) != 0)
        return -1;
    if (ipv6_wait(&ipv6_echo_seen, 2000) != 0)
        return -1;
    return 0;
}

int ipv6_loopback_selftest(void)
{
    u8 pkt[48];
    struct ip6_hdr *ip = (struct ip6_hdr *)pkt;
    struct icmp6_hdr *icmp = (struct icmp6_hdr *)(pkt + sizeof(*ip));
    u8 pseudo[40];
    u32 sum;
    u16 csum;

    memset(pkt, 0, sizeof(pkt));
    ip->vtcfl = 0x60000000u;
    ip->plen = 8;
    ip->next = 58;
    ip->hop = 64;
    ip->src[15] = 1;
    ip->dst[15] = 1;
    icmp->type = 128;
    icmp->id = 1;
    icmp->seq = 1;
    memset(pseudo, 0, sizeof(pseudo));
    memcpy(pseudo, ip->src, 16);
    memcpy(pseudo + 16, ip->dst, 16);
    pseudo[35] = 8;
    pseudo[39] = 58;
    sum = sum16(pseudo, sizeof(pseudo));
    sum += sum16(icmp, 8);
    csum = csum_finish(sum);
    icmp->csum = (u16)((csum << 8) | (csum >> 8));
    sum = sum16(pseudo, sizeof(pseudo)) + sum16(icmp, 8);
    if ((ip->vtcfl >> 28) != 6 || ip->plen != 8 || ip->next != 58 ||
        ip->dst[15] != 1 || csum_finish(sum) != 0) {
        pr_err("ipv6: loopback=FAIL\n");
        return -1;
    }
    pr_info("ipv6: loopback=PASS\n");
    if (netdev_default()) {
        if (ipv6_ping_gateway() == 0)
            pr_info("ipv6: ping6 fec0::2 reply\n");
        else
            pr_info("ipv6: ping6 fec0::2 timeout\n");
    }
    return 0;
}
