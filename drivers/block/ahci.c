#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/blkdev.h>
#include <freax/pci.h>
#include <freax/spinlock.h>
#include <freax/mm.h>
#include <freax/time.h>
#include <asm/pgtable.h>

#define AHCI_CLASS 0x01
#define AHCI_SUBCLASS 0x06
#define AHCI_SIG_SATA 0x00000101u
#define AHCI_SIG_ATAPI 0xeb140101u
#define AHCI_MAX_PORT 4

#define HBA_CAP 0x00
#define HBA_GHC 0x04
#define HBA_PI 0x0c
#define HBA_AE 0x80000000u
#define HBA_HR 0x00000001u

#define PORT_CLB 0x00
#define PORT_FB 0x08
#define PORT_IS 0x10
#define PORT_CMD 0x18
#define PORT_TFD 0x20
#define PORT_SIG 0x24
#define PORT_SSTS 0x28
#define PORT_SERR 0x30
#define PORT_CI 0x38
#define PORT_OFF 0x100

#define CMD_ST 0x0001u
#define CMD_FRE 0x0010u
#define CMD_CR 0x8000u
#define IS_TFES 0x40000000u
#define IS_HBFS 0x20000000u
#define DET_PRESENT 3u

struct ahci_port {
    struct blkdev dev;
    volatile u32 *regs;
    u8 *cmd_list;
    u8 *fis;
    u8 *cmd_table;
    u8 *data;
    u64 cmd_phys;
    u64 fis_phys;
    u64 tbl_phys;
    u64 data_phys;
    u32 port;
    u32 block_size;
    bool atapi;
    bool ready;
};

struct cmd_header {
    u16 flags;
    u16 prdtl;
    u32 prdbc;
    u32 ctba;
    u32 ctbau;
    u32 rsv[4];
} __packed;

struct fis_h2d {
    u8 type;
    u8 flags;
    u8 cmd;
    u8 featurel;
    u8 lba0;
    u8 lba1;
    u8 lba2;
    u8 device;
    u8 lba3;
    u8 lba4;
    u8 lba5;
    u8 featureh;
    u8 countl;
    u8 counth;
    u8 icc;
    u8 control;
    u8 rsv[4];
} __packed;

struct prdt {
    u32 dba;
    u32 dbau;
    u32 rsv;
    u32 dbc;
} __packed;

static struct ahci_port ahci_ports[AHCI_MAX_PORT];
static u32 ahci_count;
static bool ahci_ready;
static struct spinlock ahci_lock = SPINLOCK_INITIALIZER("ahci");

static inline u32 rd(volatile u32 *p, u32 off)
{
    return *(volatile u32 *)((u8 *)p + off);
}

static inline void wr(volatile u32 *p, u32 off, u32 value)
{
    *(volatile u32 *)((u8 *)p + off) = value;
}

static int ahci_wait(volatile u32 *regs, u32 mask, u32 value, u32 spins)
{
    for (u32 i = 0; i < spins; i++) {
        if ((rd(regs, PORT_CMD) & mask) == value)
            return 0;
        __asm__ volatile("pause");
    }
    return -1;
}

static void ahci_port_stop(struct ahci_port *p)
{
    wr(p->regs, PORT_CMD, rd(p->regs, PORT_CMD) & ~(CMD_ST | CMD_FRE));
    ahci_wait(p->regs, CMD_CR | CMD_FRE | CMD_ST, 0, 2000000);
    wr(p->regs, PORT_CMD, rd(p->regs, PORT_CMD) | CMD_FRE);
    wr(p->regs, PORT_CMD, rd(p->regs, PORT_CMD) | CMD_ST);
}

static int ahci_wait_cmd(struct ahci_port *p, u32 mask)
{
    u64 start = time_uptime_ms();

    for (;;) {
        u32 ci = rd(p->regs, PORT_CI);
        u32 is = rd(p->regs, PORT_IS);

        if (is & (IS_TFES | IS_HBFS))
            return -1;
        if (!(ci & mask))
            return 0;
        if (rd(p->regs, PORT_TFD) & 0x21u)
            return -1;
        if (time_uptime_ms() - start >= 120000)
            return -1;
        __asm__ volatile("pause");
    }
}

static int ahci_cmd_raw(struct ahci_port *p, u8 cmd, u32 count, u64 lba,
                        bool write)
{
    struct cmd_header *h = (struct cmd_header *)p->cmd_list;
    struct fis_h2d *f = (struct fis_h2d *)p->cmd_table;
    struct prdt *pr = (struct prdt *)(p->cmd_table + 0x80);

    memset(p->cmd_list, 0, 1024);
    memset(p->cmd_table, 0, 256);
    f->type = 0x27;
    f->flags = 0x80;
    f->cmd = cmd;
    f->device = (cmd == 0xec || cmd == 0xa1) ? 0xa0 : 0x40;
    f->lba0 = (u8)lba;
    f->lba1 = (u8)(lba >> 8);
    f->lba2 = (u8)(lba >> 16);
    f->lba3 = (u8)(lba >> 24);
    f->lba4 = (u8)(lba >> 32);
    f->lba5 = (u8)(lba >> 40);
    f->countl = cmd == 0xec ? 0 : (u8)count;
    f->counth = cmd == 0xec ? 0 : (u8)(count >> 8);
    h->flags = 5 | (write ? (1u << 6) : 0);
    h->ctba = (u32)p->tbl_phys;
    h->ctbau = (u32)(p->tbl_phys >> 32);
    {
        u32 nsec = (cmd == 0xec || cmd == 0xa1) ? 1 : count;

        if (nsec) {
            h->prdtl = 1;
            pr->dba = (u32)p->data_phys;
            pr->dbau = (u32)(p->data_phys >> 32);
            pr->dbc = (nsec * BLKDEV_SECTOR - 1) | 0x80000000u;
        }
    }
    __asm__ volatile("mfence" ::: "memory");
    wr(p->regs, PORT_IS, 0xffffffffu);
    wr(p->regs, PORT_SERR, 0xffffffffu);
    wr(p->regs, PORT_CI, 1);
    if (ahci_wait_cmd(p, 1) != 0) {
        pr_info("ahci: port %u cmd %x lba=%lx n=%u failed ci=%x is=%x tfd=%x serr=%x\n",
                p->port, cmd, (unsigned long)lba, count,
                rd(p->regs, PORT_CI), rd(p->regs, PORT_IS),
                rd(p->regs, PORT_TFD), rd(p->regs, PORT_SERR));
        return -1;
    }
    return 0;
}

static bool ahci_cmd(struct ahci_port *p, u8 cmd, u32 count, u64 lba,
                     bool write)
{
    u64 flags = spin_lock_irqsave(&ahci_lock);
    bool ok = ahci_cmd_raw(p, cmd, count, lba, write) == 0;

    spin_unlock_irqrestore(&ahci_lock, flags);
    return ok;
}

static int ahci_atapi_raw(struct ahci_port *p, const u8 *cdb, u32 data_len)
{
    struct cmd_header *h = (struct cmd_header *)p->cmd_list;
    struct fis_h2d *f = (struct fis_h2d *)p->cmd_table;
    struct prdt *pr = (struct prdt *)(p->cmd_table + 0x80);

    if (!p || !p->ready || !p->atapi || !cdb || !data_len || data_len > 64 * 1024)
        return -1;
    memset(p->cmd_list, 0, 1024);
    memset(p->cmd_table, 0, 0x80);
    memset(p->data, 0, data_len);
    f->type = 0x27;
    f->flags = 0x80;
    f->cmd = 0xa0;
    f->featurel = 0x05; /* DMA, device-to-host */
    f->device = 0;
    f->lba1 = 0xff; /* PACKET byte-count limit */
    f->lba2 = 0xff;
    memcpy(p->cmd_table + 0x40, cdb, 12);
    h->flags = 0x05 | (1u << 5); /* PxCMD: CFL=5, ATAPI */
    h->ctba = (u32)p->tbl_phys;
    h->ctbau = (u32)(p->tbl_phys >> 32);
    h->prdtl = 1;
    pr->dba = (u32)p->data_phys;
    pr->dbau = (u32)(p->data_phys >> 32);
    pr->dbc = (data_len - 1) | 0x80000000u;
    __asm__ volatile("mfence" ::: "memory");
    wr(p->regs, PORT_IS, 0xffffffffu);
    wr(p->regs, PORT_SERR, 0xffffffffu);
    wr(p->regs, PORT_CI, 1);
    if (ahci_wait_cmd(p, 1) != 0) {
        pr_info("ahci: port %u ATAPI cmd %x failed ci=%x is=%x tfd=%x\n",
                p->port, cdb[0], rd(p->regs, PORT_CI), rd(p->regs, PORT_IS),
                rd(p->regs, PORT_TFD));
        return -1;
    }
    if (rd(p->regs, PORT_TFD) & 0x21u)
        return -1;
    return 0;
}

static int ahci_atapi_read10_locked(struct ahci_port *p, u32 lba, u32 blocks)
{
    u8 cdb[12];

    if (!blocks || blocks > 0xffff || blocks * p->block_size > 64 * 1024)
        return -1;
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = 0x28; /* READ(10) */
    cdb[2] = (u8)(lba >> 24);
    cdb[3] = (u8)(lba >> 16);
    cdb[4] = (u8)(lba >> 8);
    cdb[5] = (u8)lba;
    cdb[7] = (u8)(blocks >> 8);
    cdb[8] = (u8)blocks;
    return ahci_atapi_raw(p, cdb, blocks * p->block_size);
}

static int ahci_atapi_read_locked(struct ahci_port *p, u64 lba, u32 count,
                                  void *buf)
{
    u64 offset = lba * BLKDEV_SECTOR;
    u64 total = (u64)count * BLKDEV_SECTOR;
    u8 *out = buf;
    u32 bs = p->block_size;
    u32 max_blocks = (64 * 1024) / bs;

    if (!p->atapi || !bs || !max_blocks)
        return -1;
    while (total) {
        u64 block = offset / bs;
        u32 within = (u32)(offset % bs);

        if (block > 0xffffffffu)
            return -1;
        if (within == 0 && total >= bs) {
            u32 blocks = (u32)(total / bs);
            if (blocks > max_blocks)
                blocks = max_blocks;
            if (ahci_atapi_read10_locked(p, (u32)block, blocks) != 0)
                return -1;
            u32 bytes = blocks * bs;
            memcpy(out, p->data, bytes);
            out += bytes;
            offset += bytes;
            total -= bytes;
        } else {
            if (ahci_atapi_read10_locked(p, (u32)block, 1) != 0)
                return -1;
            u32 take = bs - within;
            if (take > total)
                take = (u32)total;
            memcpy(out, p->data + within, take);
            out += take;
            offset += take;
            total -= take;
        }
    }
    return 0;
}


static int ahci_read(struct blkdev *dev, u64 lba, u32 count, void *buf)
{
    struct ahci_port *p = dev->private;
    u8 *dst = buf;

    if (!p || !p->ready)
        return -1;
    if (p->atapi) {
        u64 flags = spin_lock_irqsave(&ahci_lock);
        int ret = ahci_atapi_read_locked(p, lba, count, buf);

        spin_unlock_irqrestore(&ahci_lock, flags);
        return ret;
    }
    while (count) {
        u32 n = count > 128 ? 128 : count;
        u64 flags;

        /* Keep the controller lock across both the command and the copy out
         * of the shared bounce page; otherwise a concurrent reader on another
         * CPU can overwrite p->data while we copy it. */
        flags = spin_lock_irqsave(&ahci_lock);
        if (ahci_cmd_raw(p, 0x25, n, lba, false) != 0) {
            spin_unlock_irqrestore(&ahci_lock, flags);
            return -1;
        }
        memcpy(dst, p->data, n * BLKDEV_SECTOR);
        spin_unlock_irqrestore(&ahci_lock, flags);
        dst += n * BLKDEV_SECTOR;
        lba += n;
        count -= n;
    }
    return 0;
}

static int ahci_write(struct blkdev *dev, u64 lba, u32 count, const void *buf)
{
    struct ahci_port *p = dev->private;
    const u8 *src = buf;

    if (!p || !p->ready || p->atapi)
        return -1;
    while (count) {
        u32 n = count > 128 ? 128 : count;
        u64 flags;

        flags = spin_lock_irqsave(&ahci_lock);
        memcpy(p->data, src, n * BLKDEV_SECTOR);
        __asm__ volatile("mfence" ::: "memory");
        if (ahci_cmd_raw(p, 0x35, n, lba, true) != 0) {
            spin_unlock_irqrestore(&ahci_lock, flags);
            return -1;
        }
        spin_unlock_irqrestore(&ahci_lock, flags);
        src += n * BLKDEV_SECTOR;
        lba += n;
        count -= n;
    }
    return ahci_cmd(p, 0xea, 0, 0, false) ? 0 : -1;
}

static u64 ahci_capacity(struct blkdev *dev)
{
    return dev->sectors;
}

static int ahci_flush(struct blkdev *dev)
{
    struct ahci_port *p = dev->private;

    if (!p || !p->ready)
        return -1;
    if (p->atapi)
        return 0;
    return ahci_cmd(p, 0xea, 0, 0, false) ? 0 : -1;
}


static const struct blkdev_ops ahci_ops = {
    .read = ahci_read,
    .write = ahci_write,
    .flush = ahci_flush,
    .capacity = ahci_capacity,
};

static const struct blkdev_ops ahci_atapi_ops = {
    .read = ahci_read,
    .capacity = ahci_capacity,
};

static int ahci_port_init(volatile u32 *hba, u32 port)
{
    volatile u32 *regs = (volatile u32 *)((u8 *)hba + PORT_OFF + port * 0x80);
    struct ahci_port *p;
    u16 id[256];
    u64 sectors;
    const char *model;
    char name[16];

    if ((rd(regs, PORT_SSTS) & 0xf) != DET_PRESENT)
        return -1;
    if (ahci_count >= AHCI_MAX_PORT)
        return -1;
    p = &ahci_ports[ahci_count];
    memset(p, 0, sizeof(*p));
    p->port = port;
    p->regs = regs;
    {
        struct page *pg;

        pg = alloc_zeroed_page(MIGRATE_UNMOVABLE);
        p->cmd_list = pg ? page_address(pg) : NULL;
        pg = alloc_zeroed_page(MIGRATE_UNMOVABLE);
        p->fis = pg ? page_address(pg) : NULL;
        pg = alloc_zeroed_page(MIGRATE_UNMOVABLE);
        p->cmd_table = pg ? page_address(pg) : NULL;
        p->data = alloc_pages_va(4);
    }
    if (!p->cmd_list || !p->fis || !p->cmd_table || !p->data)
        return -1;
    memset(p->data, 0, PAGE_SIZE * 16);
    p->cmd_phys = __pa(p->cmd_list);
    p->fis_phys = __pa(p->fis);
    p->tbl_phys = __pa(p->cmd_table);
    p->data_phys = __pa(p->data);
    wr(regs, PORT_CLB, (u32)p->cmd_phys);
    wr(regs, PORT_CLB + 4, (u32)(p->cmd_phys >> 32));
    wr(regs, PORT_FB, (u32)p->fis_phys);
    wr(regs, PORT_FB + 4, (u32)(p->fis_phys >> 32));
    p->ready = true;
    ahci_port_stop(p);
    for (u32 i = 0; i < 100000; i++) {
        u32 sig = rd(regs, PORT_SIG);
        if (sig == AHCI_SIG_SATA || sig == AHCI_SIG_ATAPI)
            break;
        __asm__ volatile("pause");
    }
    if (rd(regs, PORT_SIG) != AHCI_SIG_SATA &&
        rd(regs, PORT_SIG) != AHCI_SIG_ATAPI)
        return -1;
    if (rd(regs, PORT_SIG) == AHCI_SIG_ATAPI) {
        u8 cdb[12];
        u32 last_lba, bs;
        static u32 atapi_letter;

        p->atapi = true;
        if (!ahci_cmd(p, 0xa1, 1, 0, false) || (p->data[1] & 0x1f) != 5) {
            pr_info("ahci: port %u ATAPI identify failed\n", port);
            return -1;
        }
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x25; /* READ CAPACITY(10) */
        u64 flags = spin_lock_irqsave(&ahci_lock);
        int capret = ahci_atapi_raw(p, cdb, 8);
        spin_unlock_irqrestore(&ahci_lock, flags);
        if (capret != 0) {
            pr_info("ahci: port %u ATAPI capacity failed\n", port);
            return -1;
        }
        last_lba = ((u32)p->data[0] << 24) | ((u32)p->data[1] << 16) |
                   ((u32)p->data[2] << 8) | (u32)p->data[3];
        bs = ((u32)p->data[4] << 24) | ((u32)p->data[5] << 16) |
             ((u32)p->data[6] << 8) | (u32)p->data[7];
        if (last_lba == 0xffffffffu || !bs || bs < 512 || bs > 65536 ||
            (bs & (bs - 1))) {
            pr_info("ahci: port %u invalid ATAPI capacity\n", port);
            return -1;
        }
        p->block_size = bs;
        sectors = ((u64)last_lba + 1) * bs / BLKDEV_SECTOR;
        if (!atapi_letter)
            atapi_letter = 1;
        snprintf(name, sizeof(name), "sr%u", atapi_letter - 1);
        atapi_letter++;
        strlcpy(p->dev.name, name, BLKDEV_NAME_LEN);
        p->dev.ops = &ahci_atapi_ops;
        p->dev.sectors = sectors;
        p->dev.private = p;
        ahci_count++;
        blkdev_register(&p->dev);
        pr_info("ahci: port %u %s ATAPI read-only %lu 512-sectors bs=%u\n",
                port, p->dev.name, (unsigned long)sectors, bs);
        return 0;
    }
    if (!ahci_cmd(p, 0xec, 1, 0, false) || p->data[0] == 0)
        return -1;
    memcpy(id, p->data, sizeof(id));
    sectors = (u64)id[100] | ((u64)id[101] << 16) |
              ((u64)id[102] << 32) | ((u64)id[103] << 48);
    if (!sectors)
        sectors = (u64)id[60] | ((u64)id[61] << 16);
    model = (const char *)&id[27];
    (void)model;
    snprintf(name, sizeof(name), "sd%c", 'a' + ahci_count);
    strlcpy(p->dev.name, name, BLKDEV_NAME_LEN);
    p->dev.ops = &ahci_ops;
    p->dev.sectors = sectors;
    p->dev.private = p;
    ahci_count++;
    blkdev_register(&p->dev);
    pr_info("ahci: port %u %s %lu sectors\n", port, p->dev.name,
            (unsigned long)sectors);
    return 0;
}

int ahci_init(void)
{
    struct pci_dev pci;

    if (ahci_ready)
        return 0;
    volatile u32 *hba;
    u64 bar;
    u32 pi;

    if (pci_find_class(AHCI_CLASS, AHCI_SUBCLASS, &pci) != 0)
        return -1;
    if (pci.prog_if != 0x01)
        return -1;
    if (pci_bar_is_io(&pci, 5))
        return -1;
    pci_enable(&pci);
    bar = pci_bar_base(&pci, 5);
    if (!bar || (bar & 0xfffull) || bar + 0x1000 > 0x100000000ull)
        return -1;
    paging_map_mmio(bar, 0x1000);
    hba = (volatile u32 *)__va(bar);
    wr(hba, HBA_GHC, rd(hba, HBA_GHC) | HBA_HR);
    for (u32 i = 0; i < 1000000 && (rd(hba, HBA_GHC) & HBA_HR); i++)
        __asm__ volatile("pause");
    wr(hba, HBA_GHC, rd(hba, HBA_GHC) | HBA_AE);
    pi = rd(hba, HBA_PI);
    pr_info("ahci: controller %04x:%04x pi=%x\n", pci.vendor, pci.device, pi);
    for (u32 port = 0; port < 32 && ahci_count < AHCI_MAX_PORT; port++)
        if (pi & (1u << port))
            ahci_port_init(hba, port);
    ahci_ready = ahci_count != 0;
    return ahci_ready ? 0 : -1;
}
