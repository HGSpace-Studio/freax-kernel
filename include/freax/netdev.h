#ifndef FREAX_NETDEV_H
#define FREAX_NETDEV_H

#include <freax/types.h>
#include <freax/spinlock.h>

#define NETDEV_NAME_LEN 16
#define NETDEV_MTU      1500
#define NET_ETH_HLEN    14
#define NET_MAX_FRAME   (NET_ETH_HLEN + NETDEV_MTU)

struct netdev;

struct netdev_ops {
    int (*send)(struct netdev *dev, const void *frame, usize len);
    int (*poll)(struct netdev *dev);
    void (*rx)(struct netdev *dev, const void *frame, usize len);
};

struct netdev {
    char name[NETDEV_NAME_LEN];
    u8 mac[6];
    u32 mtu;
    const struct netdev_ops *ops;
    void *private;
    bool up;
    u64 rx_packets;
    u64 tx_packets;
    u64 rx_dropped;
    struct netdev *next;
};

int netdev_register(struct netdev *dev);
int netdev_unregister(struct netdev *dev);
int netdev_send(struct netdev *dev, const void *frame, usize len);
struct netdev *netdev_first(void);
struct netdev *netdev_next(struct netdev *dev);
struct netdev *netdev_by_name(const char *name);
struct netdev *netdev_default(void);
u32 netdev_count(void);
void netdev_rx_redirect(struct netdev *from, struct netdev *to);
void netdev_rx_redirect_clear(struct netdev *to);
struct netdev *netdev_rx_redirect_to(struct netdev *dev);

void net_init(void);
int virtio_net_init(void);
int e1000e_init(void);
int igb_init(void);
int rtl8139_init(void);
int rtl8168_init(void);
void net_poll(void);
extern struct spinlock net_lock;

#endif
