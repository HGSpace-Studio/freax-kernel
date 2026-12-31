/* Intel 82574L (e1000e) and legacy 82540EM/82545EM driver.
 *
 * Scope (0.1.7 P0): PCI 8086:10d3, BAR0 MMIO, legacy RX/TX descriptor rings,
 * NVM (EERD) / RAL-RAH MAC bring-up, polling completion, netdev registration.
 * No interrupts: the generic net_poll() thread polls the rings once per tick,
 * the same model already used by virtio-net.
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

#define E1000E_VENDOR 0x8086
#define E1000E_DEV_82574 0x10D3

static const struct {
    u16 device;
    const char *name;
} e1000e_models[] = {
    { 0x10D3, "82574L" },
    { 0x100E, "82540EM" },
    { 0x100F, "82545EM" },
    { 0x1502, "82579LM" },
    { 0x1503, "82579V" },
    { 0x153A, "I217-LM" },
    { 0x153B, "I217-V" },
    { 0x1533, "I210" },
    { 0x1539, "I211" },
    { 0x155A, "I218-LM" },
    { 0x1559, "I218-V" },
    { 0x15A0, "I218-LM" },
    { 0x15A1, "I218-V" },
    { 0x15B7, "I219-LM" },
    { 0x15B8, "I219-V" },
    { 0x15B9, "I219-LM" },
    { 0x15BB, "I219-LM" },
    { 0x15BC, "I219-V" },
    { 0x15BD, "I219-LM" },
    { 0x15BE, "I219-V" },
    { 0x15D6, "I219-V" },
    { 0x15D7, "I219-LM" },
    { 0x15D8, "I219-V" },
    { 0x15DF, "I219-LM" },
    { 0x15E0, "I219-V" },
    { 0x15E1, "I219-LM" },
    { 0x15E2, "I219-V" },
    { 0x15E3, "I219-LM" },
    { 0x156F, "I219-LM" },
    { 0x1570, "I219-V" },
    { 0x15F4, "I219-LM" },
    { 0x15F5, "I219-V" },
    { 0x15FB, "I219-LM" },
    { 0x15FC, "I219-V" },
    { 0x0D4C, "I219-LM" },
    { 0x0D4D, "I219-V" },
    { 0x0D4E, "I219-LM" },
    { 0x0D4F, "I219-V" },
    { 0x0D53, "I219-LM" },
    { 0x0D55, "I219-V" },
    { 0x0DC5, "I219-LM" },
    { 0x0DC6, "I219-V" },
    { 0x0DC7, "I219-LM" },
    { 0x0DC8, "I219-V" },
    { 0x1A1C, "I219-LM" },
    { 0x1A1D, "I219-V" },
    { 0x1A1E, "I219-LM" },
    { 0x1A1F, "I219-V" },
    { 0x550A, "I219-LM" },
    { 0x550B, "I219-V" },
};

#define E1000E_CTRL      0x00000
#define E1000E_STATUS    0x00008
#define E1000E_EERD      0x00014
#define E1000E_ICR       0x000C0
#define E1000E_ITR       0x000C4
#define E1000E_IMS       0x000D0
#define E1000E_IMC       0x000D8
#define E1000E_RCTL      0x00100
#define E1000E_TCTL      0x00400
#define E1000E_TIPG      0x00410
#define E1000E_RDBAL     0x02800
#define E1000E_RDBAH     0x02804
#define E1000E_RDLEN     0x02808
#define E1000E_RDH       0x02810
#define E1000E_RDT       0x02818
#define E1000E_TDBAL     0x03800
#define E1000E_TDBAH     0x03804
#define E1000E_TDLEN     0x03808
#define E1000E_TDH       0x03810
#define E1000E_TDT       0x03818
#define E1000E_MTA       0x05200
#define E1000E_RAL0      0x05400
#define E1000E_RAH0      0x05404

#define E1000E_STATUS_LU    (1u << 2)

#define E1000E_CTRL_RST     (1u << 26)
#define E1000E_CTRL_SLU     (1u << 6)
#define E1000E_RCTL_EN      (1u << 1)
#define E1000E_RCTL_BAM     (1u << 15)
#define E1000E_RCTL_BSIZE_2048 0u
#define E1000E_RCTL_SECRC   (1u << 26)
#define E1000E_TCTL_EN      (1u << 1)
#define E1000E_TCTL_PSP     (1u << 3)
#define E1000E_TCTL_CT      (0x10u << 4)
#define E1000E_TCTL_COLD    (0x40u << 12)
#define E1000E_TIPG_DEFAULT 0x0060200Au

#define E1000E_RXD_STAT_DD  0x01
#define E1000E_RXD_STAT_EOP 0x02
#define E1000E_TXD_CMD_EOP  0x01
#define E1000E_TXD_CMD_IFCS 0x02
#define E1000E_TXD_CMD_RS   0x08
#define E1000E_TXD_STAT_DD  0x01

#define E1000E_RING_COUNT 64
#define E1000E_BUF_SIZE   2048
#define E1000E_TX_SPINS   400000

struct e1000e_rx_desc {
    u64 addr;
    u16 length;
    u16 csum;
    u8 status;
    u8 errors;
    u16 special;
} __attribute__((packed));

struct e1000e_tx_desc {
    u64 addr;
    u16 length;
    u8 cso;
    u8 cmd;
    u8 status;
    u8 css;
    u16 special;
} __attribute__((packed));

struct e1000e {
    struct netdev dev;
    struct pci_dev pci;
    const char *model;
    u64 mmio;
    struct e1000e_rx_desc *rx_ring;
    struct e1000e_tx_desc *tx_ring;
    u64 rx_ring_phys;
    u64 tx_ring_phys;
    u8 *rx_buf[E1000E_RING_COUNT];
    u64 rx_buf_phys[E1000E_RING_COUNT];
    u8 *tx_buf[E1000E_RING_COUNT];
    u64 tx_buf_phys[E1000E_RING_COUNT];
    u32 rx_next;
    u32 tx_next;
    struct spinlock lock;
};

static struct e1000e e1000e_dev;

static u32 e1000e_read(struct e1000e *e, u32 reg)
{
    return mmio_read32(e->mmio + reg);
}

static void e1000e_write(struct e1000e *e, u32 reg, u32 val)
{
    mmio_write32(e->mmio + reg, val);
}

/* 82574 NVM access through EERD: word address in bits 2..9, data in 16..31. */
static bool e1000e_nvm_read(struct e1000e *e, u32 word, u16 *out)
{
    u32 val;

    e1000e_write(e, E1000E_EERD, (word << 2) | 1u);
    for (u32 i = 0; i < 10000; i++) {
        val = e1000e_read(e, E1000E_EERD);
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

static bool e1000e_read_mac(struct e1000e *e, u8 *mac)
{
    u32 ral = e1000e_read(e, E1000E_RAL0);
    u32 rah = e1000e_read(e, E1000E_RAH0);

    mac[0] = (u8)ral;
    mac[1] = (u8)(ral >> 8);
    mac[2] = (u8)(ral >> 16);
    mac[3] = (u8)(ral >> 24);
    mac[4] = (u8)rah;
    mac[5] = (u8)(rah >> 8);
    if ((rah & (1u << 31)) && mac_is_unicast(mac))
        return true;

    u16 w0, w1, w2;

    if (!e1000e_nvm_read(e, 0, &w0) || !e1000e_nvm_read(e, 1, &w1) ||
        !e1000e_nvm_read(e, 2, &w2))
        return false;
    mac[0] = (u8)w0;
    mac[1] = (u8)(w0 >> 8);
    mac[2] = (u8)w1;
    mac[3] = (u8)(w1 >> 8);
    mac[4] = (u8)w2;
    mac[5] = (u8)(w2 >> 8);
    return mac_is_unicast(mac);
}

static void e1000e_program_mac(struct e1000e *e, const u8 *mac)
{
    u32 ral = (u32)mac[0] | ((u32)mac[1] << 8) | ((u32)mac[2] << 16) |
              ((u32)mac[3] << 24);
    u32 rah = (u32)mac[4] | ((u32)mac[5] << 8) | (1u << 31);

    e1000e_write(e, E1000E_RAL0, ral);
    e1000e_write(e, E1000E_RAH0, rah);
}

static int e1000e_setup_rings(struct e1000e *e)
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

    for (u32 i = 0; i < E1000E_RING_COUNT; i++) {
        e->rx_buf[i] = kmalloc(E1000E_BUF_SIZE);
        e->tx_buf[i] = kmalloc(E1000E_BUF_SIZE);
        if (!e->rx_buf[i] || !e->tx_buf[i])
            return -ENOMEM;
        e->rx_buf_phys[i] = __pa(e->rx_buf[i]);
        e->tx_buf_phys[i] = __pa(e->tx_buf[i]);
        e->rx_ring[i].addr = e->rx_buf_phys[i];
        e->rx_ring[i].status = 0;
    }
    e->rx_next = 0;
    e->tx_next = 0;
    return 0;
}

static void e1000e_start(struct e1000e *e, const u8 *mac)
{
    /* Mask and acknowledge all interrupt causes: this driver is polled. */
    e1000e_write(e, E1000E_IMC, 0xFFFFFFFFu);
    (void)e1000e_read(e, E1000E_ICR);
    e1000e_write(e, E1000E_ITR, 0);

    /* 82574 needs CTRL.SLU before STATUS.LU reports a usable link. */
    e1000e_write(e, E1000E_CTRL,
                 e1000e_read(e, E1000E_CTRL) | E1000E_CTRL_SLU);

    /* Clear the multicast table array; only unicast + broadcast are accepted. */
    for (u32 i = 0; i < 128; i++)
        e1000e_write(e, E1000E_MTA + i * 4, 0);

    e1000e_program_mac(e, mac);

    u32 rdb = (u32)e->rx_ring_phys;
    u32 tdb = (u32)e->tx_ring_phys;

    e1000e_write(e, E1000E_RDBAL, rdb);
    e1000e_write(e, E1000E_RDBAH, (u32)(e->rx_ring_phys >> 32));
    e1000e_write(e, E1000E_RDLEN, E1000E_RING_COUNT * 16);
    e1000e_write(e, E1000E_RDH, 0);
    e1000e_write(e, E1000E_RDT, E1000E_RING_COUNT - 1);

    e1000e_write(e, E1000E_TDBAL, tdb);
    e1000e_write(e, E1000E_TDBAH, (u32)(e->tx_ring_phys >> 32));
    e1000e_write(e, E1000E_TDLEN, E1000E_RING_COUNT * 16);
    e1000e_write(e, E1000E_TDH, 0);
    e1000e_write(e, E1000E_TDT, 0);

    e1000e_write(e, E1000E_TCTL,
                 E1000E_TCTL_EN | E1000E_TCTL_PSP |
                 E1000E_TCTL_CT | E1000E_TCTL_COLD);
    e1000e_write(e, E1000E_TIPG, E1000E_TIPG_DEFAULT);
    e1000e_write(e, E1000E_RCTL,
                 E1000E_RCTL_EN | E1000E_RCTL_BAM |
                 E1000E_RCTL_BSIZE_2048 | E1000E_RCTL_SECRC);
    __sync_synchronize();
}

static int e1000e_send(struct netdev *dev, const void *frame, usize len)
{
    struct e1000e *e = dev->private;
    struct e1000e_tx_desc *desc;
    u64 flags;
    u32 id;
    bool done = false;

    if (len > E1000E_BUF_SIZE)
        return -EMSGSIZE;
    flags = spin_lock_irqsave(&e->lock);
    id = e->tx_next;
    desc = &e->tx_ring[id];
    memcpy(e->tx_buf[id], frame, len);
    desc->addr = e->tx_buf_phys[id];
    desc->length = (u16)len;
    desc->cso = 0;
    desc->cmd = E1000E_TXD_CMD_EOP | E1000E_TXD_CMD_IFCS |
                E1000E_TXD_CMD_RS;
    desc->status = 0;
    desc->css = 0;
    desc->special = 0;
    __sync_synchronize();
    e1000e_write(e, E1000E_TDT, (id + 1) % E1000E_RING_COUNT);
    for (u32 i = 0; i < E1000E_TX_SPINS; i++) {
        if (desc->status & E1000E_TXD_STAT_DD) {
            done = true;
            break;
        }
        cpu_relax();
    }
    e->tx_next = (id + 1) % E1000E_RING_COUNT;
    spin_unlock_irqrestore(&e->lock, flags);
    return done ? 0 : -EIO;
}

static int e1000e_poll(struct netdev *dev)
{
    struct e1000e *e = dev->private;
    int done = 0;

    for (u32 budget = 0; budget < 64; budget++) {
        struct e1000e_rx_desc *desc = &e->rx_ring[e->rx_next];
        u16 len;
        u8 status;

        status = desc->status;
        if (!(status & E1000E_RXD_STAT_DD))
            break;
        len = desc->length;
        if ((status & E1000E_RXD_STAT_EOP) && len > NET_ETH_HLEN &&
            len <= E1000E_BUF_SIZE && !(desc->errors & 0x51)) {
            dev->rx_packets++;
            eth_input(dev, e->rx_buf[e->rx_next], len);
        } else if (desc->errors) {
            dev->rx_dropped++;
        }
        desc->status = 0;
        desc->length = 0;
        desc->errors = 0;
        __sync_synchronize();
        e1000e_write(e, E1000E_RDT, e->rx_next);
        e->rx_next = (e->rx_next + 1) % E1000E_RING_COUNT;
        done++;
    }
    return done;
}

static const struct netdev_ops e1000e_ops = {
    .send = e1000e_send,
    .poll = e1000e_poll,
};

static u32 e1000e_link_speed_mbit(struct e1000e *e)
{
    u32 status = e1000e_read(e, E1000E_STATUS);
    u32 speed = (status >> 6) & 3u;

    if (speed == 0)
        return 10;
    if (speed == 1)
        return 100;
    return 1000;
}

static bool e1000e_link_up(struct e1000e *e)
{
    return (e1000e_read(e, E1000E_STATUS) & E1000E_STATUS_LU) != 0;
}

static int e1000e_probe(struct pci_dev *pci, struct e1000e *e)
{
    char mac_str[24];
    u32 bar;
    u32 bar_size;
    int ret;

    if (pci_bar_is_io(pci, 0))
        return -ENODEV;
    bar = pci_bar_base(pci, 0);
    bar_size = pci_bar_size(pci, 0);
    if (!bar || bar_size < 0x20000)
        return -ENODEV;

    e->pci = *pci;
    pci_enable(pci);
    paging_map_mmio(bar, bar_size);
    e->mmio = DIRECT_MAP_BASE + bar;

    /* Clear a pending reset, then let the NVM auto-read settle. */
    e1000e_write(e, E1000E_CTRL, e1000e_read(e, E1000E_CTRL) & ~E1000E_CTRL_RST);
    for (u32 i = 0; i < 1000; i++)
        io_wait();

    if (!e1000e_read_mac(e, e->dev.mac)) {
        pr_err("e1000e: cannot read MAC\n");
        return -ENODEV;
    }
    spin_init(&e->lock, "e1000e");
    ret = e1000e_setup_rings(e);
    if (ret)
        return ret;
    e1000e_start(e, e->dev.mac);

    strcpy(e->dev.name, "eth0");
    e->dev.mtu = NETDEV_MTU;
    e->dev.private = e;
    e->dev.ops = &e1000e_ops;

    snprintf(mac_str, sizeof(mac_str), "%02x:%02x:%02x:%02x:%02x:%02x",
             e->dev.mac[0], e->dev.mac[1], e->dev.mac[2],
             e->dev.mac[3], e->dev.mac[4], e->dev.mac[5]);
    pr_info("net: e1000e %s %04x:%04x bar0=%x mac=%s\n",
            e->model ? e->model : "compat", pci->vendor, pci->device,
            bar, mac_str);
    for (u32 i = 0; i < 2000; i++) {
        if (e1000e_link_up(e))
            break;
        io_wait();
    }
    {
        u32 status = e1000e_read(e, E1000E_STATUS);

        /* QEMU's 82574 model may leave STATUS.LU clear even though the
         * slirp link passes traffic; report the raw bit instead of
         * guessing. The test proves link by RX/TX + DHCP.
         */
        pr_info("e1000e: status=%08x lu=%u speed=%uMbps\n", status,
                (status & E1000E_STATUS_LU) ? 1u : 0u,
                e1000e_link_speed_mbit(e));
    }
    ret = netdev_register(&e->dev);
    if (ret)
        pr_err("e1000e: netdev register failed %d\n", ret);
    return ret;
}

int e1000e_init(void)
{
    struct pci_dev pci;

    for (u32 i = 0; i < sizeof(e1000e_models) / sizeof(e1000e_models[0]); i++) {
        if (pci_find(E1000E_VENDOR, e1000e_models[i].device, &pci) != 0)
            continue;
        e1000e_dev.model = e1000e_models[i].name;
        return e1000e_probe(&pci, &e1000e_dev);
    }
    return -ENODEV;
}
