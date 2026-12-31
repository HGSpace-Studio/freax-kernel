/* Realtek RTL8168/8111/8125 (RTL8169 register family) gigabit driver.
 *
 * MMIO register set, 64-bit descriptor rings, 8 KiB receive buffers.  The
 * layout follows the public RTL8168 programming model.  There is no QEMU
 * model for this part, so the driver is compiled and probe-guarded but can
 * only be exercised on real hardware. */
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

#define RTL_MAC0        0x00
#define RTL_MAC4        0x04
#define RTL_TNPDS       0x20
#define RTL_THPDS       0x28
#define RTL_CR          0x37
#define RTL_TPPOLL      0x38
#define RTL_IMR         0x3C
#define RTL_ISR         0x3E
#define RTL_TCR         0x40
#define RTL_RCR         0x44
#define RTL_9346CR      0x50
#define RTL_MTPS        0xEC
#define RTL_RMS         0xDA
#define RTL_RDSAR       0xE4

#define RTL_CR_RST      0x10
#define RTL_CR_RE       0x08
#define RTL_CR_TE       0x04
#define RTL_9346_UNLOCK 0xC0

#define RTL_RX_DESC     64
#define RTL_RX_BUF      2048
#define RTL_TX_DESC     8
#define RTL_TX_BUF      2048

#define RTL_DESC_OWN    0x80000000u
#define RTL_DESC_EOR    0x40000000u
#define RTL_TX_FS       0x20000000u
#define RTL_TX_LS       0x10000000u

struct rtl_desc {
    u32 opts1;
    u32 opts2;
    u64 addr;
} __packed;

struct rtl8168 {
    struct netdev dev;
    u64 mmio;
    struct rtl_desc *rx_ring;
    u64 rx_ring_phys;
    struct rtl_desc *tx_ring;
    u64 tx_ring_phys;
    u8 *rx_buf[RTL_RX_DESC];
    u64 rx_buf_phys[RTL_RX_DESC];
    u8 *tx_buf[RTL_TX_DESC];
    u64 tx_buf_phys[RTL_TX_DESC];
    u32 rx_next;
    u32 tx_next;
    struct spinlock lock;
};

static struct rtl8168 rtl8;

static u8 rtl8_read8(u32 off) { return mmio_read8(rtl8.mmio + off); }
static u16 rtl8_read16(u32 off) { return mmio_read16(rtl8.mmio + off); }
static u32 rtl8_read32(u32 off) { return mmio_read32(rtl8.mmio + off); }
static void rtl8_write8(u32 off, u8 v) { mmio_write8(rtl8.mmio + off, v); }
static void rtl8_write16(u32 off, u16 v) { mmio_write16(rtl8.mmio + off, v); }
static void rtl8_write32(u32 off, u32 v) { mmio_write32(rtl8.mmio + off, v); }

static int rtl8_send(struct netdev *dev, const void *frame, usize len)
{
    struct rtl8168 *r = dev->private;
    struct rtl_desc *desc;
    u64 flags;
    u32 id;
    int ok = 0;

    if (len > RTL_TX_BUF || !len)
        return -EMSGSIZE;
    flags = spin_lock_irqsave(&r->lock);
    id = r->tx_next;
    desc = &r->tx_ring[id];
    for (u32 spin = 0; spin < 200000; spin++) {
        if (!(desc->opts1 & RTL_DESC_OWN))
            break;
        cpu_relax();
    }
    memcpy(r->tx_buf[id], frame, len);
    desc->opts1 = (u32)len | RTL_TX_FS | RTL_TX_LS | RTL_DESC_OWN;
    desc->opts2 = 0;
    desc->addr = r->tx_buf_phys[id];
    __sync_synchronize();
    rtl8_write8(RTL_TPPOLL, 0x40);
    for (u32 spin = 0; spin < 2000000; spin++) {
        if (!(desc->opts1 & RTL_DESC_OWN)) {
            ok = 1;
            break;
        }
        cpu_relax();
    }
    r->tx_next = (id + 1) % RTL_TX_DESC;
    spin_unlock_irqrestore(&r->lock, flags);
    return ok ? 0 : -EIO;
}

static int rtl8_poll(struct netdev *dev)
{
    struct rtl8168 *r = dev->private;
    int done = 0;

    for (u32 budget = 0; budget < 64; budget++) {
        struct rtl_desc *desc = &r->rx_ring[r->rx_next];
        u32 opts = desc->opts1;
        u32 len = opts & 0x3FFF;

        if (opts & RTL_DESC_OWN)
            break;
        if (len > NET_ETH_HLEN && len <= NET_MAX_FRAME &&
            !(opts & 0x00008000)) {
            dev->rx_packets++;
            eth_input(dev, r->rx_buf[r->rx_next], len);
        } else {
            dev->rx_dropped++;
        }
        desc->opts1 = RTL_DESC_OWN |
                      (r->rx_next == RTL_RX_DESC - 1 ? RTL_DESC_EOR : 0);
        desc->opts2 = 0;
        __sync_synchronize();
        r->rx_next = (r->rx_next + 1) % RTL_RX_DESC;
        done++;
    }
    return done;
}

static const struct netdev_ops rtl8168_ops = {
    .send = rtl8_send,
    .poll = rtl8_poll,
};

static const u16 rtl8168_ids[] = {
    0x8168, 0x8161, 0x8111, 0x8162, 0x8110, 0x8125, 0x8160, 0x8136
};

int rtl8168_init(void)
{
    struct pci_dev pci;
    u64 bar;
    u32 size;
    u8 mac[6];
    int valid = 0;
    struct page *rx_page;
    struct page *tx_page;

    pci.vendor = 0;
    for (u32 i = 0; i < sizeof(rtl8168_ids) / sizeof(rtl8168_ids[0]); i++) {
        if (pci_find(0x10EC, rtl8168_ids[i], &pci) == 0)
            break;
        pci.vendor = 0;
    }
    if (!pci.vendor)
        return -ENODEV;
    bar = pci_bar_base64(&pci, 2);
    size = pci_bar_size(&pci, 2);
    if (!bar || pci_bar_is_io(&pci, 2) || size < 0x100) {
        bar = pci_bar_base64(&pci, 0);
        size = pci_bar_size(&pci, 0);
        if (!bar || pci_bar_is_io(&pci, 0))
            return -ENODEV;
    }
    pci_enable(&pci);
    paging_map_mmio(bar, size);
    rtl8.mmio = DIRECT_MAP_BASE + bar;
    memset(&rtl8.dev, 0, sizeof(rtl8.dev));

    rtl8_write8(RTL_9346CR, RTL_9346_UNLOCK);
    rtl8_write8(RTL_CR, RTL_CR_RST);
    for (int i = 0; i < 10000; i++) {
        if (!(rtl8_read8(RTL_CR) & RTL_CR_RST))
            break;
        io_wait();
    }
    rtl8_write8(RTL_9346CR, 0x00);
    rtl8_write8(RTL_9346CR, RTL_9346_UNLOCK);
    rtl8_write16(RTL_IMR, 0);
    rtl8_write16(RTL_ISR, 0xFFFF);
    rtl8_write8(RTL_MTPS, 0x3B);
    rtl8_write16(RTL_RMS, 0x1FFF);
    rtl8_write32(RTL_TCR, 0x03000700);
    rtl8_write32(RTL_RCR, 0x0000E70E);
    rtl8_write8(RTL_9346CR, 0x00);

    {
        u32 lo = rtl8_read32(RTL_MAC0);
        u16 hi = rtl8_read16(RTL_MAC4);

        mac[0] = (u8)lo;
        mac[1] = (u8)(lo >> 8);
        mac[2] = (u8)(lo >> 16);
        mac[3] = (u8)(lo >> 24);
        mac[4] = (u8)hi;
        mac[5] = (u8)(hi >> 8);
    }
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
    memcpy(rtl8.dev.mac, mac, 6);
    rtl8_write32(RTL_MAC0, (u32)mac[0] | ((u32)mac[1] << 8) |
                          ((u32)mac[2] << 16) | ((u32)mac[3] << 24));
    rtl8_write16(RTL_MAC4, (u16)(mac[4] | (mac[5] << 8)));

    rx_page = alloc_zeroed_page(MIGRATE_UNMOVABLE);
    tx_page = alloc_zeroed_page(MIGRATE_UNMOVABLE);
    if (!rx_page || !tx_page)
        return -ENOMEM;
    rtl8.rx_ring = page_address(rx_page);
    rtl8.tx_ring = page_address(tx_page);
    rtl8.rx_ring_phys = __pa(rtl8.rx_ring);
    rtl8.tx_ring_phys = __pa(rtl8.tx_ring);
    for (int i = 0; i < RTL_RX_DESC; i++) {
        rtl8.rx_buf[i] = kmalloc(RTL_RX_BUF);
        if (!rtl8.rx_buf[i])
            return -ENOMEM;
        rtl8.rx_buf_phys[i] = __pa(rtl8.rx_buf[i]);
        rtl8.rx_ring[i].opts1 = RTL_DESC_OWN |
                                (i == RTL_RX_DESC - 1 ? RTL_DESC_EOR : 0);
        rtl8.rx_ring[i].opts2 = 0;
        rtl8.rx_ring[i].addr = rtl8.rx_buf_phys[i];
    }
    for (int i = 0; i < RTL_TX_DESC; i++) {
        rtl8.tx_buf[i] = kmalloc(RTL_TX_BUF);
        if (!rtl8.tx_buf[i])
            return -ENOMEM;
        rtl8.tx_buf_phys[i] = __pa(rtl8.tx_buf[i]);
        memset(&rtl8.tx_ring[i], 0, sizeof(rtl8.tx_ring[i]));
        rtl8.tx_ring[i].addr = rtl8.tx_buf_phys[i];
    }
    rtl8_write32(RTL_RDSAR, (u32)rtl8.rx_ring_phys);
    rtl8_write32(RTL_RDSAR + 4, (u32)(rtl8.rx_ring_phys >> 32));
    rtl8_write32(RTL_TNPDS, (u32)rtl8.tx_ring_phys);
    rtl8_write32(RTL_TNPDS + 4, (u32)(rtl8.tx_ring_phys >> 32));
    rtl8_write32(RTL_THPDS, (u32)rtl8.tx_ring_phys);
    rtl8_write32(RTL_THPDS + 4, (u32)(rtl8.tx_ring_phys >> 32));
    spin_init(&rtl8.lock, "rtl8168");
    rtl8_write8(RTL_CR, RTL_CR_RE | RTL_CR_TE);
    rtl8_write8(RTL_TPPOLL, 0x40);

    strcpy(rtl8.dev.name, "eth0");
    rtl8.dev.mtu = NETDEV_MTU;
    rtl8.dev.private = &rtl8;
    rtl8.dev.ops = &rtl8168_ops;
    pr_info("net: rtl8168 %04x bar=%llx mac=%02x:%02x:%02x:%02x:%02x:%02x\n",
            pci.device, (unsigned long long)bar, mac[0], mac[1], mac[2],
            mac[3], mac[4], mac[5]);
    return netdev_register(&rtl8.dev);
}
