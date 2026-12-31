#include <freax/netdev.h>
#include <freax/net.h>
#include <freax/printk.h>
#include <freax/string.h>
#include <freax/sched.h>
#include <freax/errno.h>
#include <freax/spinlock.h>
#include <asm/cpu.h>

/* Serializes packet polling and TCP receive state across the netpoll
 * kthread, syscall polling loops and multiple CPUs.  Without this lock two
 * contexts can poll the same RX descriptor ring or append to the same TCP
 * receive buffer concurrently, silently corrupting streamed data. */
struct spinlock net_lock = SPINLOCK_INITIALIZER("net");

void net_poll(void)
{
    struct netdev *dev;
    u64 flags;

    flags = spin_lock_irqsave(&net_lock);
    for (dev = netdev_first(); dev; dev = netdev_next(dev)) {
        if (!dev->ops || !dev->ops->poll)
            continue;
        while (dev->ops->poll(dev) > 0)
            ;
    }
    tcp_timer_tick();
    spin_unlock_irqrestore(&net_lock, flags);
}

static void net_poll_thread(void *arg)
{
    (void)arg;
    /* Keep running even with no device yet: USB network adapters (CDC-ECM
     * tethering) register after boot and need the poller immediately. */
    for (;;) {
        net_poll();
        sched_sleep_ms(1);
    }
}

static bool wait_arp(struct netdev *dev, u32 ip, u32 timeout_ms)
{
    u8 mac[6];

    if (arp_lookup(dev, ip, mac) == 0)
        return true;
    arp_request(dev, ip);
    for (u32 i = 0; i < timeout_ms; i++) {
        net_poll();
        if (arp_lookup(dev, ip, mac) == 0)
            return true;
        sched_sleep_ms(1);
    }
    return false;
}

static void net_probe_thread(void *arg)
{
    struct netdev *dev = netdev_default();

    (void)arg;
    if (!dev)
        return;
    sched_sleep_ms(50);
    {
        struct net_dhcp_lease lease;
        bool got = false;

        /* Real NICs (and VirtualBox's 82540EM) can take longer than the first
         * 3 s window to establish link; retry before declaring failure. */
        for (int attempt = 0; attempt < 8; attempt++) {
            if (net_dhcp_run(&lease, 3000) == 0) {
                pr_info("net: dhcp %u.%u.%u.%u gw %u.%u.%u.%u dns %u.%u.%u.%u\n",
                        (lease.ip >> 24) & 0xFF, (lease.ip >> 16) & 0xFF,
                        (lease.ip >> 8) & 0xFF, lease.ip & 0xFF,
                        (lease.gateway >> 24) & 0xFF,
                        (lease.gateway >> 16) & 0xFF,
                        (lease.gateway >> 8) & 0xFF, lease.gateway & 0xFF,
                        (lease.dns >> 24) & 0xFF,
                        (lease.dns >> 16) & 0xFF,
                        (lease.dns >> 8) & 0xFF, lease.dns & 0xFF);
                got = true;
                break;
            }
            sched_sleep_ms(600);
        }
        if (!got)
            pr_info("net: dhcp timeout\n");
    }
    if (wait_arp(dev, ipv4_gateway(), 2000))
        pr_info("net: gateway %u.%u.%u.%u resolved\n",
                (ipv4_gateway() >> 24) & 0xFF, (ipv4_gateway() >> 16) & 0xFF,
                (ipv4_gateway() >> 8) & 0xFF, ipv4_gateway() & 0xFF);
    if (net_ping_test(ipv4_gateway()) == 0)
        pr_info("icmp: %u.%u.%u.%u seq=0 reply\n",
                (ipv4_gateway() >> 24) & 0xFF, (ipv4_gateway() >> 16) & 0xFF,
                (ipv4_gateway() >> 8) & 0xFF, ipv4_gateway() & 0xFF);
}

void net_init(void)
{
    bool have_nic = false;

    if (virtio_net_init() == 0 || e1000e_init() == 0 ||
        igb_init() == 0 || rtl8139_init() == 0 || rtl8168_init() == 0)
        have_nic = true;
    if (have_nic) {
        pr_info("net: eth0 up\n");
        ipv6_init();
    } else {
        pr_debug("net: no supported ethernet device\n");
    }
    kthread_create("netpoll", net_poll_thread, NULL);
    if (have_nic)
        kthread_create("netprobe", net_probe_thread, NULL);
}
