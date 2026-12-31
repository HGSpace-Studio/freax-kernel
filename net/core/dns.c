#include <freax/net.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/time.h>

#define DNS_MAX_NAME 253

static u32 dns_id(void)
{
    static u32 counter = 0x1234;

    counter += 0x9E3779B9u;
    return counter ^ (u32)time_uptime_ms();
}

static int dns_encode_name(const char *name, u8 *out, usize cap, usize *used)
{
    usize o = 0;
    const char *p = name;

    while (*p) {
        const char *dot = strchr(p, '.');
        usize len = dot ? (usize)(dot - p) : strlen(p);

        if (len == 0 || len > 63 || o + 1 + len + 1 > cap)
            return -EINVAL;
        out[o++] = (u8)len;
        memcpy(out + o, p, len);
        o += len;
        if (!dot)
            break;
        p = dot + 1;
    }
    out[o++] = 0;
    *used = o;
    return 0;
}

static int dns_skip_name(const u8 *pkt, usize len, usize *off)
{
    usize p = *off;
    u32 guard = 0;

    while (p < len && guard++ < 256) {
        u8 c = pkt[p];

        if ((c & 0xC0) == 0xC0) {
            if (p + 1 >= len)
                return -EPROTO;
            p += 2;
            *off = p;
            return 0;
        }
        if (c == 0) {
            *off = p + 1;
            return 0;
        }
        if (p + 1 + c > len)
            return -EPROTO;
        p += 1 + c;
    }
    return -EPROTO;
}

int net_dns_resolve(const char *name, u32 server, u16 port, u64 timeout_ms,
                    u32 *out_ip)
{
    struct netdev *dev = netdev_default();
    u8 pkt[512];
    u8 reply[512];
    usize nlen;
    u32 id;
    u16 local_port;
    u64 deadline;
    int n;

    if (!dev)
        return -ENODEV;
    if (!name || !*name || !out_ip)
        return -EINVAL;
    if (!server)
        server = net_dns_server();
    if (!port)
        port = 53;
    id = (u16)dns_id();
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = (u8)(id >> 8);
    pkt[1] = (u8)id;
    pkt[2] = 0x01;
    pkt[3] = 0x00;
    pkt[5] = 1;
    if (dns_encode_name(name, pkt + 12, sizeof(pkt) - 12, &nlen) != 0)
        return -EINVAL;
    {
        usize o = 12 + nlen;

        pkt[o++] = 0;
        pkt[o++] = 1;
        pkt[o++] = 0;
        pkt[o++] = 1;
        n = (int)o;
    }
    local_port = (u16)(53000 + (dns_id() % 1000));
    if (udp_bind(local_port) != 0) {
        local_port = (u16)(54000 + (dns_id() % 900));
        if (udp_bind(local_port) != 0)
            return -EADDRINUSE;
    }
    if (udp_send(dev, server, local_port, port, pkt, (usize)n) != 0) {
        udp_unbind(local_port);
        return -EHOSTUNREACH;
    }
    deadline = time_uptime_ms() + timeout_ms;
    for (u32 attempt = 0; attempt < 64; attempt++) {
        u32 src = 0;
        u16 sport = 0;
        u64 left;
        int rn;

        if (time_uptime_ms() >= deadline) {
            udp_unbind(local_port);
            return -ETIMEDOUT;
        }
        left = deadline - time_uptime_ms();
        rn = udp_recv(local_port, reply, sizeof(reply), &src, &sport, left);
        if (rn < 0) {
            udp_unbind(local_port);
            return -ETIMEDOUT;
        }
        if (rn < 12 || reply[0] != (u8)(id >> 8) || reply[1] != (u8)id)
            continue;
        if ((reply[2] & 0x80) == 0)
            continue;
        if ((reply[3] & 0x0F) != 0)
            continue;
        {
            u32 qd = ((u32)reply[4] << 8) | reply[5];
            u32 an = ((u32)reply[6] << 8) | reply[7];
            usize off = 12;
            int ret = 0;
            u32 found = 0;

            for (u32 i = 0; i < qd; i++) {
                ret = dns_skip_name(reply, (usize)rn, &off);
                if (ret != 0 || off + 4 > (usize)rn) {
                    udp_unbind(local_port);
                    return -EPROTO;
                }
                off += 4;
            }
            for (u32 i = 0; i < an && ret == 0; i++) {
                u32 type;
                u32 rdlen;

                ret = dns_skip_name(reply, (usize)rn, &off);
                if (ret != 0 || off + 10 > (usize)rn)
                    break;
                type = ((u32)reply[off] << 8) | reply[off + 1];
                rdlen = ((u32)reply[off + 8] << 8) | reply[off + 9];
                off += 10;
                if (off + rdlen > (usize)rn)
                    break;
                if (type == 1 && rdlen == 4 && !found) {
                    found = ((u32)reply[off] << 24) | ((u32)reply[off + 1] << 16) |
                            ((u32)reply[off + 2] << 8) | reply[off + 3];
                    *out_ip = found;
                }
                off += rdlen;
            }
            udp_unbind(local_port);
            if (ret != 0)
                return -EPROTO;
            if (!found)
                return -ENOENT;
            return 0;
        }
    }
    udp_unbind(local_port);
    return -ETIMEDOUT;
}