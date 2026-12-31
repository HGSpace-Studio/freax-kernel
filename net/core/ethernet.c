#include <freax/net.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>

static u32 sum16(const void *data, usize len)
{
    const u8 *p = data;
    u32 sum = 0;

    while (len > 1) {
        sum += (u32)p[0] << 8 | p[1];
        p += 2;
        len -= 2;
    }
    if (len)
        sum += (u32)p[0] << 8;
    return sum;
}

static u16 fold(u32 sum)
{
    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);
    return (u16)~sum;
}

u16 net_checksum(const void *data, usize len)
{
    return fold(sum16(data, len));
}

u16 net_checksum_pseudo(u32 src, u32 dst, u8 proto, const void *data, usize len)
{
    u32 sum = 0;

    sum += (src >> 16) & 0xFFFF;
    sum += src & 0xFFFF;
    sum += (dst >> 16) & 0xFFFF;
    sum += dst & 0xFFFF;
    sum += proto;
    sum += (u32)len;
    sum += sum16(data, len);
    return fold(sum);
}

void eth_input(struct netdev *dev, const void *frame, usize len)
{
    struct netdev *redir;
    const struct eth_hdr *eth = frame;
    const u8 *payload;
    usize plen;
    u16 type;

    if (len < NET_ETH_HLEN)
        return;
    redir = netdev_rx_redirect_to(dev);
    if (redir) {
        redir->rx_packets++;
        if (redir->ops && redir->ops->rx)
            redir->ops->rx(redir, frame, len);
        else
            eth_input(redir, frame, len);
        return;
    }
    payload = (const u8 *)frame + NET_ETH_HLEN;
    plen = len - NET_ETH_HLEN;
    type = net_ntohs(eth->type);
    if (type == ETH_TYPE_ARP) {
        arp_input(dev, payload, plen);
        return;
    }
    if (type == ETH_TYPE_IPV4)
        ipv4_input(dev, payload, plen);
    else if (type == ETH_TYPE_IPV6)
        ipv6_input(dev, payload, plen, eth->src);
}

int eth_send(struct netdev *dev, const u8 *dst, u16 type, const void *payload,
             usize len)
{
    u8 frame[NET_MAX_FRAME];
    struct eth_hdr *eth = (struct eth_hdr *)frame;
    usize total;

    if (!dev || !dst)
        return -EINVAL;
    total = NET_ETH_HLEN + len;
    if (total > sizeof(frame))
        return -EMSGSIZE;
    memcpy(eth->dst, dst, 6);
    memcpy(eth->src, dev->mac, 6);
    eth->type = net_htons(type);
    if (len)
        memcpy(frame + NET_ETH_HLEN, payload, len);
    return netdev_send(dev, frame, total);
}

int eth_broadcast(struct netdev *dev, u16 type, const void *payload, usize len)
{
    static const u8 mac[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

    return eth_send(dev, mac, type, payload, len);
}
