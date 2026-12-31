#include <freax/blkdev.h>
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
#define VIRTIO_PCI_CONFIG        0x14

#define VIRTIO_STATUS_ACKNOWLEDGE 0x01
#define VIRTIO_STATUS_DRIVER      0x02
#define VIRTIO_STATUS_DRIVER_OK   0x04

#define VIRTQ_DESC_F_NEXT  0x01
#define VIRTQ_DESC_F_WRITE 0x02

#define VIRTIO_BLK_VENDOR 0x1AF4
#define VIRTIO_BLK_LEGACY 0x1001
#define VIRTIO_BLK_MODERN 0x1042

#define VBLK_T_IN  0
#define VBLK_T_OUT 1
#define VBLK_T_FLUSH 4
#define VIRTIO_BLK_F_FLUSH (1u << 9)

#define VBLK_REQ_SECTORS 64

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

struct vblk_hdr {
    u32 type;
    u32 reserved;
    u64 sector;
} __attribute__((packed));

struct vblk {
    struct blkdev dev;
    struct pci_dev pci;
    u16 ioport;
    struct vring_desc *desc;
    struct vring_avail *avail;
    struct vring_used *used;
    void *mem;
    u64 mem_phys;
    u16 size;
    u16 last_used;
    u16 next_avail;
    struct vblk_hdr *hdr;
    u8 *data;
    u8 *status;
    u64 hdr_phys;
    u64 data_phys;
    u64 status_phys;
    struct spinlock lock;
    bool has_flush;
};

static struct vblk vblk;
static bool vblk_present;

static void vblk_status(struct vblk *v, u8 val)
{
    outb((u16)(v->ioport + VIRTIO_PCI_STATUS), val);
}

static int vblk_queue_setup(struct vblk *v)
{
    u32 size;
    u64 desc_bytes;
    u64 avail_bytes;
    u64 used_off;
    u64 total;
    u8 *base;
    struct page *pages;

    outw((u16)(v->ioport + VIRTIO_PCI_QUEUE_SELECT), 0);
    size = inw((u16)(v->ioport + VIRTIO_PCI_QUEUE_SIZE));
    if (size < 8 || (size & (size - 1)) != 0)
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
    v->mem = base;
    v->mem_phys = __pa(base);
    v->desc = (struct vring_desc *)base;
    v->avail = (struct vring_avail *)(base + desc_bytes);
    v->used = (struct vring_used *)(base + used_off);
    v->size = (u16)size;
    v->last_used = 0;
    v->next_avail = 0;
    outl((u16)(v->ioport + VIRTIO_PCI_QUEUE_PFN), (u32)(v->mem_phys >> 12));
    return 0;
}

static int vblk_request(struct blkdev *dev, u64 lba, u32 count, void *buf,
                        u32 type)
{
    struct vblk *v = dev->private;
    u32 sectors = count;
    u8 *p = buf;
    u64 flags;

    if (sectors == 0)
        return 0;
    if (sectors > VBLK_REQ_SECTORS)
        sectors = VBLK_REQ_SECTORS;
    if (sectors > 128)
        return -EINVAL;
    flags = spin_lock_irqsave(&v->lock);
    v->hdr->type = type;
    v->hdr->reserved = 0;
    v->hdr->sector = lba;
    if (type == VBLK_T_OUT)
        memcpy(v->data, p, (usize)sectors * BLKDEV_SECTOR);
    *v->status = 0xFF;
    v->desc[0].addr = v->hdr_phys;
    v->desc[0].len = sizeof(struct vblk_hdr);
    v->desc[0].flags = VIRTQ_DESC_F_NEXT;
    v->desc[0].next = 1;
    v->desc[1].addr = v->data_phys;
    v->desc[1].len = sectors * BLKDEV_SECTOR;
    v->desc[1].flags = (u16)(VIRTQ_DESC_F_NEXT |
                             (type == VBLK_T_IN ? VIRTQ_DESC_F_WRITE : 0));
    v->desc[1].next = 2;
    v->desc[2].addr = v->status_phys;
    v->desc[2].len = 1;
    v->desc[2].flags = VIRTQ_DESC_F_WRITE;
    v->desc[2].next = 0;
    v->avail->ring[v->avail->idx % v->size] = 0;
    __sync_synchronize();
    v->avail->idx++;
    outw((u16)(v->ioport + VIRTIO_PCI_QUEUE_NOTIFY), 0);
    for (u32 spin = 0; spin < 2000000; spin++) {
        if (v->used->idx != v->last_used)
            break;
        cpu_relax();
    }
    if (v->used->idx == v->last_used) {
        spin_unlock_irqrestore(&v->lock, flags);
        return -EIO;
    }
    v->last_used++;
    if (*v->status != 0) {
        spin_unlock_irqrestore(&v->lock, flags);
        return -EIO;
    }
    if (type == VBLK_T_IN)
        memcpy(p, v->data, (usize)sectors * BLKDEV_SECTOR);
    spin_unlock_irqrestore(&v->lock, flags);
    return 0;
}

static int vblk_read(struct blkdev *dev, u64 lba, u32 count, void *buf)
{
    u8 *p = buf;
    u32 done = 0;

    while (done < count) {
        u32 n = count - done;
        u64 base = lba + done;

        if (n > VBLK_REQ_SECTORS)
            n = VBLK_REQ_SECTORS;
        if (vblk_request(dev, base, n, p + (usize)done * BLKDEV_SECTOR,
                         VBLK_T_IN) != 0)
            return -1;
        done += n;
    }
    return 0;
}

static int vblk_write(struct blkdev *dev, u64 lba, u32 count, const void *buf)
{
    const u8 *p = buf;
    u32 done = 0;

    while (done < count) {
        u32 n = count - done;
        u64 base = lba + done;

        if (n > VBLK_REQ_SECTORS)
            n = VBLK_REQ_SECTORS;
        if (vblk_request(dev, base, n, (void *)(p + (usize)done * BLKDEV_SECTOR),
                         VBLK_T_OUT) != 0)
            return -1;
        done += n;
    }
    return 0;
}

static int vblk_flush(struct blkdev *dev)
{
    struct vblk *v = dev ? dev->private : NULL;
    u64 flags;

    if (!v)
        return -1;
    if (!v->has_flush)
        return 0;
    flags = spin_lock_irqsave(&v->lock);
    v->hdr->type = VBLK_T_FLUSH;
    v->hdr->reserved = 0;
    v->hdr->sector = 0;
    *v->status = 0xFF;
    v->desc[0].addr = v->hdr_phys;
    v->desc[0].len = sizeof(struct vblk_hdr);
    v->desc[0].flags = VIRTQ_DESC_F_NEXT;
    v->desc[0].next = 1;
    v->desc[1].addr = v->status_phys;
    v->desc[1].len = 1;
    v->desc[1].flags = VIRTQ_DESC_F_WRITE;
    v->desc[1].next = 0;
    v->avail->ring[v->avail->idx % v->size] = 0;
    __sync_synchronize();
    v->avail->idx++;
    outw((u16)(v->ioport + VIRTIO_PCI_QUEUE_NOTIFY), 0);
    for (u32 spin = 0; spin < 2000000; spin++) {
        if (v->used->idx != v->last_used)
            break;
        cpu_relax();
    }
    if (v->used->idx == v->last_used) {
        spin_unlock_irqrestore(&v->lock, flags);
        return -EIO;
    }
    v->last_used++;
    int ret = *v->status == 0 ? 0 : -EIO;

    spin_unlock_irqrestore(&v->lock, flags);
    return ret;
}

static u64 vblk_capacity(struct blkdev *dev)
{
    return dev->sectors;
}

static const struct blkdev_ops vblk_ops = {
    .read = vblk_read,
    .write = vblk_write,
    .flush = vblk_flush,
    .capacity = vblk_capacity,
};

int virtio_blk_probe(u8 bus, u8 slot, u8 func)
{
    struct pci_dev pci;
    u16 cmd;
    u16 ioport;
    u64 capacity;
    u8 sector[512];
    u64 sigval = 0;

    if (vblk_present)
        return -EBUSY;
    if (!pci_read_dev(bus, slot, func, &pci))
        return -ENODEV;
    if (pci.vendor != VIRTIO_BLK_VENDOR)
        return -ENODEV;
    if (pci.device != VIRTIO_BLK_LEGACY && pci.device != VIRTIO_BLK_MODERN)
        return -ENODEV;
    if (!pci_bar_is_io(&pci, 0))
        return -ENODEV;
    if (pci_bar_base(&pci, 0) == 0) {
        u32 size = pci_bar_size(&pci, 0);
        u16 base = 0xD000;

        if (size == 0)
            size = 0x100;
        if (size > 0x1000)
            return -ENODEV;
        for (int try = 0; try < 32; try++) {
            if (!pci_bar_in_use(base, size))
                break;
            base = (u16)(base + 0x100);
        }
        if (pci_assign_io_bar(&pci, 0, base) != 0)
            return -ENODEV;
    }
    memset(&vblk, 0, sizeof(vblk));
    vblk.pci = pci;
    ioport = (u16)pci_bar_base(&pci, 0);
    vblk.ioport = ioport;
    pci_enable(&pci);
    cmd = pci_config_read16(bus, slot, func, 0x04);
    pci_config_write16(bus, slot, func, 0x04, (u16)(cmd | PCI_CMD_IO |
                                                    PCI_CMD_BUS_MASTER));
    vblk_status(&vblk, 0);
    for (int i = 0; i < 1000; i++)
        io_wait();
    vblk_status(&vblk, VIRTIO_STATUS_ACKNOWLEDGE);
    vblk_status(&vblk, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER);
    {
        u32 host = inl((u16)(ioport + VIRTIO_PCI_HOST_FEATURES));
        u32 guest = host & VIRTIO_BLK_F_FLUSH;

        vblk.has_flush = guest != 0;
        outl((u16)(ioport + VIRTIO_PCI_GUEST_FEATURES), guest);
    }
    if (vblk_queue_setup(&vblk) != 0)
        return -ENOMEM;
    vblk.hdr = kmalloc(sizeof(struct vblk_hdr));
    vblk.data = kmalloc(VBLK_REQ_SECTORS * BLKDEV_SECTOR);
    vblk.status = kmalloc(8);
    if (!vblk.hdr || !vblk.data || !vblk.status)
        return -ENOMEM;
    vblk.hdr_phys = __pa(vblk.hdr);
    vblk.data_phys = __pa(vblk.data);
    vblk.status_phys = __pa(vblk.status);
    vblk_status(&vblk, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER |
                           VIRTIO_STATUS_DRIVER_OK);
    capacity = 0;
    for (int i = 0; i < 8; i++)
        capacity |= (u64)inb((u16)(ioport + VIRTIO_PCI_CONFIG + i)) << (i * 8);
    strlcpy(vblk.dev.name, "vda", BLKDEV_NAME_LEN);
    vblk.dev.ops = &vblk_ops;
    vblk.dev.sectors = capacity;
    vblk.dev.private = &vblk;
    spin_init(&vblk.lock, "vblk");
    vblk_present = true;
    memset(sector, 0, sizeof(sector));
    if (blkdev_read(&vblk.dev, 0, 1, sector) == 0) {
        for (int i = 0; i < 8; i++)
            sigval = (sigval << 8) | sector[i];
    }
    pr_info("blk: hotplug %s %lu sectors sig=%08lx%08lx\n", vblk.dev.name,
            (unsigned long)capacity, (unsigned long)(sigval >> 32),
            (unsigned long)(sigval & 0xFFFFFFFFul));
    blkdev_register(&vblk.dev);
    return 0;
}

int virtio_blk_scan(void)
{
    struct pci_dev pci;

    if (vblk_present)
        return 0;
    if (pci_find(VIRTIO_BLK_VENDOR, VIRTIO_BLK_LEGACY, &pci) == 0)
        return virtio_blk_probe(pci.bus, pci.slot, pci.func);
    if (pci_find(VIRTIO_BLK_VENDOR, VIRTIO_BLK_MODERN, &pci) == 0)
        return virtio_blk_probe(pci.bus, pci.slot, pci.func);
    return -ENODEV;
}
