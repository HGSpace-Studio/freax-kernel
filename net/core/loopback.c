#include <freax/net.h>
#include <freax/string.h>
#include <freax/errno.h>

volatile bool net_loopback_active;

int net_loopback_send(struct netdev *dev, u32 dst, u8 proto, const void *payload,
                      usize len)
{
    bool prev = net_loopback_active;

    net_loopback_active = true;
    switch (proto) {
    case IP_PROTO_ICMP:
        icmp_input(dev, dst, payload, len);
        break;
    case IP_PROTO_UDP:
        udp_input(dev, dst, dst, payload, len);
        break;
    case IP_PROTO_TCP:
        tcp_input(dev, dst, payload, len);
        break;
    default:
        net_loopback_active = prev;
        return -EOPNOTSUPP;
    }
    net_loopback_active = prev;
    return 0;
}