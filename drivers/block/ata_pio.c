#include <freax/types.h>
#include <freax/string.h>
#include <freax/spinlock.h>
#include <freax/printk.h>
#include <freax/blkdev.h>
#include <asm/io.h>

#define ATA_PRIMARY_IO    0x1F0
#define ATA_PRIMARY_CTRL  0x3F6
#define ATA_SECONDARY_IO  0x170
#define ATA_SECONDARY_CTRL 0x376

#define ATA_REG_DATA      0
#define ATA_REG_ERROR     1
#define ATA_REG_SECCOUNT  2
#define ATA_REG_LBA0      3
#define ATA_REG_LBA1      4
#define ATA_REG_LBA2      5
#define ATA_REG_DRIVE     6
#define ATA_REG_STATUS    7
#define ATA_REG_COMMAND   7

#define ATA_SR_BSY  0x80
#define ATA_SR_DRDY 0x40
#define ATA_SR_DRQ  0x08
#define ATA_SR_DF   0x20
#define ATA_SR_ERR  0x01

#define ATA_CMD_READ_PIO      0x20
#define ATA_CMD_READ_PIO_EXT  0x24
#define ATA_CMD_WRITE_PIO     0x30
#define ATA_CMD_WRITE_PIO_EXT 0x34
#define ATA_CMD_IDENTIFY      0xEC
#define ATA_CMD_IDENTIFY_PACKET 0xA1
#define ATA_CMD_PACKET        0xA0
#define ATA_CMD_FLUSH         0xE7
#define ATA_CMD_FLUSH_EXT     0xEA

struct ata_chan {
    u16 io;
    u16 ctrl;
};

static const struct ata_chan ata_chans[2] = {
    { ATA_PRIMARY_IO, ATA_PRIMARY_CTRL },
    { ATA_SECONDARY_IO, ATA_SECONDARY_CTRL },
};

static struct blkdev ata_devs[4];
static struct spinlock ata_chan_locks[2];
static bool ata_atapi[4];
static u32 ata_block_size[4];
static u8 ata_packet_bytes[4];

static inline u16 ata_base(struct blkdev *dev)
{
    u64 id = (u64)dev->private;

    return ata_chans[(id >> 1) & 1].io;
}

static inline u16 ata_ctrl_base(struct blkdev *dev)
{
    u64 id = (u64)dev->private;

    return ata_chans[(id >> 1) & 1].ctrl;
}

static inline u8 ata_slave(struct blkdev *dev)
{
    return (u8)((u64)dev->private & 1);
}

static int ata_wait(struct blkdev *dev, u32 mask, u32 value, u32 spins)
{
    u16 base = ata_base(dev);

    for (u32 i = 0; i < spins; i++) {
        u8 st = inb((u16)(base + ATA_REG_STATUS));

        if ((st & mask) == value)
            return 0;
        if (st & (ATA_SR_ERR | ATA_SR_DF))
            return -1;
        /* Each status read is already a serializing port I/O.  Do not add
         * an extra outb(0x80) per poll: under virtualized PIO a long wait
         * with IRQs disabled starved TLB-shootdown IPIs and the NMI
         * watchdog for many seconds. */
    }
    return -1;
}

static void ata_delay400(struct blkdev *dev)
{
    for (u32 i = 0; i < 4; i++)
        inb(ata_ctrl_base(dev));
}

static int ata_identify_chan(u32 chan, u8 slave, u16 *buf, bool *atapi)
{
    u16 base = ata_chans[chan].io;
    u8 lba1, lba2;

    if (atapi)
        *atapi = false;
    outb((u16)(base + ATA_REG_DRIVE), (u8)(0xA0 | (slave << 4)));
    for (u32 i = 0; i < 4; i++)
        inb(ata_chans[chan].ctrl);
    outb((u16)(base + ATA_REG_SECCOUNT), 0);
    outb((u16)(base + ATA_REG_LBA0), 0);
    outb((u16)(base + ATA_REG_LBA1), 0);
    outb((u16)(base + ATA_REG_LBA2), 0);
    outb((u16)(base + ATA_REG_COMMAND), ATA_CMD_IDENTIFY);
    if (inb((u16)(base + ATA_REG_STATUS)) == 0)
        return -1;
    for (u32 i = 0; i < 100000; i++) {
        u8 st = inb((u16)(base + ATA_REG_STATUS));

        if (!(st & ATA_SR_BSY))
            break;
        if (st & (ATA_SR_ERR | ATA_SR_DF))
            return -1;
        io_wait();
    }
    lba1 = inb((u16)(base + ATA_REG_LBA1));
    lba2 = inb((u16)(base + ATA_REG_LBA2));
    if ((lba1 == 0x14 && lba2 == 0xeb) || (lba1 == 0x69 && lba2 == 0x96)) {
        outb((u16)(base + ATA_REG_COMMAND), ATA_CMD_IDENTIFY_PACKET);
        for (u32 i = 0; i < 4; i++)
            inb(ata_chans[chan].ctrl);
        for (u32 i = 0; i < 100000; i++) {
            u8 st = inb((u16)(base + ATA_REG_STATUS));

            if (!(st & ATA_SR_BSY))
                break;
            if (st & (ATA_SR_ERR | ATA_SR_DF))
                return -1;
            io_wait();
        }
        for (u32 i = 0; i < 100000; i++) {
            u8 st = inb((u16)(base + ATA_REG_STATUS));

            if (st & ATA_SR_DRQ)
                break;
            if (st & (ATA_SR_ERR | ATA_SR_DF))
                return -1;
            io_wait();
        }
        for (u32 i = 0; i < 256; i++)
            buf[i] = inw((u16)(base + ATA_REG_DATA));
        if (atapi)
            *atapi = true;
        return 0;
    }
    if (lba1 != 0 || lba2 != 0)
        return -1;
    for (u32 i = 0; i < 100000; i++) {
        u8 st = inb((u16)(base + ATA_REG_STATUS));

        if ((st & ATA_SR_DRDY) && !(st & ATA_SR_BSY))
            break;
        if (st & (ATA_SR_ERR | ATA_SR_DF))
            return -1;
        io_wait();
    }
    for (u32 i = 0; i < 256; i++)
        buf[i] = inw((u16)(base + ATA_REG_DATA));
    return 0;
}

static int ata_atapi_status(u16 base, u8 want_drq, u32 spins)
{
    for (u32 i = 0; i < spins; i++) {
        u8 st = inb((u16)(base + ATA_REG_STATUS));

        if (st == 0 || st == 0xff)
            return -1;
        if (!(st & ATA_SR_BSY)) {
            if (st & (ATA_SR_ERR | ATA_SR_DF))
                return -1;
            if ((st & ATA_SR_DRQ) == want_drq)
                return 0;
        }
        io_wait();
    }
    return -1;
}

static int ata_atapi_packet(u32 chan, u8 slave, u8 packet_bytes,
                            const u8 *cmd, void *buffer, u32 bytes)
{
    u16 base = ata_chans[chan].io;
    u8 *out = buffer;
    u32 transferred = 0;

    if (!cmd || !out || !bytes || bytes > 65534 ||
        (packet_bytes != 12 && packet_bytes != 16))
        return -1;
    outb((u16)(base + ATA_REG_DRIVE), (u8)(0xA0 | (slave << 4)));
    for (u32 i = 0; i < 4; i++)
        inb(ata_chans[chan].ctrl);
    if (ata_atapi_status(base, 0, 100000) != 0)
        return -1;
    outb((u16)(base + ATA_REG_ERROR), 0);
    outb((u16)(base + ATA_REG_SECCOUNT), 0);
    outb((u16)(base + ATA_REG_LBA0), 0);
    outb((u16)(base + ATA_REG_LBA1), (u8)bytes);
    outb((u16)(base + ATA_REG_LBA2), (u8)(bytes >> 8));
    outb((u16)(base + ATA_REG_COMMAND), ATA_CMD_PACKET);
    for (u32 i = 0; i < 4; i++)
        inb(ata_chans[chan].ctrl);
    if (ata_atapi_status(base, ATA_SR_DRQ, 100000) != 0)
        return -1;
    if ((inb((u16)(base + ATA_REG_SECCOUNT)) & 3) != 1)
        return -1;
    for (u32 i = 0; i < packet_bytes; i += 2)
        outw((u16)(base + ATA_REG_DATA),
             (u16)cmd[i] | ((u16)(i + 1 < packet_bytes ? cmd[i + 1] : 0) << 8));
    for (u32 phases = 0; phases <= bytes; phases++) {
        if (ata_atapi_status(base, ATA_SR_DRQ, 100000) != 0)
            return -1;
        if ((inb((u16)(base + ATA_REG_SECCOUNT)) & 3) != 2)
            return -1;
        u32 phase = (u32)inb((u16)(base + ATA_REG_LBA1)) |
                    ((u32)inb((u16)(base + ATA_REG_LBA2)) << 8);

        if (!phase || phase > bytes - transferred)
            return -1;
        u32 words = phase / 2;

        for (u32 i = 0; i < words; i++) {
            u16 w = inw((u16)(base + ATA_REG_DATA));

            out[transferred + i * 2] = (u8)w;
            out[transferred + i * 2 + 1] = (u8)(w >> 8);
        }
        if (phase & 1)
            out[transferred + phase - 1] = (u8)inw((u16)(base + ATA_REG_DATA));
        transferred += phase;
        for (u32 i = 0; i < 4; i++)
            inb(ata_chans[chan].ctrl);
        if (transferred == bytes) {
            (void)ata_atapi_status(base, 0, 100000);
            return 0;
        }
    }
    return -1;
}

static u32 ata_be32(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

static int ata_atapi_capacity(u32 chan, u8 slave, u8 packet_bytes,
                              u64 *blocks, u32 *block_size)
{
    u8 cdb[16], cap[8];
    int ret;

    memset(cdb, 0, sizeof(cdb));
    cdb[0] = 0x25;
    ret = ata_atapi_packet(chan, slave, packet_bytes, cdb, cap, 8);
    if (ret != 0) {
        u8 sense_cmd[16], sense[18];

        memset(sense_cmd, 0, sizeof(sense_cmd));
        memset(sense, 0, sizeof(sense));
        sense_cmd[0] = 0x03;
        sense_cmd[4] = 18;
        if (ata_atapi_packet(chan, slave, packet_bytes, sense_cmd, sense,
                             sizeof(sense)) != 0 ||
            (sense[0] & 0x7e) != 0x70 || (sense[2] & 15) != 6)
            return -1;
        ret = ata_atapi_packet(chan, slave, packet_bytes, cdb, cap, 8);
    }
    if (ret != 0)
        return -1;
    u32 last = ata_be32(cap);
    u32 bs = ata_be32(cap + 4);

    if (last == 0xffffffffu || bs < 512 || bs > 65534 ||
        (bs & (bs - 1)))
        return -1;
    *blocks = (u64)last + 1;
    *block_size = bs;
    return 0;
}

static int ata_atapi_read_locked(struct blkdev *dev, u64 lba, u32 count,
                                 void *buf)
{
    u32 idx = (u32)(u64)dev->private;
    u32 chan = idx >> 1;
    u8 slave = (u8)(idx & 1);
    u32 bs = ata_block_size[idx];
    u8 packet_bytes = ata_packet_bytes[idx];
    u64 offset = lba * 512;
    u64 total = (u64)count * 512;
    u8 *out = buf;
    u8 block[4096];

    if (!ata_atapi[idx] || !bs || bs > sizeof(block))
        return -1;
    while (total) {
        u64 blk = offset / bs;
        u32 within = (u32)(offset % bs);
        u32 take = bs - within;
        u8 cdb[16];

        if (take > total)
            take = (u32)total;
        if (blk > 0xffffffffu)
            return -1;
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x28;
        cdb[2] = (u8)(blk >> 24);
        cdb[3] = (u8)(blk >> 16);
        cdb[4] = (u8)(blk >> 8);
        cdb[5] = (u8)blk;
        cdb[8] = 1;
        if (ata_atapi_packet(chan, slave, packet_bytes, cdb, block, bs) != 0)
            return -1;
        memcpy(out, block + within, take);
        out += take;
        offset += take;
        total -= take;
    }
    return 0;
}

static int ata_read_locked(struct blkdev *dev, u64 lba, u32 count, void *buf)
{
    u8 slave = ata_slave(dev);
    u16 base = ata_base(dev);
    u16 *dst = buf;

    while (count) {
        u32 n = count > 128 ? 128 : count;
        bool lba28 = (lba + n) <= 0x0FFFFFFFull;

        outb((u16)(base + ATA_REG_DRIVE), (u8)((lba28 ? 0xE0 : 0x40) |
                                               (slave << 4) |
                                               ((lba >> 24) & 0x0F)));
        ata_delay400(dev);
        if (lba28) {
            outb((u16)(base + ATA_REG_SECCOUNT), (u8)n);
            outb((u16)(base + ATA_REG_LBA0), (u8)lba);
            outb((u16)(base + ATA_REG_LBA1), (u8)(lba >> 8));
            outb((u16)(base + ATA_REG_LBA2), (u8)(lba >> 16));
            outb((u16)(base + ATA_REG_COMMAND), ATA_CMD_READ_PIO);
        } else {
            outb((u16)(base + ATA_REG_SECCOUNT), (u8)(n >> 8));
            outb((u16)(base + ATA_REG_LBA0), (u8)(lba >> 24));
            outb((u16)(base + ATA_REG_LBA1), (u8)(lba >> 32));
            outb((u16)(base + ATA_REG_LBA2), (u8)(lba >> 40));
            outb((u16)(base + ATA_REG_SECCOUNT), (u8)n);
            outb((u16)(base + ATA_REG_LBA0), (u8)lba);
            outb((u16)(base + ATA_REG_LBA1), (u8)(lba >> 8));
            outb((u16)(base + ATA_REG_LBA2), (u8)(lba >> 16));
            outb((u16)(base + ATA_REG_COMMAND), ATA_CMD_READ_PIO_EXT);
        }
        for (u32 s = 0; s < n; s++) {
            if (ata_wait(dev, ATA_SR_BSY, 0, 100000) != 0)
                return -1;
            if (ata_wait(dev, ATA_SR_DRQ, ATA_SR_DRQ, 100000) != 0)
                return -1;
            for (u32 i = 0; i < 256; i++)
                *dst++ = inw((u16)(base + ATA_REG_DATA));
        }
        lba += n;
        count -= n;
    }
    return 0;
}

static int ata_write_locked(struct blkdev *dev, u64 lba, u32 count, const void *buf)
{
    u8 slave = ata_slave(dev);
    u16 base = ata_base(dev);
    const u16 *src = buf;

    while (count) {
        u32 n = count > 128 ? 128 : count;
        bool lba28 = (lba + n) <= 0x0FFFFFFFull;

        outb((u16)(base + ATA_REG_DRIVE), (u8)((lba28 ? 0xE0 : 0x40) |
                                               (slave << 4) |
                                               ((lba >> 24) & 0x0F)));
        ata_delay400(dev);
        if (lba28) {
            outb((u16)(base + ATA_REG_SECCOUNT), (u8)n);
            outb((u16)(base + ATA_REG_LBA0), (u8)lba);
            outb((u16)(base + ATA_REG_LBA1), (u8)(lba >> 8));
            outb((u16)(base + ATA_REG_LBA2), (u8)(lba >> 16));
            outb((u16)(base + ATA_REG_COMMAND), ATA_CMD_WRITE_PIO);
        } else {
            outb((u16)(base + ATA_REG_SECCOUNT), (u8)(n >> 8));
            outb((u16)(base + ATA_REG_LBA0), (u8)(lba >> 24));
            outb((u16)(base + ATA_REG_LBA1), (u8)(lba >> 32));
            outb((u16)(base + ATA_REG_LBA2), (u8)(lba >> 40));
            outb((u16)(base + ATA_REG_SECCOUNT), (u8)n);
            outb((u16)(base + ATA_REG_LBA0), (u8)lba);
            outb((u16)(base + ATA_REG_LBA1), (u8)(lba >> 8));
            outb((u16)(base + ATA_REG_LBA2), (u8)(lba >> 16));
            outb((u16)(base + ATA_REG_COMMAND), ATA_CMD_WRITE_PIO_EXT);
        }
        for (u32 s = 0; s < n; s++) {
            if (ata_wait(dev, ATA_SR_BSY, 0, 100000) != 0)
                return -1;
            if (ata_wait(dev, ATA_SR_DRQ, ATA_SR_DRQ, 100000) != 0)
                return -1;
            for (u32 i = 0; i < 256; i++)
                outw((u16)(base + ATA_REG_DATA), *src++);
        }
        /* Do not issue an ATA cache flush for ordinary writes.  QEMU maps
         * each FLUSH to a host fsync; ext2 updates several metadata blocks
         * per allocation, so flushing made a 1 MiB save take minutes.
         * Wait for the last sector's command to retire instead. */
        if (ata_wait(dev, ATA_SR_BSY, 0, 100000) != 0)
            return -1;
        lba += n;
        count -= n;
    }
    return 0;
}

static int ata_read(struct blkdev *dev, u64 lba, u32 count, void *buf)
{
    u32 idx = (u32)(u64)dev->private;
    u64 flags = spin_lock_irqsave(&ata_chan_locks[(idx >> 1) & 1]);
    int ret = ata_atapi[idx] ? ata_atapi_read_locked(dev, lba, count, buf) :
                               ata_read_locked(dev, lba, count, buf);

    spin_unlock_irqrestore(&ata_chan_locks[(idx >> 1) & 1], flags);
    return ret;
}

static int ata_write(struct blkdev *dev, u64 lba, u32 count, const void *buf)
{
    u32 idx = (u32)(u64)dev->private;
    u64 flags;
    int ret;

    if (ata_atapi[idx])
        return -1;
    flags = spin_lock_irqsave(&ata_chan_locks[(idx >> 1) & 1]);
    ret = ata_write_locked(dev, lba, count, buf);
    spin_unlock_irqrestore(&ata_chan_locks[(idx >> 1) & 1], flags);
    return ret;
}

static u64 ata_capacity(struct blkdev *dev)
{
    return dev->sectors;
}

static int ata_flush_dev(struct blkdev *dev)
{
    u16 base = ata_base(dev);
    u8 slave = ata_slave(dev);
    u64 flags;
    int ret = 0;

    if (!dev)
        return -1;
    if (ata_atapi[(u32)(u64)dev->private])
        return 0;
    flags = spin_lock_irqsave(&ata_chan_locks[((u64)dev->private >> 1) & 1]);
    outb((u16)(base + ATA_REG_DRIVE), (u8)(0xE0 | (slave << 4)));
    ata_delay400(dev);
    outb((u16)(base + ATA_REG_COMMAND), ATA_CMD_FLUSH);
    if (ata_wait(dev, ATA_SR_BSY, 0, 100000) != 0 ||
        ata_wait(dev, ATA_SR_DRDY, ATA_SR_DRDY, 100000) != 0)
        ret = -1;
    spin_unlock_irqrestore(&ata_chan_locks[((u64)dev->private >> 1) & 1], flags);
    return ret;
}

static const struct blkdev_ops ata_ops = {
    .read = ata_read,
    .write = ata_write,
    .flush = ata_flush_dev,
    .capacity = ata_capacity,
};

static const struct blkdev_ops ata_atapi_ops = {
    .read = ata_read,
    .flush = ata_flush_dev,
    .capacity = ata_capacity,
};

static bool ata_registered(const char *name)
{
    for (struct blkdev *d = blkdev_first(); d; d = blkdev_next(d))
        if (!strcmp(d->name, name))
            return true;
    return false;
}

static int ata_scan_one(u32 chan, u8 slave)
{
    static u16 id[256];
    u32 idx = chan * 2 + slave;
    struct blkdev *dev = &ata_devs[idx];
    char name[8];
    u64 sectors;
    bool atapi = false;

    snprintf(name, sizeof(name), "ata%u", idx);
    if (ata_registered(name))
        return 1;
    if (ata_identify_chan(chan, slave, id, &atapi) != 0)
        return -1;
    if (atapi) {
        u64 blocks = 0;
        u32 bs = 0;
        u8 packet = (u8)((id[0] & 3) ? 16 : 12);

        if (((id[0] >> 8) & 0x1f) != 5 || (id[0] & 3) > 1)
            return -1;
        if (ata_atapi_capacity(chan, slave, packet, &blocks, &bs) != 0) {
            pr_info("ata: ata%u ATAPI capacity failed\n", idx);
            return -1;
        }
        sectors = blocks * bs / 512u;
        if (!sectors)
            return -1;
        ata_atapi[idx] = true;
        ata_block_size[idx] = bs;
        ata_packet_bytes[idx] = packet;
        strlcpy(dev->name, name, BLKDEV_NAME_LEN);
        dev->ops = &ata_atapi_ops;
        dev->sectors = sectors;
        dev->private = (void *)(u64)idx;
        blkdev_register(dev);
        pr_info("ata: %s ATAPI read-only %lu 512-sectors bs=%u\n",
                dev->name, (unsigned long)sectors, bs);
        return 0;
    }
    ata_atapi[idx] = false;
    if (!(id[49] & (1u << 9)))
        return -1;
    sectors = (u64)id[60] | ((u64)id[61] << 16);
    if (sectors == 0)
        return -1;
    strlcpy(dev->name, name, BLKDEV_NAME_LEN);
    dev->ops = &ata_ops;
    dev->sectors = sectors;
    dev->private = (void *)(u64)idx;
    blkdev_register(dev);
    pr_info("blk: hotplug %s %lu sectors\n", dev->name, sectors);
    return 0;
}

void ata_pio_rescan(void)
{
    for (u32 chan = 0; chan < 2; chan++)
        for (u8 slave = 0; slave < 2; slave++)
            ata_scan_one(chan, slave);
}

void ata_pio_init(void)
{
    for (u32 chan = 0; chan < 2; chan++)
        for (u8 slave = 0; slave < 2; slave++)
            ata_scan_one(chan, slave);
}
