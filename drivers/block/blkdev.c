#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/blkdev.h>
#include <freax/vfs.h>
#include <freax/fs.h>

static struct blkdev *blkdev_head;

void blkdev_register(struct blkdev *dev)
{
    if (!dev)
        return;
    dev->next = blkdev_head;
    blkdev_head = dev;
    pr_info("blk: %s %lu sectors (%lu MiB)\n", dev->name, dev->sectors,
            (dev->sectors * BLKDEV_SECTOR) >> 20);
}

void blkdev_unregister(struct blkdev *dev)
{
    struct blkdev **p;

    if (!dev)
        return;
    for (p = &blkdev_head; *p; p = &(*p)->next) {
        if (*p == dev) {
            vfs_blkdev_removed(dev);
            *p = dev->next;
            dev->next = NULL;
            pr_info("blk: %s removed\n", dev->name);
            return;
        }
    }
}

struct blkdev *blkdev_first(void)
{
    return blkdev_head;
}

struct blkdev *blkdev_next(struct blkdev *dev)
{
    return dev ? dev->next : NULL;
}

int blkdev_read(struct blkdev *dev, u64 lba, u32 count, void *buf)
{
    if (!dev || !dev->ops || !dev->ops->read)
        return -1;
    if (lba + count > dev->sectors)
        return -1;
    return dev->ops->read(dev, lba, count, buf);
}

int blkdev_write(struct blkdev *dev, u64 lba, u32 count, const void *buf)
{
    if (!dev || !dev->ops || !dev->ops->write)
        return -1;
    if (lba + count > dev->sectors)
        return -1;
    return dev->ops->write(dev, lba, count, buf);
}

int blkdev_flush(struct blkdev *dev)
{
    if (!dev || !dev->ops || !dev->ops->flush)
        return 0;
    return dev->ops->flush(dev);
}

int blkdev_flush_all(void)
{
    int ret = 0;
    struct blkdev *d;

    for (d = blkdev_head; d; d = d->next)
        if (blkdev_flush(d) != 0)
            ret = -1;
    return ret;
}

u64 blkdev_capacity(struct blkdev *dev)
{
    return dev && dev->ops && dev->ops->capacity ? dev->ops->capacity(dev) : 0;
}

u32 blkdev_count(void)
{
    u32 n = 0;
    struct blkdev *d;

    for (d = blkdev_head; d; d = d->next)
        n++;
    return n;
}
