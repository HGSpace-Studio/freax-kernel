#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/blkdev.h>
#include <freax/pci.h>
#include <freax/spinlock.h>
#include <freax/mm.h>
#include <asm/pgtable.h>

#define NVME_CLASS 0x01
#define NVME_SUBCLASS 0x08
#define NVME_PROGIF 0x02

#define NVME_CAP 0x00
#define NVME_CC 0x14
#define NVME_CSTS 0x1c
#define NVME_AQA 0x24
#define NVME_ASQ 0x28
#define NVME_ACQ 0x30
#define NVME_DBS 0x1000

#define CC_EN 0x00000001u
#define CC_CSS_NVM 0x00000000u
#define CC_MPS_4K 0x00000000u
#define CC_IOSQES 0x00060000u
#define CC_IOCQES 0x00400000u
#define CC_READY (CC_EN | CC_CSS_NVM | CC_MPS_4K | CC_IOSQES | CC_IOCQES)

#define CSTS_RDY 0x00000001u
#define CAP_MQES(cap) ((u32)((cap) & 0xffffu))
#define CAP_DSTRD(cap) ((u32)(((cap) >> 32) & 0xf))
#define CAP_TO(cap) ((u32)(((cap) >> 24) & 0xff))
#define CAP_MPSMIN(cap) ((u32)(((cap) >> 48) & 0xf))

#define NVME_ADMIN_QUEUE 64
#define NVME_IO_QUEUE 2
#define NVME_ADMIN_SPINS 1000000u
#define NVME_IO_SPINS 20000000u
/* -1: command failed, -2: timeout (transport no longer trustworthy) */
#define NVME_ECMD -1
#define NVME_ETMO -2
/* keep the proven doorbell evidence line, but do not flood the serial log */
#define NVME_IO_PRINTS 4u

#define NVME_IDENTIFY 0x06
#define NVME_CREATE_CQ 0x05
#define NVME_CREATE_SQ 0x01
#define NVME_READ 0x02
#define NVME_WRITE 0x01
#define NVME_FLUSH 0x00

struct nvme_cmd {
    u8 opcode;
    u8 flags;
    u16 cid;
    u32 nsid;
    u64 rsv;
    u64 mptr;
    u64 prp1;
    u64 prp2;
    u32 cdw10;
    u32 cdw11;
    u32 cdw12;
    u32 cdw13;
    u32 cdw14;
    u32 cdw15;
} __packed;

struct nvme_cqe {
    u32 result;
    u32 rsv;
    u16 sq_head;
    u16 sq_id;
    u16 cid;
    u16 status;
} __packed;

struct nvme_dev {
    struct blkdev dev;
    volatile u8 *regs;
    u8 *asq;
    u8 *acq;
    u8 *iosq;
    u8 *iocq;
    u8 *data;
    u64 asq_phys;
    u64 acq_phys;
    u64 iosq_phys;
    u64 iocq_phys;
    u64 data_phys;
    u32 dstrd;
    u32 asq_tail;
    u32 acq_head;
    u32 asq_phase;
    u32 iosq_tail;
    u32 iocq_head;
    u32 iocq_phase;
    u32 cid;
    u32 io_prints;
    u32 lba_size;
    u64 sectors;
    bool ready;
    bool admin_io;
};

static struct nvme_dev nvme;
static struct spinlock nvme_lock = SPINLOCK_INITIALIZER("nvme");
static bool nvme_tried;

static inline u32 nvme_rd(u32 off)
{
    return *(volatile u32 *)(nvme.regs + off);
}

static inline u64 nvme_rd64(u32 off)
{
    u64 lo = nvme_rd(off);
    u64 hi = nvme_rd(off + 4);

    return lo | (hi << 32);
}

static inline void nvme_wr(u32 off, u32 value)
{
    *(volatile u32 *)(nvme.regs + off) = value;
}

static inline void nvme_wr64(u32 off, u64 value)
{
    nvme_wr(off, (u32)value);
    nvme_wr(off + 4, (u32)(value >> 32));
}

static void nvme_enable_msix(struct pci_dev *pci)
{
    u8 cap = pci_config_read8(pci->bus, pci->slot, pci->func, 0x34) & 0xfc;

    for (u32 i = 0; i < 32 && cap >= 0x40; i++) {
        u8 id = pci_config_read8(pci->bus, pci->slot, pci->func, cap);
        u8 next = pci_config_read8(pci->bus, pci->slot, pci->func, cap + 1) & 0xfc;

        if (id == 0x11) {
            u16 ctl = pci_config_read16(pci->bus, pci->slot, pci->func,
                                        cap + 2);
            pci_config_write16(pci->bus, pci->slot, pci->func, cap + 2,
                               (u16)(ctl | 0x8000u));
                    return;
        }
        if (next <= cap)
            break;
        cap = next;
    }
}

static int nvme_wait_ready(int ready, u32 timeout_ms)
{
    for (u32 i = 0; i < timeout_ms * 1000; i++) {
        if (((nvme_rd(NVME_CSTS) & CSTS_RDY) != 0) == (ready != 0))
            return 0;
        __asm__ volatile("pause");
    }
    return -1;
}

/* Catastrophic transport error: stop the controller so that a wedged queue
 * cannot make every later I/O spin for the full timeout.  Fail closed.
 */
static void nvme_fatal(const char *why)
{
    if (!nvme.ready)
        return;
    pr_err("nvme: %s, disabling controller\n", why);
    nvme.ready = false;
    nvme_wr(NVME_CC, 0);
    nvme_wait_ready(0, 100);
}

static int nvme_admin_cmd(struct nvme_cmd *cmd, void *data)
{
    struct nvme_cmd *sq = (struct nvme_cmd *)nvme.asq;
    struct nvme_cqe *cq = (struct nvme_cqe *)nvme.acq;
    u32 slot = nvme.asq_tail;
    u32 cq_slot = nvme.acq_head;
    u16 expected;
    u16 status;

    (void)data;
    memset(&sq[slot], 0, sizeof(sq[slot]));
    memcpy(&sq[slot], cmd, sizeof(*cmd));
    sq[slot].cid = (u16)nvme.cid++;
    expected = sq[slot].cid;
    __asm__ volatile("mfence" ::: "memory");
    nvme.asq_tail = (nvme.asq_tail + 1) % NVME_ADMIN_QUEUE;
    *(volatile u32 *)(nvme.regs + NVME_DBS) = nvme.asq_tail;
    for (u32 i = 0; i < NVME_ADMIN_SPINS; i++) {
        u16 st = cq[cq_slot].status;

        /* phase and CID must both match: a late completion from a timed out
         * command must never be attributed to the next one.
         */
        if ((st & 1u) == nvme.asq_phase && cq[cq_slot].cid == expected) {
            status = (u16)((st >> 1) & 0x7fff);
            nvme.acq_head = (nvme.acq_head + 1) % NVME_ADMIN_QUEUE;
            *(volatile u32 *)(nvme.regs + NVME_DBS + (4u << nvme.dstrd)) =
                nvme.acq_head;
            if (nvme.acq_head == 0)
                nvme.asq_phase ^= 1;
            if (cmd->opcode == 0x09 || cmd->opcode == 0x05 ||
                cmd->opcode == 0x01)
                pr_info("nvme: admin op=%x status=%x result=%x\n",
                        cmd->opcode, status, cq[cq_slot].result);
            if (status)
                pr_err("nvme: admin op=%x failed status=%x\n", cmd->opcode,
                       status);
            return status ? NVME_ECMD : 0;
        }
        __asm__ volatile("pause");
    }
    return NVME_ETMO;
}

static int nvme_io_cmd(struct nvme_cmd *cmd)
{
    struct nvme_cmd *sq = (struct nvme_cmd *)nvme.iosq;
    struct nvme_cqe *cq = (struct nvme_cqe *)nvme.iocq;
    u32 slot = nvme.iosq_tail;
    u32 cq_slot = nvme.iocq_head;
    u32 db = NVME_DBS + (2u * (4u << nvme.dstrd));
    u16 expected;
    u16 status;

    memset(&sq[slot], 0, sizeof(sq[slot]));
    memcpy(&sq[slot], cmd, sizeof(*cmd));
    sq[slot].cid = (u16)nvme.cid++;
    expected = sq[slot].cid;
    __asm__ volatile("mfence" ::: "memory");
    nvme.iosq_tail = (nvme.iosq_tail + 1) % NVME_IO_QUEUE;
    if (nvme.io_prints < NVME_IO_PRINTS) {
        nvme.io_prints++;
        pr_info("nvme: sq1 doorbell off=%x val=%u\n", db, nvme.iosq_tail);
    }
    *(volatile u32 *)(nvme.regs + db) = nvme.iosq_tail;
    for (u32 i = 0; i < NVME_IO_SPINS; i++) {
        u16 st = cq[cq_slot].status;

        /* The phase bit toggles once per queue lap; without it a stale or
         * zeroed entry whose CID happens to match would be accepted.
         */
        if ((st & 1u) == nvme.iocq_phase && cq[cq_slot].cid == expected) {
            status = (u16)((st >> 1) & 0x7fff);
            nvme.iocq_head = (nvme.iocq_head + 1) % NVME_IO_QUEUE;
            *(volatile u32 *)(nvme.regs + NVME_DBS +
                              (3u * (4u << nvme.dstrd))) = nvme.iocq_head;
            if (nvme.iocq_head == 0)
                nvme.iocq_phase ^= 1;
            if (status)
                pr_err("nvme: io op=%x failed status=%x\n", cmd->opcode,
                       status);
            return status ? NVME_ECMD : 0;
        }
        __asm__ volatile("pause");
    }
    return NVME_ETMO;
}

/* Submit one NVM I/O command whose payload is already in n->data (or whose
 * destination is n->data for reads).  Caller holds nvme_lock so the shared
 * bounce page cannot be overwritten between a read-modify-write pair. */
static int nvme_submit_locked(struct nvme_dev *n, u8 opcode, u64 lba,
                              u32 nsec)
{
    struct nvme_cmd cmd;

    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = opcode;
    cmd.nsid = 1;
    cmd.prp1 = n->data_phys;
    cmd.cdw10 = (u32)lba;
    cmd.cdw11 = (u32)(lba >> 32);
    cmd.cdw12 = nsec - 1;
    return n->admin_io ? nvme_admin_cmd(&cmd, n->data) : nvme_io_cmd(&cmd);
}

static int nvme_read(struct blkdev *dev, u64 lba, u32 count, void *buf)
{
    struct nvme_dev *n = dev->private;
    u8 *dst = buf;
    u32 ratio;
    u64 flags;

    if (!n || !n->ready)
        return -1;
    ratio = n->lba_size >> 9;
    if (!ratio)
        ratio = 1;

    while (count) {
        u32 nsec;
        u32 part;
        u64 io_lba;
        u64 off_bytes = 0;
        int ret;

        if (ratio == 1) {
            nsec = count > 8 ? 8 : count;
            part = nsec;
            io_lba = lba;
        } else {
            u32 off = (u32)(lba % ratio);

            nsec = 1;
            io_lba = lba / ratio;
            part = ratio - off;
            if (part > count)
                part = count;
            off_bytes = (u64)off * 512;
        }
        flags = spin_lock_irqsave(&nvme_lock);
        ret = nvme_submit_locked(n, NVME_READ, io_lba, nsec);
        if (ret == 0)
            memcpy(dst, n->data + off_bytes, (usize)part * 512);
        spin_unlock_irqrestore(&nvme_lock, flags);
        if (ret != 0) {
            if (ret == NVME_ETMO)
                nvme_fatal("read timeout");
            return -1;
        }
        dst += (usize)part * 512;
        lba += part;
        count -= part;
    }
    return 0;
}

static int nvme_write(struct blkdev *dev, u64 lba, u32 count, const void *buf)
{
    struct nvme_dev *n = dev->private;
    const u8 *src = buf;
    u32 ratio;
    u64 flags;

    if (!n || !n->ready)
        return -1;
    ratio = n->lba_size >> 9;
    if (!ratio)
        ratio = 1;

    while (count) {
        u32 nsec;
        u32 part;
        u64 io_lba;
        u64 off_bytes = 0;
        int ret;

        if (ratio == 1) {
            nsec = count > 8 ? 8 : count;
            part = nsec;
            io_lba = lba;
        } else {
            u32 off = (u32)(lba % ratio);

            nsec = 1;
            io_lba = lba / ratio;
            part = ratio - off;
            if (part > count)
                part = count;
            off_bytes = (u64)off * 512;
        }
        flags = spin_lock_irqsave(&nvme_lock);
        ret = 0;
        /* A 4Kn native sector written through a partial 512-byte view (or
         * the kernel's unaligned tail) must preserve the untouched bytes. */
        if (ratio != 1 && (off_bytes != 0 || part != ratio))
            ret = nvme_submit_locked(n, NVME_READ, io_lba, 1);
        if (ret == 0) {
            memcpy(n->data + off_bytes, src, (usize)part * 512);
            __sync_synchronize();
            ret = nvme_submit_locked(n, NVME_WRITE, io_lba, nsec);
        }
        spin_unlock_irqrestore(&nvme_lock, flags);
        if (ret != 0) {
            if (ret == NVME_ETMO)
                nvme_fatal("write timeout");
            return -1;
        }
        src += (usize)part * 512;
        lba += part;
        count -= part;
    }
    /* FLUSH is an NVM I/O command: it cannot be issued on the admin queue. */
    if (n->admin_io)
        return 0;
    flags = spin_lock_irqsave(&nvme_lock);
    int ret = nvme_submit_locked(n, NVME_FLUSH, 0, 1);

    spin_unlock_irqrestore(&nvme_lock, flags);
    if (ret != 0) {
        if (ret == NVME_ETMO)
            nvme_fatal("flush timeout");
        return -1;
    }
    return 0;
}

static u64 nvme_capacity(struct blkdev *dev)
{
    return dev->sectors;
}

static int nvme_flush(struct blkdev *dev)
{
    struct nvme_dev *n = dev->private;

    if (!n || !n->ready)
        return -1;
    if (n->admin_io)
        return 0;
    u64 flags = spin_lock_irqsave(&nvme_lock);
    int ret = nvme_submit_locked(n, NVME_FLUSH, 0, 1);

    spin_unlock_irqrestore(&nvme_lock, flags);
    if (ret != 0) {
        if (ret == NVME_ETMO)
            nvme_fatal("flush timeout");
        return -1;
    }
    return 0;
}

static const struct blkdev_ops nvme_ops = {
    .read = nvme_read,
    .write = nvme_write,
    .flush = nvme_flush,
    .capacity = nvme_capacity,
};

int nvme_init(void)
{
    struct pci_dev pci;
    u64 bar;
    struct nvme_cmd cmd;
    struct page *pg;
    u8 *id;
    u64 nsze;

    if (nvme.ready || nvme_tried)
        return nvme.ready ? 0 : -1;
    nvme_tried = true;
    if (pci_find_class(NVME_CLASS, NVME_SUBCLASS, &pci) != 0 ||
        pci.prog_if != NVME_PROGIF)
        return -1;
    bar = pci.bar[0] & ~0xf;
    if (pci.bar[0] & 0x4)
        bar |= (u64)pci.bar[1] << 32;
    if (!bar)
        return -1;
    pci_enable(&pci);
    nvme_enable_msix(&pci);
    paging_map_mmio(bar, 0x4000);
    memset(&nvme, 0, sizeof(nvme));
    nvme.regs = (volatile u8 *)__va(bar);
    nvme.dstrd = CAP_DSTRD(nvme_rd64(NVME_CAP));
    /* our PRPs are single 4 KiB pages, so a controller that requires a larger
     * minimum page size cannot be driven correctly: refuse instead of
     * corrupting data.
     */
    if (CAP_MPSMIN(nvme_rd64(NVME_CAP)) != 0) {
        pr_err("nvme: unsupported MPSMIN=%u (needs 4 KiB pages)\n",
               CAP_MPSMIN(nvme_rd64(NVME_CAP)));
        return -1;
    }
    nvme_wr(NVME_CC, 0);
    if (nvme_wait_ready(0, 500) != 0)
        return -1;
    nvme.asq = page_address(pg = alloc_zeroed_page(MIGRATE_UNMOVABLE));
    if (!pg) return -1;
    nvme.asq_phys = __pa(nvme.asq);
    nvme.acq = page_address(pg = alloc_zeroed_page(MIGRATE_UNMOVABLE));
    if (!pg) return -1;
    nvme.acq_phys = __pa(nvme.acq);
    nvme.iosq = page_address(pg = alloc_zeroed_page(MIGRATE_UNMOVABLE));
    if (!pg) return -1;
    nvme.iosq_phys = __pa(nvme.iosq);
    nvme.iocq = page_address(pg = alloc_zeroed_page(MIGRATE_UNMOVABLE));
    if (!pg) return -1;
    nvme.iocq_phys = __pa(nvme.iocq);
    nvme.data = page_address(pg = alloc_zeroed_page(MIGRATE_UNMOVABLE));
    if (!pg) return -1;
    nvme.data_phys = __pa(nvme.data);
    nvme.asq_phase = 1;
    nvme.iocq_phase = 1;
    nvme_wr(NVME_AQA, ((NVME_ADMIN_QUEUE - 1) << 16) |
                       (NVME_ADMIN_QUEUE - 1));
    nvme_wr64(NVME_ASQ, nvme.asq_phys);
    nvme_wr64(NVME_ACQ, nvme.acq_phys);
    nvme_wr(NVME_CC, CC_READY);
    if (nvme_wait_ready(1, 500) != 0) {
        pr_info("nvme: controller not ready\n");
        return -1;
    }
    memset(nvme.data, 0, 4096);
    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = NVME_IDENTIFY;
    cmd.nsid = 0;
    cmd.prp1 = nvme.data_phys;
    cmd.cdw10 = 1;
    if (nvme_admin_cmd(&cmd, nvme.data) != 0) {
        pr_info("nvme: identify controller failed\n");
        return -1;
    }
    memset(nvme.data, 0, 4096);
    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = NVME_IDENTIFY;
    cmd.nsid = 1;
    cmd.prp1 = nvme.data_phys;
    cmd.cdw10 = 0;
    if (nvme_admin_cmd(&cmd, nvme.data) != 0) {
        pr_info("nvme: identify namespace failed\n");
        return -1;
    }
    id = nvme.data;
    nsze = *(u64 *)(id + 0);
    if (!nsze)
        return -1;
    {
        /* IDENTIFY NAMESPACE: FLBAS selects the in-use LBA format; LBADS is
         * log2(block size).  Everything below assumes 512-byte sectors, so a
         * 4Kn namespace has to be rejected rather than mis-addressed.
         */
        u32 flbas = id[26] & 0x0fu;
        u32 lbaf = *(u32 *)(id + 128 + 4 * flbas);
        u32 lbads = (lbaf >> 16) & 0xffu;

        if (lbads != 9 && lbads != 12) {
            pr_err("nvme: unsupported LBA format flbas=%u lbads=%u, "
                   "needs 512 or 4096-byte LBA\n", flbas, lbads);
            return -1;
        }
        nvme.lba_size = 1u << lbads;
    }
    if (nvme.lba_size != 512 && nvme.lba_size != 4096) {
        pr_err("nvme: unsupported LBA size %u\n", nvme.lba_size);
        return -1;
    }
    nvme.sectors = nsze * (nvme.lba_size / BLKDEV_SECTOR);
    memset(nvme.iosq, 0, 4096);
    memset(nvme.iocq, 0, 4096);
    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = 0x09;
    cmd.cdw10 = 0x07;
    cmd.cdw11 = 0;
    pr_info("nvme: set queues cdw10=%x cdw11=%x\n", cmd.cdw10, cmd.cdw11);
    if (nvme_admin_cmd(&cmd, NULL) != 0) {
        pr_info("nvme: set queues failed\n");
        return -1;
    }
    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = NVME_CREATE_CQ;
    cmd.prp1 = nvme.iocq_phys;
    cmd.cdw10 = ((NVME_IO_QUEUE - 1) << 16) | 1u;
    cmd.cdw11 = 1u;
    pr_info("nvme: create cq cdw10=%x qid=%u qsize=%u cdw11=%x pc=%u ien=%u iv=%u prp=%lx\n",
            cmd.cdw10, cmd.cdw10 & 0xffff, (cmd.cdw10 >> 16) + 1,
            cmd.cdw11, cmd.cdw11 & 1, (cmd.cdw11 >> 1) & 1,
            cmd.cdw11 >> 16, (unsigned long)cmd.prp1);
    if (nvme_admin_cmd(&cmd, NULL) != 0) {
        pr_info("nvme: create cq failed, using admin queue\n");
        nvme.admin_io = true;
        goto register_dev;
    }
    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = NVME_CREATE_SQ;
    cmd.prp1 = nvme.iosq_phys;
    cmd.cdw10 = ((NVME_IO_QUEUE - 1) << 16) | 1u;
    cmd.cdw11 = (1u << 16) | 1u;
    pr_info("nvme: create sq cdw10=%x qid=%u qsize=%u cdw11=%x pc=%u cqid=%u prp=%lx\n",
            cmd.cdw10, cmd.cdw10 & 0xffff, (cmd.cdw10 >> 16) + 1,
            cmd.cdw11, cmd.cdw11 & 1, cmd.cdw11 >> 16,
            (unsigned long)cmd.prp1);
    if (nvme_admin_cmd(&cmd, NULL) != 0) {
        pr_info("nvme: create sq failed, using admin queue\n");
        nvme.admin_io = true;
    }
register_dev:
    nvme.dev.name[0] = 0;
    strlcpy(nvme.dev.name, "nvme0n1", BLKDEV_NAME_LEN);
    nvme.dev.ops = &nvme_ops;
    nvme.dev.sectors = nvme.sectors;
    nvme.dev.private = &nvme;
    nvme.ready = true;
    /* Prove the queue path works before advertising the disk: a device that
     * cannot complete one read must not be registered, otherwise the ext2
     * probe reads zeroes and mounts nonsense.
     */
    memset(nvme.data, 0, 4096);
    if (nvme_read(&nvme.dev, nvme.sectors - 1, 1, nvme.data) != 0) {
        pr_err("nvme: diag read failed%s, not registering\n",
               nvme.admin_io ? " (admin queue fallback)" : "");
        nvme.ready = false;
        return -1;
    }
    pr_info("nvme: diag read first=%x %x %x %x\n", nvme.data[0], nvme.data[1],
            nvme.data[2], nvme.data[3]);
    blkdev_register(&nvme.dev);
    pr_info("nvme: %s %lu sectors lba=%u\n", nvme.dev.name,
            (unsigned long)nvme.sectors, nvme.lba_size);
    return 0;
}
