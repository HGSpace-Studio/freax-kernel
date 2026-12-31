#ifndef FREAX_BLKDEV_H
#define FREAX_BLKDEV_H

#include <freax/types.h>

#define BLKDEV_NAME_LEN 16
#define BLKDEV_SECTOR   512

struct blkdev;

struct blkdev_ops {
    int (*read)(struct blkdev *dev, u64 lba, u32 count, void *buf);
    int (*write)(struct blkdev *dev, u64 lba, u32 count, const void *buf);
    int (*flush)(struct blkdev *dev);
    u64 (*capacity)(struct blkdev *dev);
};

struct blkdev {
    char name[BLKDEV_NAME_LEN];
    const struct blkdev_ops *ops;
    u64 sectors;
    void *private;
    struct blkdev *next;
};

void blkdev_register(struct blkdev *dev);
void blkdev_unregister(struct blkdev *dev);
struct blkdev *blkdev_first(void);
struct blkdev *blkdev_next(struct blkdev *dev);
int blkdev_read(struct blkdev *dev, u64 lba, u32 count, void *buf);
int blkdev_write(struct blkdev *dev, u64 lba, u32 count, const void *buf);
int blkdev_flush(struct blkdev *dev);
int blkdev_flush_all(void);
u64 blkdev_capacity(struct blkdev *dev);
u32 blkdev_count(void);

void ata_pio_init(void);
void ata_pio_rescan(void);
int virtio_blk_scan(void);

#endif
