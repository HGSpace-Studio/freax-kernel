#include <freax/netdev.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>

static struct netdev *netdevs;
static u32 netdev_total;
static struct netdev *rx_redirect_from;
static struct netdev *rx_redirect_to;

int netdev_register(struct netdev *dev)
{
    struct netdev *pos;

    if (!dev || !dev->ops || !dev->ops->send)
        return -EINVAL;
    for (pos = netdevs; pos; pos = pos->next)
        if (pos == dev)
            return -EEXIST;
    dev->mtu = dev->mtu ? dev->mtu : NETDEV_MTU;
    dev->up = true;
    dev->next = netdevs;
    netdevs = dev;
    netdev_total++;
    return 0;
}

int netdev_unregister(struct netdev *dev)
{
    struct netdev **pp = &netdevs;

    while (*pp) {
        if (*pp == dev) {
            *pp = dev->next;
            dev->next = NULL;
            if (netdev_total)
                netdev_total--;
            return 0;
        }
        pp = &(*pp)->next;
    }
    return -ENODEV;
}

int netdev_send(struct netdev *dev, const void *frame, usize len)
{
    usize max;
    int ret;

    if (!dev || !frame)
        return -EINVAL;
    max = (usize)dev->mtu + NET_ETH_HLEN;
    if (len < NET_ETH_HLEN || len > max)
        return -EMSGSIZE;
    if (!dev->up || !dev->ops || !dev->ops->send)
        return -ENODEV;
    ret = dev->ops->send(dev, frame, len);
    if (ret == 0)
        dev->tx_packets++;
    return ret;
}

struct netdev *netdev_first(void)
{
    return netdevs;
}

struct netdev *netdev_next(struct netdev *dev)
{
    return dev ? dev->next : NULL;
}

struct netdev *netdev_by_name(const char *name)
{
    struct netdev *pos;

    for (pos = netdevs; pos; pos = pos->next)
        if (!strcmp(pos->name, name))
            return pos;
    return NULL;
}

struct netdev *netdev_default(void)
{
    return netdevs;
}

u32 netdev_count(void)
{
    return netdev_total;
}

void netdev_rx_redirect(struct netdev *from, struct netdev *to)
{
    rx_redirect_from = from;
    rx_redirect_to = to;
}

void netdev_rx_redirect_clear(struct netdev *to)
{
    if (rx_redirect_to == to) {
        rx_redirect_from = NULL;
        rx_redirect_to = NULL;
    }
}

struct netdev *netdev_rx_redirect_to(struct netdev *dev)
{
    if (dev && rx_redirect_from == dev && rx_redirect_to &&
        rx_redirect_to != dev && rx_redirect_to->up)
        return rx_redirect_to;
    return NULL;
}
