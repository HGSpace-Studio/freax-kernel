#include <freax/net.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>

#define ARP_TABLE_SIZE 16
#define ARP_OP_REQUEST 1
#define ARP_OP_REPLY   2
#define ARP_HWTYPE_ETH 1
#define ARP_HLEN       6
#define ARP_PLEN       4

struct arp_entry {
    bool used;
    u32 ip;
    u8 mac[6];
};

static struct arp_entry arp_table[ARP_TABLE_SIZE];
static u32 arp_used;

static void fmt_ip(u32 ip, char *out)
{
    usize n = 0;

    for (int i = 3; i >= 0; i--) {
        u32 part = (ip >> (i * 8)) & 0xFF;
        char digit[4];
        int k = 0;

        if (part == 0) {
            digit[k++] = '0';
        } else {
            while (part) {
                digit[k++] = (char)('0' + part % 10);
                part /= 10;
            }
        }
        while (k > 0)
            out[n++] = digit[--k];
        if (i)
            out[n++] = '.';
    }
    out[n] = 0;
}

static void fmt_mac(const u8 *mac, char *out)
{
    static const char hex[] = "0123456789abcdef";
    usize n = 0;

    for (int i = 0; i < 6; i++) {
        out[n++] = hex[mac[i] >> 4];
        out[n++] = hex[mac[i] & 15];
        if (i != 5)
            out[n++] = ':';
    }
    out[n] = 0;
}

static struct arp_entry *arp_find(u32 ip)
{
    for (u32 i = 0; i < ARP_TABLE_SIZE; i++)
        if (arp_table[i].used && arp_table[i].ip == ip)
            return &arp_table[i];
    return NULL;
}

static void arp_store(u32 ip, const u8 *mac)
{
    struct arp_entry *e = arp_find(ip);

    if (!e) {
        for (u32 i = 0; i < ARP_TABLE_SIZE; i++) {
            if (!arp_table[i].used) {
                e = &arp_table[i];
                e->used = true;
                arp_used++;
                break;
            }
        }
    }
    if (!e)
        e = &arp_table[arp_used % ARP_TABLE_SIZE];
    e->ip = ip;
    memcpy(e->mac, mac, 6);
}

int arp_lookup(struct netdev *dev, u32 ip, u8 *mac)
{
    struct arp_entry *e;

    if (!dev || !mac)
        return -EINVAL;
    if (ip == IP_ADDR(255, 255, 255, 255)) {
        memset(mac, 0xFF, 6);
        return 0;
    }
    e = arp_find(ip);
    if (!e)
        return -ENOENT;
    memcpy(mac, e->mac, 6);
    return 0;
}

int arp_request(struct netdev *dev, u32 ip)
{
    struct arp_pkt pkt;
    u32 local = ipv4_local_ip();
    char ipbuf[20];

    if (!dev)
        return -EINVAL;
    pkt.htype = net_htons(ARP_HWTYPE_ETH);
    pkt.ptype = net_htons(ETH_TYPE_IPV4);
    pkt.hlen = ARP_HLEN;
    pkt.plen = ARP_PLEN;
    pkt.op = net_htons(ARP_OP_REQUEST);
    memcpy(pkt.sha, dev->mac, 6);
    pkt.spa = net_htonl(local);
    memset(pkt.tha, 0, 6);
    pkt.tpa = net_htonl(ip);
    fmt_ip(ip, ipbuf);
    pr_info("arp: who-has %s tell %u.%u.%u.%u\n", ipbuf,
            (local >> 24) & 0xFF, (local >> 16) & 0xFF,
            (local >> 8) & 0xFF, local & 0xFF);
    return eth_broadcast(dev, ETH_TYPE_ARP, &pkt, sizeof(pkt));
}

static void arp_reply(struct netdev *dev, const struct arp_pkt *req)
{
    struct arp_pkt pkt;

    pkt.htype = net_htons(ARP_HWTYPE_ETH);
    pkt.ptype = net_htons(ETH_TYPE_IPV4);
    pkt.hlen = ARP_HLEN;
    pkt.plen = ARP_PLEN;
    pkt.op = net_htons(ARP_OP_REPLY);
    memcpy(pkt.sha, dev->mac, 6);
    pkt.spa = req->tpa;
    memcpy(pkt.tha, req->sha, 6);
    pkt.tpa = req->spa;
    eth_send(dev, req->sha, ETH_TYPE_ARP, &pkt, sizeof(pkt));
}

void arp_input(struct netdev *dev, const void *frame, usize len)
{
    const struct arp_pkt *pkt = frame;
    u32 spa;
    u16 op;

    if (len < sizeof(*pkt))
        return;
    if (net_ntohs(pkt->htype) != ARP_HWTYPE_ETH ||
        net_ntohs(pkt->ptype) != ETH_TYPE_IPV4)
        return;
    if (pkt->hlen != ARP_HLEN || pkt->plen != ARP_PLEN)
        return;
    spa = net_ntohl(pkt->spa);
    op = net_ntohs(pkt->op);
    arp_store(spa, pkt->sha);
    if (op == ARP_OP_REQUEST) {
        if (spa != ipv4_local_ip() && net_ntohl(pkt->tpa) == ipv4_local_ip())
            arp_reply(dev, pkt);
        return;
    }
    if (op == ARP_OP_REPLY) {
        char macbuf[24];
        char ipbuf[20];

        fmt_mac(pkt->sha, macbuf);
        fmt_ip(spa, ipbuf);
        pr_info("arp: reply %s %s\n", macbuf, ipbuf);
    }
}

void arp_show(void)
{
    char ipbuf[20];
    char macbuf[24];

    for (u32 i = 0; i < ARP_TABLE_SIZE; i++) {
        if (!arp_table[i].used)
            continue;
        fmt_ip(arp_table[i].ip, ipbuf);
        fmt_mac(arp_table[i].mac, macbuf);
        pr_info("arp: %s -> %s\n", ipbuf, macbuf);
    }
}

u32 arp_count(void)
{
    u32 n = 0;

    for (u32 i = 0; i < ARP_TABLE_SIZE; i++)
        if (arp_table[i].used)
            n++;
    return n;
}
