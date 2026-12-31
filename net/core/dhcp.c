#include <freax/net.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/time.h>
#include <freax/spinlock.h>
#include <freax/sched.h>
#include <freax/fs.h>

#define DHCP_OPT_SUBNET    1
#define DHCP_OPT_ROUTER    3
#define DHCP_OPT_DNS       6
#define DHCP_OPT_REQ_IP    50
#define DHCP_OPT_LEASE     51
#define DHCP_OPT_MSG_TYPE  53
#define DHCP_OPT_SERVER    54
#define DHCP_OPT_T1        58
#define DHCP_OPT_T2        59
#define DHCP_OPT_PARAMS    55
#define DHCP_OPT_END       255

static u32 dns_server;
static struct net_dhcp_lease cached_lease;
static bool cached_valid;
static struct spinlock lease_lock = SPINLOCK_INITIALIZER("dhcp-lease");
static struct spinlock run_lock = SPINLOCK_INITIALIZER("dhcp-run");
static bool run_busy;

static const u8 *opt_find(const u8 *opts, usize len, u8 code, u32 *out_len)
{
    usize i = 0;

    while (i < len) {
        u8 c = opts[i];

        if (c == 0) {
            i++;
            continue;
        }
        if (c == DHCP_OPT_END)
            break;
        if (i + 1 >= len)
            break;
        {
            u8 n = opts[i + 1];

            if (i + 2 + n > len)
                break;
            if (c == code) {
                if (out_len)
                    *out_len = n;
                return opts + i + 2;
            }
            i += 2 + n;
        }
    }
    return NULL;
}

static u32 opt_u32(const u8 *opts, usize len, u8 code, u32 fallback)
{
    u32 n = 0;
    const u8 *p = opt_find(opts, len, code, &n);

    if (!p || n < 4)
        return fallback;
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

static usize build_packet(u8 *pkt, struct netdev *dev, u8 type, u32 xid,
                          u32 req_ip, u32 server)
{
    usize o = 240;

    memset(pkt, 0, 320);
    pkt[0] = 1;
    pkt[1] = 1;
    pkt[2] = 6;
    pkt[3] = 0;
    pkt[4] = (u8)(xid >> 24);
    pkt[5] = (u8)(xid >> 16);
    pkt[6] = (u8)(xid >> 8);
    pkt[7] = (u8)xid;
    pkt[10] = 0x80;
    memcpy(pkt + 28, dev->mac, 6);
    pkt[236] = 0x63;
    pkt[237] = 0x82;
    pkt[238] = 0x53;
    pkt[239] = 0x63;
    pkt[o++] = DHCP_OPT_MSG_TYPE;
    pkt[o++] = 1;
    pkt[o++] = type;
    pkt[o++] = DHCP_OPT_PARAMS;
    pkt[o++] = 4;
    pkt[o++] = DHCP_OPT_SUBNET;
    pkt[o++] = DHCP_OPT_ROUTER;
    pkt[o++] = DHCP_OPT_DNS;
    pkt[o++] = DHCP_OPT_LEASE;
    if (type == 3 && req_ip) {
        pkt[o++] = DHCP_OPT_REQ_IP;
        pkt[o++] = 4;
        pkt[o++] = (u8)(req_ip >> 24);
        pkt[o++] = (u8)(req_ip >> 16);
        pkt[o++] = (u8)(req_ip >> 8);
        pkt[o++] = (u8)req_ip;
    }
    if (type == 3 && server) {
        pkt[o++] = DHCP_OPT_SERVER;
        pkt[o++] = 4;
        pkt[o++] = (u8)(server >> 24);
        pkt[o++] = (u8)(server >> 16);
        pkt[o++] = (u8)(server >> 8);
        pkt[o++] = (u8)server;
    }
    pkt[o++] = DHCP_OPT_END;
    return 300;
}

static int wait_reply(u32 xid, u8 want_type, u8 *out, usize cap,
                      struct net_dhcp_lease *lease, u64 deadline)
{
    struct netdev *dev = netdev_default();
    u32 server = 0;

    while (time_uptime_ms() < deadline) {
        u32 src = 0;
        u16 sport = 0;
        u64 left = deadline - time_uptime_ms();
        int n = udp_recv(68, out, cap, &src, &sport, left);

        if (n < 0)
            return -ETIMEDOUT;
        if (n < 244) {
            pr_debug("dhcp: short reply %d\n", n);
            continue;
        }
        {
            u32 dl = 0;
            const u8 *dt = opt_find(out + 240, (usize)n - 240, DHCP_OPT_MSG_TYPE,
                                    &dl);

            pr_debug("dhcp: rx n=%d op=%u xid=%02x%02x%02x%02x type=%u\n", n,
                     out[0], out[4], out[5], out[6], out[7],
                     dt && dl ? dt[0] : 0);
        }
        if (out[0] != 2)
            continue;
        if ((((u32)out[4] << 24) | ((u32)out[5] << 16) | ((u32)out[6] << 8) |
             out[7]) != xid)
            continue;
        if (out[236] != 0x63 || out[237] != 0x82 || out[238] != 0x53 ||
            out[239] != 0x63)
            continue;
        {
            u32 tlen = 0;
            const u8 *t = opt_find(out + 240, (usize)n - 240,
                                   DHCP_OPT_MSG_TYPE, &tlen);

            if (!t || tlen < 1 || t[0] != want_type)
                continue;
        }
        server = opt_u32(out + 240, (usize)n - 240, DHCP_OPT_SERVER, 0);
        if (lease) {
            lease->ip = ((u32)out[16] << 24) | ((u32)out[17] << 16) |
                        ((u32)out[18] << 8) | out[19];
            lease->mask = opt_u32(out + 240, (usize)n - 240, DHCP_OPT_SUBNET, 0);
            lease->gateway = opt_u32(out + 240, (usize)n - 240, DHCP_OPT_ROUTER, 0);
            lease->dns = opt_u32(out + 240, (usize)n - 240, DHCP_OPT_DNS, 0);
            lease->server = server;
            lease->lease_secs = opt_u32(out + 240, (usize)n - 240,
                                        DHCP_OPT_LEASE, 0);
        }
        (void)dev;
        (void)sport;
        return 0;
    }
    return -ETIMEDOUT;
}

static int dhcp_run_once(struct net_dhcp_lease *lease, u64 timeout_ms)
{
    struct netdev *dev = netdev_default();
    u8 pkt[320];
    u8 reply[1024];
    u32 xid;
    u64 deadline;
    int ret;

    if (!dev)
        return -ENODEV;
    if (!lease)
        return -EINVAL;
    memset(lease, 0, sizeof(*lease));
    udp_unbind(68);
    ret = udp_bind(68);
    if (ret)
        return ret;
    {
        static u32 seq;

        seq += 0x9E3779B9u;
        xid = seq ^ (u32)time_uptime_ms();
    }
    deadline = time_uptime_ms() + timeout_ms;
    {
        usize n = build_packet(pkt, dev, 1, xid, 0, 0);

        if (udp_send(dev, IP_ADDR(255, 255, 255, 255), 68, 67, pkt, n) != 0) {
            udp_unbind(68);
            return -EHOSTUNREACH;
        }
    }
    ret = wait_reply(xid, 2, reply, sizeof(reply), lease, deadline);
    if (ret != 0) {
        udp_unbind(68);
        return ret;
    }
    {
        u32 server = lease->server;
        u32 offered = lease->ip;
        usize n = build_packet(pkt, dev, 3, xid, offered, server);

        deadline = time_uptime_ms() + timeout_ms;
        if (udp_send(dev, IP_ADDR(255, 255, 255, 255), 68, 67, pkt, n) != 0) {
            udp_unbind(68);
            return -EHOSTUNREACH;
        }
    }
    ret = wait_reply(xid, 5, reply, sizeof(reply), lease, deadline);
    udp_unbind(68);
    if (ret != 0)
        return ret;
    if (!lease->ip || !lease->mask || !lease->gateway || !lease->dns)
        return -EINVAL;
    ipv4_configure(lease->ip, lease->mask, lease->gateway);
    dns_server = lease->dns;
    {
        u64 flags = spin_lock_irqsave(&lease_lock);

        cached_lease = *lease;
        cached_valid = true;
        spin_unlock_irqrestore(&lease_lock, flags);
    }
    {
        char resolv[160];

        snprintf(resolv, sizeof(resolv),
                 "nameserver %u.%u.%u.%u\n"
                 "nameserver 1.1.1.1\n"
                 "nameserver 8.8.8.8\n",
                 (unsigned)(lease->dns >> 24) & 255u,
                 (unsigned)(lease->dns >> 16) & 255u,
                 (unsigned)(lease->dns >> 8) & 255u,
                 (unsigned)lease->dns & 255u);
        fs_write_small_text("/etc/resolv.conf", resolv);
    }
    return 0;
}

bool net_dhcp_have_lease(void)
{
    u64 flags = spin_lock_irqsave(&lease_lock);
    bool ok = cached_valid;

    spin_unlock_irqrestore(&lease_lock, flags);
    return ok;
}

void net_dhcp_get_lease(struct net_dhcp_lease *out)
{
    u64 flags;

    if (!out)
        return;
    flags = spin_lock_irqsave(&lease_lock);
    if (cached_valid)
        *out = cached_lease;
    else
        memset(out, 0, sizeof(*out));
    spin_unlock_irqrestore(&lease_lock, flags);
}

/* Forget the lease and drop the global IPv4 configuration.  Used when the
 * adapter that provided it is unplugged. */
void net_dhcp_clear(void)
{
    u64 flags = spin_lock_irqsave(&lease_lock);

    cached_valid = false;
    memset(&cached_lease, 0, sizeof(cached_lease));
    spin_unlock_irqrestore(&lease_lock, flags);
    dns_server = 0;
    ipv4_configure(0, 0, 0);
}

int net_dhcp_run(struct net_dhcp_lease *lease, u64 timeout_ms)
{
    u64 flags;
    int ret;

    for (;;) {
        flags = spin_lock_irqsave(&run_lock);
        if (!run_busy) {
            run_busy = true;
            spin_unlock_irqrestore(&run_lock, flags);
            break;
        }
        spin_unlock_irqrestore(&run_lock, flags);
        sched_sleep_ms(10);
    }
    ret = dhcp_run_once(lease, timeout_ms);
    flags = spin_lock_irqsave(&run_lock);
    run_busy = false;
    spin_unlock_irqrestore(&run_lock, flags);
    return ret;
}

u32 net_dns_server(void)
{
    return dns_server ? dns_server : IP_ADDR(10, 0, 2, 3);
}

void net_dns_set_server(u32 server)
{
    dns_server = server;
}