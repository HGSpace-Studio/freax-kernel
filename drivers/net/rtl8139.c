/* Realtek RTL8139 (and compatible 8100/8101/8129) Ethernet driver.
 *
 * I/O-port register set, 8 KiB receive ring, four transmit descriptors.
 * Polled operation is enough for the Freax network stack. */
#include <freax/netdev.h>
#include <freax/net.h>
#include <freax/pci.h>
#include <freax/printk.h>
#include <freax/string.h>
#include <freax/mm.h>
#include <freax/errno.h>
#include <freax/spinlock.h>
#include <asm/io.h>
#include <asm/pgtable.h>

#define RTL_IDR0        0x00
#define RTL_TSD0        0x10
#define RTL_TSAD0       0x20
#define RTL_RBSTART     0x30
#define RTL_CR          0x37
#define RTL_CAPR        0x38
#define RTL_CBR         0x3A
#define RTL_IMR         0x3C
#define RTL_ISR         0x3E
#define RTL_TCR         0x40
#define RTL_RCR         0x44
#define RTL_9346CR      0x50
#define RTL_CONFIG0     0x51
#define RTL_CONFIG1     0x52

#define RTL_CR_RST      0x10
#define RTL_CR_RE       0x08
#define RTL_CR_TE       0x04

#define RTL_RX_RING     8192
#define RTL_RX_BUF      (RTL_RX_RING + 16 + 1600)
#define RTL_TX_COUNT    4
#define RTL_TX_BUF      2048

struct rtl8139 {
    struct netdev dev;
    u16 io;
    u8 *rx;
    u64 rx_phys;
    u8 *tx[RTL_TX_COUNT];
    u64 tx_phys[RTL_TX_COUNT];
    u32 rx_pos;
    u32 tx_next;
    struct spinlock lock;
};

static struct rtl8139 rtl;

static u8 rtl_read8(u16 reg) { return inb((u16)(rtl.io + reg)); }
static u16 rtl_read16(u16 reg) { return inw((u16)(rtl.io + reg)); }
static u32 rtl_read32(u16 reg) { return inl((u16)(rtl.io + reg)); }
static void rtl_write8(u16 reg, u8 v) { outb((u16)(rtl.io + reg), v); }
static void rtl_write16(u16 reg, u16 v) { outw((u16)(rtl.io + reg), v); }
static void rtl_write32(u16 reg, u32 v) { outl((u16)(rtl.io + reg), v); }

static u16 rtl_tx_status(int i)
{
    return rtl_read32((u16)(RTL_TSD0 + i * 4)) & 0xFFFF;
}

static int rtl_send(struct netdev *dev, const void *frame, usize len)
{
    struct rtl8139 *r = dev->private;
    u64 flags;
    int id;
    u32 waited;

    if (len > RTL_TX_BUF || !len)
        return -EMSGSIZE;
    flags = spin_lock_irqsave(&r->lock);
    id = (int)r->tx_next;
    memcpy(r->tx[id], frame, len);
    __sync_synchronize();
    rtl_write32((u16)(RTL_TSAD0 + id * 4), (u32)r->tx_phys[id]);
    rtl_write32((u16)(RTL_TSD0 + id * 4), (u32)len & 0x1FFF);
    for (waited = 0; waited < 2000000; waited++) {
        if (rtl_tx_status(id) & 0x8000)
            break;
        cpu_relax();
    }
    r->tx_next = ((u32)id + 1) % RTL_TX_COUNT;
    spin_unlock_irqrestore(&r->lock, flags);
    return (rtl_tx_status(id) & 0x8000) ? 0 : -EIO;
}

static int rtl_poll(struct netdev *dev)
{
    struct rtl8139 *r = dev->private;
    int done = 0;
    u8 temp[NET_MAX_FRAME];

    for (int budget = 0; budget < 64; budget++) {
        u16 cbr = rtl_read16(RTL_CBR) & 0x1FFF;
        u16 status;
        u16 len;
        u32 start;
        u32 frame_len;

        if ((u16)r->rx_pos == cbr)
            break;
        status = (u16)(r->rx[r->rx_pos] | (r->rx[r->rx_pos + 1] << 8));
        len = (u16)(r->rx[r->rx_pos + 2] | (r->rx[r->rx_pos + 3] << 8));
        if (!len) {
            r->rx_pos = cbr;
            break;
        }
        frame_len = len > 4 ? (u32)len - 4 : 0;
        if ((status & 1) && frame_len > NET_ETH_HLEN &&
            frame_len <= NET_MAX_FRAME) {
            start = (r->rx_pos + 4) % RTL_RX_RING;
            if (start + frame_len <= RTL_RX_BUF) {
                memcpy(temp, r->rx + start, frame_len);
            } else {
                u32 first = RTL_RX_RING - start;

                memcpy(temp, r->rx + start, first);
                memcpy(temp + first, r->rx, frame_len - first);
            }
            dev->rx_packets++;
            eth_input(dev, temp, frame_len);
        } else {
            dev->rx_dropped++;
        }
        r->rx_pos = (r->rx_pos + 4 + len + 3) & ~3u;
        r->rx_pos %= RTL_RX_RING;
        rtl_write16(RTL_CAPR, (u16)(r->rx_pos - 16));
        done++;
    }
    return done;
}

static const struct netdev_ops rtl8139_ops = {
    .send = rtl_send,
    .poll = rtl_poll,
};

int rtl8139_init(void)
{
    struct pci_dev pci;
    u32 bar;
    u8 mac[6];
    int valid = 0;

    if (pci_find(0x10EC, 0x8139, &pci) != 0)
        return -ENODEV;
    bar = pci_bar_base(&pci, 0);
    if (!bar || !pci_bar_is_io(&pci, 0))
        return -ENODEV;
    rtl.io = (u16)(bar & 0xFFFF);
    pci_enable(&pci);
    memset(&rtl.dev, 0, sizeof(rtl.dev));

    rtl_write8(RTL_CONFIG1, 0x80);
    rtl_write8(RTL_CR, RTL_CR_RST);
    for (int i = 0; i < 10000; i++) {
        if (!(rtl_read8(RTL_CR) & RTL_CR_RST))
            break;
        io_wait();
    }
    rtl_write8(RTL_9346CR, 0xC0);
    rtl_write8(RTL_CONFIG1, 0x80);
    rtl_write8(RTL_9346CR, 0x00);

    for (int i = 0; i < 6; i++)
        mac[i] = rtl_read8((u16)(RTL_IDR0 + i));
    for (int i = 0; i < 6; i++)
        if (mac[i]) {
            valid = 1;
            break;
        }
    if (!valid || (mac[0] & 1)) {
        mac[0] = 0x02;
        mac[1] = 0x00;
        mac[2] = 0x00;
        mac[3] = pci.bus;
        mac[4] = pci.slot;
        mac[5] = pci.func + 1;
    }
    memcpy(rtl.dev.mac, mac, 6);

    rtl.rx = kmalloc_aligned(RTL_RX_BUF, 64);
    if (!rtl.rx) {
        pr_err("rtl8139: rx buffer allocation failed\n");
        return -ENOMEM;
    }
    memset(rtl.rx, 0, RTL_RX_BUF);
    rtl.rx_phys = __pa(rtl.rx);
    for (int i = 0; i < RTL_TX_COUNT; i++) {
        rtl.tx[i] = kmalloc_aligned(RTL_TX_BUF, 16);
        if (!rtl.tx[i])
            return -ENOMEM;
        memset(rtl.tx[i], 0, RTL_TX_BUF);
        rtl.tx_phys[i] = __pa(rtl.tx[i]);
    }

    rtl_write32(RTL_TCR, 0x0300);
    rtl_write32(RTL_RCR, 0x0000008F);
    rtl_write16(RTL_IMR, 0);
    rtl_write16(RTL_ISR, 0xFFFF);
    rtl_write32(RTL_RBSTART, (u32)rtl.rx_phys);
    for (int i = 0; i < 8; i += 4)
        rtl_write32((u16)(0x08 + i), 0);
    rtl.rx_pos = 0;
    rtl_write16(RTL_CAPR, (u16)(0 - 16));
    rtl_write8(RTL_CR, RTL_CR_RE | RTL_CR_TE);
    spin_init(&rtl.lock, "rtl8139");

    strcpy(rtl.dev.name, "eth0");
    rtl.dev.mtu = NETDEV_MTU;
    rtl.dev.private = &rtl;
    rtl.dev.ops = &rtl8139_ops;
    pr_info("net: rtl8139 io=%x mac=%02x:%02x:%02x:%02x:%02x:%02x\n",
            rtl.io, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return netdev_register(&rtl.dev);
}
