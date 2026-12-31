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

#define VIRTIO_PCI_HOST_FEATURES 0x00
#define VIRTIO_PCI_GUEST_FEATURES 0x04
#define VIRTIO_PCI_QUEUE_PFN     0x08
#define VIRTIO_PCI_QUEUE_SIZE    0x0C
#define VIRTIO_PCI_QUEUE_SELECT  0x0E
#define VIRTIO_PCI_QUEUE_NOTIFY  0x10
#define VIRTIO_PCI_STATUS        0x12
#define VIRTIO_PCI_ISR           0x13
#define VIRTIO_PCI_CONFIG        0x14

#define VIRTIO_STATUS_ACKNOWLEDGE 0x01
#define VIRTIO_STATUS_DRIVER      0x02
#define VIRTIO_STATUS_DRIVER_OK   0x04
#define VIRTIO_STATUS_FAILED      0x80

#define VIRTQ_DESC_F_NEXT  0x01
#define VIRTQ_DESC_F_WRITE 0x02

#define VIRTIO_NET_F_MAC (1u << 5)

#define VIRTIO_NET_VENDOR 0x1AF4
#define VIRTIO_NET_LEGACY 0x1000
#define VIRTIO_NET_MODERN 0x1041

#define VNET_HDR_LEN 10

#define VNET_RXQ 0
#define VNET_TXQ 1
#define VNET_BUFS 64
#define VNET_BUF_SIZE 2048

struct vring_desc {
    u64 addr;
    u32 len;
    u16 flags;
    u16 next;
} __attribute__((packed));

struct vring_used_elem {
    u32 id;
    u32 len;
} __attribute__((packed));

struct vring_avail {
    u16 flags;
    u16 idx;
    u16 ring[];
} __attribute__((packed));

struct vring_used {
    u16 flags;
    u16 idx;
    struct vring_used_elem ring[];
} __attribute__((packed));

struct virtq {
    struct vring_desc *desc;
    struct vring_avail *avail;
    struct vring_used *used;
    u64 mem_phys;
    void *mem;
    u16 size;
    u16 last_used;
};

struct vnet {
    struct netdev dev;
    struct pci_dev pci;
    u16 ioport;
    struct virtq rx;
    struct virtq tx;
    u8 *rx_buf[VNET_BUFS];
    u64 rx_buf_phys[VNET_BUFS];
    u8 *tx_buf[VNET_BUFS];
    u64 tx_buf_phys[VNET_BUFS];
    u16 rx_count;
    u16 tx_count;
    u16 tx_next;
    u32 tx_dbg;
    struct spinlock lock;
};

static struct vnet vnet;

static void vnet_status_write(struct vnet *v, u8 val)
{
    outb((u16)(v->ioport + VIRTIO_PCI_STATUS), val);
}

static void vnet_notify(struct vnet *v, u16 queue)
{
    outw((u16)(v->ioport + VIRTIO_PCI_QUEUE_NOTIFY), queue);
}

static int vq_setup(struct vnet *v, struct virtq *q, u16 index)
{
    u32 size;
    u64 desc_bytes;
    u64 avail_bytes;
    u64 used_off;
    u64 total;
    u8 *base;
    struct page *pages;

    outw((u16)(v->ioport + VIRTIO_PCI_QUEUE_SELECT), index);
    size = inw((u16)(v->ioport + VIRTIO_PCI_QUEUE_SIZE));
    if (size == 0 || (size & (size - 1)) != 0)
        return -EINVAL;
    desc_bytes = (u64)size * sizeof(struct vring_desc);
    avail_bytes = 6 + (u64)size * sizeof(u16);
    used_off = (desc_bytes + avail_bytes + 4095) & ~4095ull;
    total = used_off + 6 + (u64)size * sizeof(struct vring_used_elem);
    pages = alloc_pages(2, MIGRATE_UNMOVABLE);
    if (!pages)
        return -ENOMEM;
    base = page_address(pages);
    memset(base, 0, 4 * 4096);
    if (total > 4 * 4096) {
        free_pages(pages, 2);
        return -ENOMEM;
    }
    q->mem = base;
    q->mem_phys = __pa(base);
    q->desc = (struct vring_desc *)base;
    q->avail = (struct vring_avail *)(base + desc_bytes);
    q->used = (struct vring_used *)(base + used_off);
    q->size = (u16)size;
    q->last_used = 0;
    outl((u16)(v->ioport + VIRTIO_PCI_QUEUE_PFN), (u32)(q->mem_phys >> 12));
    return 0;
}

static int vnet_send(struct netdev *dev, const void *frame, usize len)
{
    struct vnet *v = dev->private;
    struct virtq *q = &v->tx;
    u16 id;
    u64 flags;
    int spins = 0;

    if (len + VNET_HDR_LEN > VNET_BUF_SIZE)
        return -EMSGSIZE;
    flags = spin_lock_irqsave(&v->lock);
    id = v->tx_next;
    if (id >= v->tx_count) {
        spin_unlock_irqrestore(&v->lock, flags);
        return -ENOSPC;
    }
    memset(v->tx_buf[id], 0, VNET_HDR_LEN);
    memcpy(v->tx_buf[id] + VNET_HDR_LEN, frame, len);
    q->desc[id].addr = v->tx_buf_phys[id];
    q->desc[id].len = (u32)(len + VNET_HDR_LEN);
    q->desc[id].flags = 0;
    q->avail->ring[q->avail->idx % q->size] = id;
    __sync_synchronize();
    q->avail->idx++;
    vnet_notify(v, VNET_TXQ);
    while (q->used->idx == q->last_used && spins < 200000) {
        spins++;
        cpu_relax();
    }
    if (q->used->idx != q->last_used)
        q->last_used++;
    v->tx_next = (u16)((id + 1) % v->tx_count);
    spin_unlock_irqrestore(&v->lock, flags);
    return 0;
}

static int vnet_poll(struct netdev *dev)
{
    struct vnet *v = dev->private;
    struct virtq *q = &v->rx;
    int done = 0;

    while (q->used->idx != q->last_used) {
        u16 slot = q->last_used % q->size;
        struct vring_used_elem e = q->used->ring[slot];
        u16 id = (u16)e.id;

        q->last_used++;
        if (id >= v->rx_count) {
            v->dev.rx_dropped++;
            continue;
        }
        if (e.len > VNET_HDR_LEN + NET_ETH_HLEN) {
            dev->rx_packets++;
            eth_input(dev, v->rx_buf[id] + VNET_HDR_LEN,
                      e.len - VNET_HDR_LEN);
        } else {
            dev->rx_dropped++;
        }
        q->avail->ring[q->avail->idx % q->size] = id;
        __sync_synchronize();
        q->avail->idx++;
        done++;
    }
    if (done)
        vnet_notify(v, VNET_RXQ);
    return done;
}

static const struct netdev_ops vnet_ops = {
    .send = vnet_send,
    .poll = vnet_poll,
};

static int vnet_probe(struct pci_dev *pci, struct vnet *v)
{
    u16 cmd;
    u32 host_features;
    u32 want;
    int ret;
    char mac[24];

    if (!pci_bar_is_io(pci, 0))
        return -ENODEV;
    v->pci = *pci;
    v->ioport = (u16)pci_bar_base(pci, 0);
    pci_enable(pci);
    cmd = pci_config_read16(pci->bus, pci->slot, pci->func, 0x04);
    pci_config_write16(pci->bus, pci->slot, pci->func, 0x04,
                       (u16)(cmd | PCI_CMD_IO | PCI_CMD_BUS_MASTER));
    vnet_status_write(v, 0);
    for (int i = 0; i < 1000; i++)
        io_wait();
    vnet_status_write(v, VIRTIO_STATUS_ACKNOWLEDGE);
    vnet_status_write(v, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER);
    host_features = inl((u16)(v->ioport + VIRTIO_PCI_HOST_FEATURES));
    want = host_features & VIRTIO_NET_F_MAC;
    outl((u16)(v->ioport + VIRTIO_PCI_GUEST_FEATURES), want);
    ret = vq_setup(v, &v->rx, VNET_RXQ);
    if (ret)
        return ret;
    ret = vq_setup(v, &v->tx, VNET_TXQ);
    if (ret)
        return ret;
    v->rx_count = v->rx.size < VNET_BUFS ? v->rx.size : VNET_BUFS;
    v->tx_count = v->tx.size < VNET_BUFS ? v->tx.size : VNET_BUFS;
    for (u16 i = 0; i < v->rx_count; i++) {
        v->rx_buf[i] = kmalloc(VNET_BUF_SIZE);
        if (!v->rx_buf[i])
            return -ENOMEM;
        v->rx_buf_phys[i] = __pa(v->rx_buf[i]);
        v->rx.desc[i].addr = v->rx_buf_phys[i];
        v->rx.desc[i].len = VNET_BUF_SIZE;
        v->rx.desc[i].flags = VIRTQ_DESC_F_WRITE;
        v->rx.desc[i].next = 0;
        v->rx.avail->ring[i] = i;
    }
    v->rx.avail->idx = v->rx_count;
    for (u16 i = 0; i < v->tx_count; i++) {
        v->tx_buf[i] = kmalloc(VNET_BUF_SIZE);
        if (!v->tx_buf[i])
            return -ENOMEM;
        v->tx_buf_phys[i] = __pa(v->tx_buf[i]);
    }
    vnet_status_write(v, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER |
                         VIRTIO_STATUS_DRIVER_OK);

    __sync_synchronize();
    vnet_notify(v, VNET_RXQ);
    for (int i = 0; i < 6; i++)
        v->dev.mac[i] = inb((u16)(v->ioport + VIRTIO_PCI_CONFIG + i));
    if (!(want & VIRTIO_NET_F_MAC)) {
        v->dev.mac[0] = 0x52;
        v->dev.mac[1] = 0x54;
        v->dev.mac[2] = 0x00;
        v->dev.mac[3] = 0x12;
        v->dev.mac[4] = 0x34;
        v->dev.mac[5] = 0x56;
    }
    strcpy(v->dev.name, "eth0");
    v->dev.mtu = NETDEV_MTU;
    v->dev.private = v;
    v->dev.ops = &vnet_ops;
    spin_init(&v->lock, "vnet");
    snprintf(mac, sizeof(mac), "%02x:%02x:%02x:%02x:%02x:%02x",
             v->dev.mac[0], v->dev.mac[1], v->dev.mac[2],
             v->dev.mac[3], v->dev.mac[4], v->dev.mac[5]);
    pr_info("net: virtio-net mac=%s\n", mac);
    return netdev_register(&v->dev);
}

int virtio_net_init(void)
{
    struct pci_dev pci;

    if (pci_find(VIRTIO_NET_VENDOR, VIRTIO_NET_LEGACY, &pci) == 0)
        return vnet_probe(&pci, &vnet);
    if (pci_find(VIRTIO_NET_VENDOR, VIRTIO_NET_MODERN, &pci) == 0)
        return vnet_probe(&pci, &vnet);
    return -ENODEV;
}
