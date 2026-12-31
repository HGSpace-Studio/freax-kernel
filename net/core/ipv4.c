#include <freax/net.h>
#include <freax/netfilter.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/sched.h>

#define IPV4_HDR_LEN 20
#define IPV4_TTL     64
#define IPV4_DF      0x4000

static u32 local_ip = IP_ADDR(10, 0, 2, 15);
static u32 local_mask = IP_ADDR(255, 255, 255, 0);
static u32 local_gw = IP_ADDR(10, 0, 2, 2);
static u16 ip_id;

void ipv4_configure(u32 ip, u32 mask, u32 gw)
{
    local_ip = ip;
    local_mask = mask;
    local_gw = gw;
}

u32 ipv4_local_ip(void)
{
    return local_ip;
}

u32 ipv4_netmask(void)
{
    return local_mask;
}

u32 ipv4_gateway(void)
{
    return local_gw;
}

static int ipv4_resolve(struct netdev *dev, u32 dst, u8 *mac)
{
    u32 nexthop = dst;

    if (dst == IP_ADDR(255, 255, 255, 255)) {
        memset(mac, 0xFF, 6);
        return 0;
    }
    if ((dst & local_mask) != (local_ip & local_mask))
        nexthop = local_gw;
    if (arp_lookup(dev, nexthop, mac) == 0)
        return 0;
    arp_request(dev, nexthop);
    for (int i = 0; i < 400; i++) {
        net_poll();
        if (arp_lookup(dev, nexthop, mac) == 0)
            return 0;
        sched_sleep_ms(1);
    }
    return -EHOSTUNREACH;
}

int ipv4_send(struct netdev *dev, u32 dst, u8 proto, const void *payload,
              usize len)
{
    u8 pkt[NET_MAX_FRAME];
    struct ipv4_hdr *ip = (struct ipv4_hdr *)pkt;
    u8 mac[6];
    usize total = IPV4_HDR_LEN + len;
    int ret;

    if (!dev)
        return -EINVAL;
    if (total > sizeof(pkt))
        return -EMSGSIZE;
    if ((dst & 0xFF000000u) == 0x7F000000u) {
        extern int net_loopback_send(struct netdev *dev, u32 dst, u8 proto,
                                     const void *payload, usize len);

        return net_loopback_send(dev, dst, proto, payload, len);
    }
    if (nf_should_drop(local_ip, dst, proto))
        return -EACCES;
    ret = ipv4_resolve(dev, dst, mac);
    if (ret)
        return ret;
    memset(ip, 0, IPV4_HDR_LEN);
    ip->version_ihl = 0x45;
    ip->tos = 0;
    ip->total_len = net_htons((u16)total);
    ip->id = net_htons(ip_id++);
    ip->frag_off = net_htons(IPV4_DF);
    ip->ttl = IPV4_TTL;
    ip->proto = proto;
    ip->src = net_htonl(local_ip);
    ip->dst = net_htonl(dst);
    ip->checksum = 0;
    ip->checksum = net_htons(net_checksum(ip, IPV4_HDR_LEN));
    if (len)
        memcpy(pkt + IPV4_HDR_LEN, payload, len);
    return eth_send(dev, mac, ETH_TYPE_IPV4, pkt, total);
}

void ipv4_input(struct netdev *dev, const void *frame, usize len)
{
    const struct ipv4_hdr *ip = frame;
    usize hlen;
    usize total;
    const u8 *payload;
    u32 src;
    u32 dst;

    if (len < IPV4_HDR_LEN)
        return;
    if ((ip->version_ihl >> 4) != 4)
        return;
    hlen = (usize)(ip->version_ihl & 0x0F) * 4;
    if (hlen < IPV4_HDR_LEN || hlen > len)
        return;
    if (net_checksum(ip, hlen) != 0)
        return;
    total = net_ntohs(ip->total_len);
    if (total < hlen || total > len)
        return;
    if ((net_ntohs(ip->frag_off) & 0x3FFF) != 0)
        return;
    src = net_ntohl(ip->src);
    payload = (const u8 *)frame + hlen;
    dst = net_ntohl(ip->dst);
    if (dst != local_ip && dst != 0xFFFFFFFFu &&
        dst != (local_ip | ~local_mask) && local_ip != IP_ANY)
        return;
    if (nf_should_drop(src, dst, ip->proto))
        return;
    switch (ip->proto) {
    case IP_PROTO_ICMP:
        icmp_input(dev, src, payload, total - hlen);
        break;
    case IP_PROTO_UDP:
        udp_input(dev, src, dst, payload, total - hlen);
        break;
    case IP_PROTO_TCP:
        tcp_input(dev, src, payload, total - hlen);
        break;
    default:
        break;
    }
}
