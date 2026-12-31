/* Intel 82576/82580/I350 (igb family) gigabit driver.
 *
 * PCI 8086:10c9 (82576, also emulated by QEMU igb), 10e6/10e7, 150e/150f,
 * 1520..1524 (I350). BAR0 MMIO, legacy RX/TX descriptor rings, NVM/RAL MAC
 * bring-up, polling completion, netdev registration. No interrupts: the
 * generic net_poll() thread polls the rings each tick like other Freax NICs.
 */
#include <freax/netdev.h>
#include <freax/net.h>
#include <freax/pci.h>
#include <freax/printk.h>
#include <freax/string.h>
#include <freax/mm.h>
#include <freax/errno.h>
#include <freax/spinlock.h>
#include <asm/io.h>
#include <asm/cpu.h>
#include <asm/pgtable.h>

#define IGB_VENDOR 0x8086

static const struct {
    u16 device;
    const char *name;
} igb_models[] = {
    { 0x10C9, "82576" },
    { 0x10E6, "82576" },
    { 0x10E7, "82576" },
    { 0x150E, "82580" },
    { 0x150F, "82580" },
    { 0x1520, "I350" },
    { 0x1521, "I350" },
    { 0x1522, "I350" },
    { 0x1523, "I350" },
    { 0x1524, "I350" },
};

#define IGB_CTRL      0x00000
#define IGB_STATUS    0x00008
#define IGB_EERD      0x00014
#define IGB_MDIC      0x00020
#define IGB_ICR       0x000C0
#define IGB_ITR       0x000C4
#define IGB_IMS       0x000D0
#define IGB_IMC       0x000D8
#define IGB_RCTL      0x00100
#define IGB_TCTL      0x00400
#define IGB_TIPG      0x00410
/* 82576/igb queue register block (QEMU igb and Linux igb layout). */
#define IGB_RDBAL     0x0C000
#define IGB_RDBAH     0x0C004
#define IGB_RDLEN     0x0C008
#define IGB_SRRCTL0   0x0C00C
#define IGB_RDH       0x0C010
#define IGB_RDT       0x0C018
#define IGB_RXDCTL0   0x0C028
#define IGB_TDBAL     0x0E000
#define IGB_TDBAH     0x0E004
#define IGB_TDLEN     0x0E008
#define IGB_TDH       0x0E010
#define IGB_TDT       0x0E018
#define IGB_TXDCTL0   0x0E028
#define IGB_MTA       0x05200
#define IGB_RAL0      0x05400
#define IGB_RAH0      0x05404

#define IGB_STATUS_LU    (1u << 1)

#define IGB_CTRL_RST     (1u << 26)
#define IGB_CTRL_SLU     (1u << 6)
#define IGB_RCTL_EN      (1u << 1)
#define IGB_RCTL_BAM     (1u << 15)
#define IGB_RCTL_BSIZE_2048 0u
#define IGB_RCTL_SECRC   (1u << 26)
#define IGB_TCTL_EN      (1u << 1)
#define IGB_TCTL_PSP     (1u << 3)
#define IGB_TCTL_CT      (0x10u << 4)
#define IGB_TCTL_COLD    (0x40u << 12)
#define IGB_TIPG_DEFAULT 0x0060200Au

#define IGB_RXD_STAT_DD  0x01
#define IGB_RXD_STAT_EOP 0x02
#define IGB_TXD_CMD_EOP  0x01000000u
#define IGB_TXD_CMD_IFCS 0x02000000u
#define IGB_TXD_CMD_RS   0x08000000u
#define IGB_TXD_CMD_DEXT 0x20000000u
#define IGB_TXD_DTYP_D   0x00300000u
#define IGB_TXD_STAT_DD  0x00000001u
#define IGB_RXDCTL_ENABLE 0x02000000u
#define IGB_SRRCTL_ADV_ONEBUF 0x02000000u
#define IGB_SRRCTL_BSIZEPKT_2K 0x00000002u

#define IGB_RING_COUNT 64
#define IGB_BUF_SIZE   2048
#define IGB_TX_SPINS   400000

/* 82576 "advanced" descriptor formats (16 bytes each). */
struct igb_rx_desc {
    u64 pkt_addr;   /* read: packet buffer; writeback: pkt_info/rss */
    u64 hdr_addr;   /* writeback: status_error (low 32), length (bits 32..47) */
} __attribute__((packed));

struct igb_tx_desc {
    u64 buffer_addr;
    u32 cmd_type_len;
    u32 olinfo_status;
} __attribute__((packed));

struct igb {
    struct netdev dev;
    struct pci_dev pci;
    const char *model;
    u64 mmio;
    struct igb_rx_desc *rx_ring;
    struct igb_tx_desc *tx_ring;
    u64 rx_ring_phys;
    u64 tx_ring_phys;
    u8 *rx_buf[IGB_RING_COUNT];
    u64 rx_buf_phys[IGB_RING_COUNT];
    u8 *tx_buf[IGB_RING_COUNT];
    u64 tx_buf_phys[IGB_RING_COUNT];
    u32 rx_next;
    u32 tx_next;
    struct spinlock lock;
};

static struct igb igb_dev;

static u32 igb_read(struct igb *e, u32 reg)
{
    return mmio_read32(e->mmio + reg);
}

static void igb_write(struct igb *e, u32 reg, u32 val)
{
    mmio_write32(e->mmio + reg, val);
}

/* 82574 NVM access through EERD: word address in bits 2..9, data in 16..31. */
static bool igb_nvm_read(struct igb *e, u32 word, u16 *out)
{
    u32 val;

    igb_write(e, IGB_EERD, (word << 2) | 1u);
    for (u32 i = 0; i < 10000; i++) {
        val = igb_read(e, IGB_EERD);
        if (val & 2u) {
            *out = (u16)(val >> 16);
            return true;
        }
        cpu_relax();
    }
    return false;
}

static bool mac_is_unicast(const u8 *mac)
{
    for (int i = 0; i < 6; i++)
        if (mac[i])
            return !(mac[0] & 1) && !(mac[0] == 0xFF && mac[1] == 0xFF);
    return false;
}

static bool igb_read_mac(struct igb *e, u8 *mac)
{
    u32 ral = igb_read(e, IGB_RAL0);
    u32 rah = igb_read(e, IGB_RAH0);

    mac[0] = (u8)ral;
    mac[1] = (u8)(ral >> 8);
    mac[2] = (u8)(ral >> 16);
    mac[3] = (u8)(ral >> 24);
    mac[4] = (u8)rah;
    mac[5] = (u8)(rah >> 8);
    if ((rah & (1u << 31)) && mac_is_unicast(mac))
        return true;

    u16 w0, w1, w2;

    if (!igb_nvm_read(e, 0, &w0) || !igb_nvm_read(e, 1, &w1) ||
        !igb_nvm_read(e, 2, &w2))
        return false;
    mac[0] = (u8)w0;
    mac[1] = (u8)(w0 >> 8);
    mac[2] = (u8)w1;
    mac[3] = (u8)(w1 >> 8);
    mac[4] = (u8)w2;
    mac[5] = (u8)(w2 >> 8);
    return mac_is_unicast(mac);
}

static void igb_program_mac(struct igb *e, const u8 *mac)
{
    u32 ral = (u32)mac[0] | ((u32)mac[1] << 8) | ((u32)mac[2] << 16) |
              ((u32)mac[3] << 24);
    u32 rah = (u32)mac[4] | ((u32)mac[5] << 8) | (1u << 31);

    igb_write(e, IGB_RAL0, ral);
    igb_write(e, IGB_RAH0, rah);
}

static int igb_setup_rings(struct igb *e)
{
    struct page *rx_page = alloc_zeroed_page(MIGRATE_UNMOVABLE);
    struct page *tx_page = alloc_zeroed_page(MIGRATE_UNMOVABLE);

    if (!rx_page || !tx_page) {
        if (rx_page)
            free_page(rx_page);
        if (tx_page)
            free_page(tx_page);
        return -ENOMEM;
    }
    e->rx_ring = page_address(rx_page);
    e->tx_ring = page_address(tx_page);
    e->rx_ring_phys = __pa(e->rx_ring);
    e->tx_ring_phys = __pa(e->tx_ring);

    for (u32 i = 0; i < IGB_RING_COUNT; i++) {
        e->rx_buf[i] = kmalloc(IGB_BUF_SIZE);
        e->tx_buf[i] = kmalloc(IGB_BUF_SIZE);
        if (!e->rx_buf[i] || !e->tx_buf[i])
            return -ENOMEM;
        e->rx_buf_phys[i] = __pa(e->rx_buf[i]);
        e->tx_buf_phys[i] = __pa(e->tx_buf[i]);
        memset(&e->rx_ring[i], 0, sizeof(e->rx_ring[i]));
        e->rx_ring[i].pkt_addr = e->rx_buf_phys[i];
        e->rx_ring[i].hdr_addr = 0;
        memset(&e->tx_ring[i], 0, sizeof(e->tx_ring[i]));
    }
    e->rx_next = 0;
    e->tx_next = 0;
    return 0;
}

static void igb_start(struct igb *e, const u8 *mac)
{
    /* Mask and acknowledge all interrupt causes: this driver is polled. */
    igb_write(e, IGB_IMC, 0xFFFFFFFFu);
    (void)igb_read(e, IGB_ICR);
    igb_write(e, IGB_ITR, 0);

    /* 82574 needs CTRL.SLU before STATUS.LU reports a usable link. */
    igb_write(e, IGB_CTRL,
                 igb_read(e, IGB_CTRL) | IGB_CTRL_SLU);
    /* Kick PHY auto-negotiation (BMCR: 1Gb full duplex, auto-enable,
     * restart) through the MDIC register so the igb link comes up. */
    igb_write(e, IGB_MDIC, 0x1340u | (1u << 21) |
              0x04000000u | 0x10000000u);

    /* Clear the multicast table array; only unicast + broadcast are accepted. */
    for (u32 i = 0; i < 128; i++)
        igb_write(e, IGB_MTA + i * 4, 0);

    igb_program_mac(e, mac);

    u32 rdb = (u32)e->rx_ring_phys;
    u32 tdb = (u32)e->tx_ring_phys;

    /* 82576 requires one-buffer advanced RX descriptors and per-queue
     * enable bits; the queue-0 SRRCTL buffer size is encoded in KiB. */
    igb_write(e, IGB_SRRCTL0,
              IGB_SRRCTL_BSIZEPKT_2K | IGB_SRRCTL_ADV_ONEBUF);
    igb_write(e, IGB_RDBAL, rdb);
    igb_write(e, IGB_RDBAH, (u32)(e->rx_ring_phys >> 32));
    igb_write(e, IGB_RDLEN, IGB_RING_COUNT * 16);
    igb_write(e, IGB_RDH, 0);
    igb_write(e, IGB_RDT, IGB_RING_COUNT - 1);
    igb_write(e, IGB_RXDCTL0, IGB_RXDCTL_ENABLE);

    igb_write(e, IGB_TDBAL, tdb);
    igb_write(e, IGB_TDBAH, (u32)(e->tx_ring_phys >> 32));
    igb_write(e, IGB_TDLEN, IGB_RING_COUNT * 16);
    igb_write(e, IGB_TDH, 0);
    igb_write(e, IGB_TDT, 0);
    igb_write(e, IGB_TXDCTL0, IGB_RXDCTL_ENABLE);

    igb_write(e, IGB_TCTL,
                 IGB_TCTL_EN | IGB_TCTL_PSP |
                 IGB_TCTL_CT | IGB_TCTL_COLD);
    igb_write(e, IGB_TIPG, IGB_TIPG_DEFAULT);
    igb_write(e, IGB_RCTL,
                 IGB_RCTL_EN | IGB_RCTL_BAM |
                 IGB_RCTL_BSIZE_2048 | IGB_RCTL_SECRC);
    __sync_synchronize();
}

static int igb_send(struct netdev *dev, const void *frame, usize len)
{
    struct igb *e = dev->private;
    struct igb_tx_desc *desc;
    u64 flags;
    u32 id;
    bool done = false;

    if (len > IGB_BUF_SIZE)
        return -EMSGSIZE;
    flags = spin_lock_irqsave(&e->lock);
    id = e->tx_next;
    desc = &e->tx_ring[id];
    memcpy(e->tx_buf[id], frame, len);
    memset(desc, 0, sizeof(*desc));
    desc->buffer_addr = e->tx_buf_phys[id];
    desc->cmd_type_len = (u32)len | IGB_TXD_DTYP_D | IGB_TXD_CMD_DEXT |
                         IGB_TXD_CMD_EOP | IGB_TXD_CMD_IFCS |
                         IGB_TXD_CMD_RS;
    desc->olinfo_status = (u32)len << 14;
    __sync_synchronize();
    igb_write(e, IGB_TDT, (id + 1) % IGB_RING_COUNT);
    for (u32 i = 0; i < IGB_TX_SPINS; i++) {
        volatile u32 *wb = (volatile u32 *)((volatile u8 *)desc + 12);

        if (*wb & IGB_TXD_STAT_DD) {
            done = true;
            break;
        }
        cpu_relax();
    }
    if (!done) {
        static int warned;
        u32 wb = *(volatile u32 *)((volatile u8 *)desc + 12);

        if (warned < 4) {
            warned++;
            pr_err("igb: tx timeout id=%u cmd=%08x wb=%08x "
                   "tdh=%u tdt=%u tctl=%08x txdctl=%08x\n", id,
                   desc->cmd_type_len, wb, igb_read(e, IGB_TDH),
                   igb_read(e, IGB_TDT), igb_read(e, IGB_TCTL),
                   igb_read(e, IGB_TXDCTL0));
        }
    }
    e->tx_next = (id + 1) % IGB_RING_COUNT;
    spin_unlock_irqrestore(&e->lock, flags);
    return done ? 0 : -EIO;
}

static int igb_poll(struct netdev *dev)
{
    struct igb *e = dev->private;
    int done = 0;

    for (u32 budget = 0; budget < 64; budget++) {
        struct igb_rx_desc *desc = &e->rx_ring[e->rx_next];
        u64 word = ((volatile struct igb_rx_desc *)desc)->hdr_addr;
        u32 status_error = (u32)word;
        u16 len = (u16)(word >> 32);

        if (!(status_error & IGB_RXD_STAT_DD))
            break;
        if ((status_error & IGB_RXD_STAT_EOP) && len > NET_ETH_HLEN &&
            len <= IGB_BUF_SIZE) {
            dev->rx_packets++;
            eth_input(dev, e->rx_buf[e->rx_next], len);
        } else if (len) {
            dev->rx_dropped++;
        }
        desc->pkt_addr = e->rx_buf_phys[e->rx_next];
        desc->hdr_addr = 0;
        __sync_synchronize();
        igb_write(e, IGB_RDT, e->rx_next);
        e->rx_next = (e->rx_next + 1) % IGB_RING_COUNT;
        done++;
    }
    return done;
}

static const struct netdev_ops igb_ops = {
    .send = igb_send,
    .poll = igb_poll,
};

static u32 igb_link_speed_mbit(struct igb *e)
{
    u32 status = igb_read(e, IGB_STATUS);
    u32 speed = (status >> 6) & 3u;

    if (speed == 0)
        return 10;
    if (speed == 1)
        return 100;
    return 1000;
}

static bool igb_link_up(struct igb *e)
{
    return (igb_read(e, IGB_STATUS) & IGB_STATUS_LU) != 0;
}

static int igb_probe(struct pci_dev *pci, struct igb *e)
{
    char mac_str[24];
    u32 bar;
    u32 bar_size;
    int ret;

    if (pci_bar_is_io(pci, 0))
        return -ENODEV;
    bar = pci_bar_base(pci, 0);
    bar_size = pci_bar_size(pci, 0);
    if (!bar || bar_size < 0x6000)
        return -ENODEV;

    e->pci = *pci;
    pci_enable(pci);
    paging_map_mmio(bar, bar_size);
    e->mmio = DIRECT_MAP_BASE + bar;

    /* Clear a pending reset, then let the NVM auto-read settle. */
    igb_write(e, IGB_CTRL, igb_read(e, IGB_CTRL) & ~IGB_CTRL_RST);
    for (u32 i = 0; i < 1000; i++)
        io_wait();

    if (!igb_read_mac(e, e->dev.mac)) {
        pr_err("igb: cannot read MAC\n");
        return -ENODEV;
    }
    spin_init(&e->lock, "igb");
    ret = igb_setup_rings(e);
    if (ret)
        return ret;
    igb_start(e, e->dev.mac);

    strcpy(e->dev.name, "eth0");
    e->dev.mtu = NETDEV_MTU;
    e->dev.private = e;
    e->dev.ops = &igb_ops;

    snprintf(mac_str, sizeof(mac_str), "%02x:%02x:%02x:%02x:%02x:%02x",
             e->dev.mac[0], e->dev.mac[1], e->dev.mac[2],
             e->dev.mac[3], e->dev.mac[4], e->dev.mac[5]);
    pr_info("net: igb %s (%04x:%04x) bar0=%x mac=%s\n",
            e->model ? e->model : "compat", pci->vendor, pci->device,
            bar, mac_str);
    for (u32 i = 0; i < 2000; i++) {
        if (igb_link_up(e))
            break;
        io_wait();
    }
    {
        u32 status = igb_read(e, IGB_STATUS);

        /* QEMU's 82574 model may leave STATUS.LU clear even though the
         * slirp link passes traffic; report the raw bit instead of
         * guessing. The test proves link by RX/TX + DHCP.
         */
        pr_info("igb: status=%08x lu=%u speed=%uMbps\n", status,
                (status & IGB_STATUS_LU) ? 1u : 0u,
                igb_link_speed_mbit(e));
    }
    ret = netdev_register(&e->dev);
    if (ret)
        pr_err("igb: netdev register failed %d\n", ret);
    return ret;
}

int igb_init(void)
{
    struct pci_dev pci;

    for (u32 i = 0; i < sizeof(igb_models) / sizeof(igb_models[0]); i++) {
        if (pci_find(IGB_VENDOR, igb_models[i].device, &pci) != 0)
            continue;
        igb_dev.model = igb_models[i].name;
        return igb_probe(&pci, &igb_dev);
    }
    return -ENODEV;
}
