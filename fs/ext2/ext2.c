#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/mm.h>
#include <freax/blkdev.h>
#include <freax/vfs.h>
#include <freax/errno.h>
#include <freax/time.h>
#include <freax/spinlock.h>

#define EXT2_MAGIC        0xEF53
#define EXT2_ROOT_INO     2
#define EXT2_SB_OFFSET    1024
#define EXT2_NAME_MAX     255
#define EXT2_INLINE_BLOCKS 12

struct ext2_super {
    u32 inodes_count;
    u32 blocks_count;
    u32 r_blocks_count;
    u32 free_blocks;
    u32 free_inodes;
    u32 first_data_block;
    u32 log_block_size;
    u32 log_frag_size;
    u32 blocks_per_group;
    u32 frags_per_group;
    u32 inodes_per_group;
    u32 mtime;
    u32 wtime;
    u16 mnt_count;
    u16 max_mnt_count;
    u16 magic;
    u16 state;
    u16 errors;
    u16 minor_rev;
    u32 lastcheck;
    u32 checkinterval;
    u32 creator_os;
    u32 rev_level;
    u16 def_resuid;
    u16 def_resgid;
    u32 first_ino;
    u16 inode_size;
    u16 block_group_nr;
    u32 feature_compat;
    u32 feature_incompat;
    u32 feature_ro_compat;
    u8  uuid[16];
    char volume_name[16];
    u8  last_mounted[64];
    u32 algo_bitmap;
    u8  prealloc_blocks;
    u8  prealloc_dir_blocks;
    u16 reserved_gdt_blocks;
    u8  journal_uuid[16];
    u32 journal_inum;
    u32 journal_dev;
    u32 last_orphan;
    u32 hash_seed[4];
    u8  def_hash_version;
    u8  jnl_backup_type;
    u16 desc_size;
} __packed;

struct ext2_group_desc {
    u32 block_bitmap;
    u32 inode_bitmap;
    u32 inode_table;
    u16 free_blocks_count;
    u16 free_inodes_count;
    u16 used_dirs_count;
    u16 pad;
    u8  reserved[12];
} __packed;

struct ext2_inode {
    u16 mode;
    u16 uid;
    u32 size;
    u32 atime;
    u32 ctime;
    u32 mtime;
    u32 dtime;
    u16 gid;
    u16 links_count;
    u32 blocks;
    u32 flags;
    u32 os1;
    u32 block[15];
    u32 generation;
    u32 file_acl;
    u32 dir_acl;
    u32 faddr;
    u8  os2[12];
} __packed;

_Static_assert(sizeof(struct ext2_inode) == 128, "ext2 inode must be 128 bytes");
_Static_assert(sizeof(struct ext2_group_desc) == 32, "ext2 group desc must be 32 bytes");

struct ext2_dirent {
    u32 inode;
    u16 rec_len;
    u8  name_len;
    u8  file_type;
    char name[];
} __packed;

u32 ext2_recount_blocks(const void *inode_ptr);

#define EXT2_MAX_FS 4

#define EXT4_EXTENTS_FL 0x00080000u

struct ext2_fs;

static int block_for_index(struct ext2_fs *fs, struct ext2_inode *node, u32 index,
                           u32 *out);
static int block_for_index_io(struct ext2_fs *fs, struct ext2_inode *node,
                              u32 index, u32 *out, bool *ioerr);
static int ext4_extent_block(struct ext2_fs *fs, struct ext2_inode *node, u32 index,
                             u32 *out, bool *ioerr);
static int gd_write(struct ext2_fs *fs, u32 group,
                    const struct ext2_group_desc *gd);
static int gd_read(struct ext2_fs *fs, u32 group, struct ext2_group_desc *gd);
static int read_block(struct ext2_fs *fs, u32 block, void *buf);
static int write_block(struct ext2_fs *fs, u32 block, const void *buf);
static int sb_write(struct ext2_fs *fs);
static int alloc_inode(struct ext2_fs *fs, u32 *out);
static int alloc_block(struct ext2_fs *fs, u32 *out);
static int alloc_blocks(struct ext2_fs *fs, u32 *count, u32 *out);
static int dir_add_entry(struct ext2_fs *fs, u32 dir_ino, const char *name,
                         u32 ino, u8 type);
static u32 count_indirect(struct ext2_fs *fs, u32 block, u32 depth);
static u32 recount_blocks(struct ext2_fs *fs, const struct ext2_inode *node);

struct ext2_fs {
    struct ext2_super sb;
    u32 block_size;
    u32 inode_size;
    u32 id;
    u32 gd_size;
    bool read_only;
    struct blkdev *dev;
    u64 base_lba;
    bool used;
    char mount[FS_PATH_MAX];
    struct vfs_ops ops;
};

static struct ext2_fs ext2_fs_tab[EXT2_MAX_FS];
static u32 ext2_fs_count;
/* All ext2 namespace/block mutations share allocator bitmaps, group
 * descriptors and the superblock.  Serialize them across CPUs so concurrent
 * writers cannot allocate the same block or clobber each other's metadata. */
static struct spinlock ext2_mutate_lock = SPINLOCK_INITIALIZER("ext2-mut");

static struct ext2_fs *ext2_of(const struct vfs_node *node)
{
    return node ? (struct ext2_fs *)node->priv : NULL;
}

static struct ext2_fs *ext2_first(void)
{
    for (u32 i = 0; i < ext2_fs_count; i++)
        if (ext2_fs_tab[i].used)
            return &ext2_fs_tab[i];
    return NULL;
}

static int sb_probe(struct blkdev *dev, u64 base_lba, struct ext2_super *out)
{
    u8 buf[1024];

    if (blkdev_read(dev, base_lba + EXT2_SB_OFFSET / BLKDEV_SECTOR, 2, buf) != 0)
        return -1;
    memcpy(out, buf, sizeof(*out));
    if (out->magic != EXT2_MAGIC)
        return -1;
    if (out->log_block_size > 4 || out->inode_size == 0)
        return -1;
    if (out->feature_incompat & ~(0x2u | 0x40u | 0x80u | 0x200u | 0x2000u))
        return -1;
    if (out->feature_ro_compat &
        ~(0x1u | 0x2u | 0x8u | 0x20u | 0x40u | 0x100u | 0x400u | 0x1000u))
        return -1;
    return 0;
}

static u64 block_key(struct ext2_fs *fs, u32 block)
{
    return 0xE200000000000000ull | ((u64)fs->id << 32) | block;
}

static int sb_write(struct ext2_fs *fs);
static int alloc_inode(struct ext2_fs *fs, u32 *out);
static int alloc_block(struct ext2_fs *fs, u32 *out);
static int alloc_blocks(struct ext2_fs *fs, u32 *count, u32 *out);

static int read_block(struct ext2_fs *fs, u32 block, void *buf)
{
    u32 per = fs->block_size / BLKDEV_SECTOR;
    struct page *page;
    usize copy;

    if (fs->block_size > PAGE_SIZE)
        return blkdev_read(fs->dev, fs->base_lba + (u64)block * per, per, buf);
    page = page_cache_lookup(block_key(fs, block));
    if (!page) {
        page = alloc_page(MIGRATE_UNMOVABLE);
        if (!page)
            return -1;
        if (blkdev_read(fs->dev, fs->base_lba + (u64)block * per, per,
                        page_address(page)) != 0) {
            put_page(page);
            return -1;
        }
        page_cache_insert(block_key(fs, block), page);
    }
    copy = fs->block_size;
    memcpy(buf, page_address(page), copy);
    put_page(page);
    return 0;
}

static int read_inode(struct ext2_fs *fs, u32 ino, struct ext2_inode *out)
{
    struct ext2_group_desc gd;
    u32 group = (ino - 1) / fs->sb.inodes_per_group;
    u32 index = (ino - 1) % fs->sb.inodes_per_group;
    u32 gd_block = fs->sb.first_data_block + 1 + (group * fs->gd_size) /
                   fs->block_size;
    u32 gd_off = (group * fs->gd_size) % fs->block_size;
    u8 *blk;
    struct ext2_inode *table;

    blk = kmalloc(fs->block_size);
    if (!blk)
        return -1;
    if (read_block(fs, gd_block, blk) != 0) {
        kfree(blk);
        return -1;
    }
    memcpy(&gd, blk + gd_off, sizeof(gd));
    kfree(blk);
    if (gd.inode_table == 0)
        return -1;
    blk = kmalloc(fs->block_size);
    if (!blk)
        return -1;
    u32 off = index * fs->inode_size;
    u32 block = gd.inode_table + off / fs->block_size;

    if (read_block(fs, block, blk) != 0) {
        kfree(blk);
        return -1;
    }
    table = (struct ext2_inode *)blk;
    memcpy(out, (u8 *)table + (off % fs->block_size), sizeof(*out));
    kfree(blk);
    return 0;
}

static int ext2_readdir_ex(struct ext2_fs *fs, u32 ino, u32 index, char *name,
                          u32 *type, u32 *out_ino)
{
    struct ext2_inode node;
    u8 *blk;
    u32 seen = 0;

    if (!fs->dev || read_inode(fs, ino, &node) != 0)
        return -1;
    if ((node.mode & 0xF000) != 0x4000)
        return -1;
    blk = kmalloc(fs->block_size);
    if (!blk)
        return -1;
    for (u32 b = 0; b < 1024; b++) {
        u32 off = 0;
        u32 block = 0;

        if ((u64)b * fs->block_size >= node.size)
            break;
        if (node.flags & EXT4_EXTENTS_FL) {
            if (ext4_extent_block(fs, &node, b, &block, NULL) != 0)
                break;
        } else if (block_for_index(fs, &node, b, &block) != 0) {
            break;
        }
        if (!block || read_block(fs, block, blk) != 0)
            break;
        while (off + sizeof(struct ext2_dirent) <= fs->block_size) {
            struct ext2_dirent *de = (struct ext2_dirent *)(blk + off);

            if (de->rec_len < sizeof(struct ext2_dirent) ||
                off + de->rec_len > fs->block_size)
                break;
            if (de->inode && de->name_len) {
                if (seen == index) {
                    u32 n = de->name_len;

                    memcpy(name, de->name, n);
                    name[n] = 0;
                    if (type)
                        *type = de->file_type;
                    if (out_ino)
                        *out_ino = de->inode;
                    kfree(blk);
                    return 0;
                }
                seen++;
            }
            off += de->rec_len;
        }
    }
    kfree(blk);
    return -1;
}

static const struct vfs_ops ext2_vfs_ops;
static int ext2_write_data(struct ext2_fs *fs, u32 ino, const void *buf, usize len,
                           usize pos);
static int ext2_create(struct ext2_fs *fs, u32 dir_ino, const char *name,
                       u32 *out_ino, u8 type);

static int ext2_attach(struct blkdev *dev, u64 base_lba, const char *mountpoint)
{
    struct ext2_fs *fs;
    struct vfs_node root;

    if (ext2_fs_count >= EXT2_MAX_FS || !dev || !mountpoint)
        return -1;
    fs = &ext2_fs_tab[ext2_fs_count];
    memset(fs, 0, sizeof(*fs));
    if (sb_probe(dev, base_lba, &fs->sb) != 0)
        return -1;
    /* Modern journaled ext4 uses the full journaled/write/xattr driver. */
    if ((fs->sb.feature_compat & 0x4u) &&
        ((fs->sb.feature_incompat & (0x40u | 0x80u)) ||
         (fs->sb.feature_ro_compat & 0x400u))) {
        if (ext4_mount_dev_at(dev->name, base_lba, mountpoint) == 0)
            return 0;
    }
    fs->dev = dev;
    fs->base_lba = base_lba;
    fs->block_size = 1024u << fs->sb.log_block_size;
    fs->inode_size = fs->sb.inode_size;
    fs->gd_size = 32;
    if (fs->sb.feature_incompat & 0x80u) {
        u32 desc = fs->sb.desc_size;

        if (desc < 64 || desc > fs->block_size)
            return -1;
        fs->gd_size = desc;
    }
    fs->read_only = (fs->sb.feature_incompat & (0x80u | 0x2000u)) ||
                    (fs->sb.feature_ro_compat &
                     (0x100u | 0x400u | 0x1000u)) ||
                    (fs->sb.feature_incompat & 0x40u);
    fs->id = ext2_fs_count;
    fs->used = true;
    fs->ops = ext2_vfs_ops;
    memset(&root, 0, sizeof(root));
    root.type = VFS_DIR;
    root.mode = 0755;
    root.ino = EXT2_ROOT_INO;
    root.dev = (u64)fs->id + 1;
    root.priv = fs;
    strlcpy(root.path, mountpoint, sizeof(root.path));
    if (vfs_mount_add(mountpoint, &fs->ops, &root) != 0) {
        fs->used = false;
        return -1;
    }
    strlcpy(fs->mount, mountpoint, sizeof(fs->mount));
    ext2_fs_count++;
    pr_info("ext2: mounted %s at %s base=%lu blocks=%u inodes=%u bs=%u\n", dev->name,
            mountpoint, (unsigned long)base_lba, fs->sb.blocks_count,
            fs->sb.inodes_count, fs->block_size);
    return 0;
}

static u32 ext2_le32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static u64 ext2_le64(const u8 *p)
{
    return (u64)ext2_le32(p) | ((u64)ext2_le32(p + 4) << 32);
}

static void base_add(u64 *bases, u32 *count, u32 max, u64 base)
{
    if (!base || *count >= max)
        return;
    for (u32 i = 0; i < *count; i++)
        if (bases[i] == base)
            return;
    bases[(*count)++] = base;
}

static u32 ext2_partition_bases(struct blkdev *dev, u64 *bases, u32 max)
{
    u8 sec[512];
    u32 found = 0;

    if (blkdev_read(dev, 0, 1, sec) == 0 && sec[510] == 0x55 && sec[511] == 0xAA) {
        for (u32 i = 0; i < 4; i++) {
            const u8 *ent = sec + 446 + i * 16;
            u8 type = ent[4];

            if (!type || type == 0xEE)
                continue;
            base_add(bases, &found, max, ext2_le32(ent + 8));
        }
    }
    if (blkdev_read(dev, 1, 1, sec) != 0 || memcmp(sec, "EFI PART", 8) != 0)
        return found;
    {
        u64 table = ext2_le64(sec + 72);
        u32 entries = ext2_le32(sec + 80);
        u32 size = ext2_le32(sec + 84);

        if (!table || size < 128 || size > 512)
            return found;
        if (entries > 32)
            entries = 32;
        for (u32 i = 0; i < entries && found < max; i++) {
            u32 sector = (u32)(table + (i * size) / BLKDEV_SECTOR);
            u32 offset = (i * size) % BLKDEV_SECTOR;
            u64 first;
            bool used = false;

            if (blkdev_read(dev, sector, 1, sec) != 0)
                break;
            for (u32 b = 0; b < 16; b++)
                if (sec[offset + b]) {
                    used = true;
                    break;
                }
            if (!used)
                continue;
            first = ext2_le64(sec + offset + 32);
            base_add(bases, &found, max, first);
        }
    }
    return found;
}

int ext2_mount_home(void)
{
    struct blkdev *dev;
    u32 i;

    for (i = 0; i < ext2_fs_count; i++) {
        if (ext2_fs_tab[i].dev && !strcmp(ext2_fs_tab[i].mount, "/home"))
            return 0;
    }
    for (dev = blkdev_first(); dev; dev = blkdev_next(dev)) {
        u64 bases[8];
        u32 nbases = ext2_partition_bases(dev, bases, ARRAY_SIZE(bases));

        for (i = 0; i < nbases; i++) {
            struct ext2_super sb;

            if (sb_probe(dev, bases[i], &sb) == 0 &&
                !memcmp(sb.volume_name, "FREAXHOME", 9)) {
                if (ext2_attach(dev, bases[i], "/home") == 0) {
                    pr_info("ext2: mounted FREAXHOME at /home after hotplug\n");
                    return 0;
                }
            }
        }
    }
    return -1;
}

int ext2_mount_scan(void)
{
    struct blkdev *dev;
    u32 mounted = 0;
    bool home = false;

    for (dev = blkdev_first(); dev; dev = blkdev_next(dev)) {
        u64 bases[8];
        u32 nbases;
        char path[16];

        if (mounted == 0)
            strlcpy(path, "/mnt", sizeof(path));
        else
            snprintf(path, sizeof(path), "/mnt%u", mounted + 1);
        nbases = ext2_partition_bases(dev, bases, ARRAY_SIZE(bases));
        if (ext2_attach(dev, 0, path) == 0) {
            mounted++;
            continue;
        }
        if (ext4_mount_dev_at(dev->name, 0, path) == 0) {
            mounted++;
            continue;
        }
        for (u32 i = 0; i < nbases; i++) {
            struct ext2_super sb;

            if (!home && sb_probe(dev, bases[i], &sb) == 0 &&
                !memcmp(sb.volume_name, "FREAXHOME", 9)) {
                if (ext2_attach(dev, bases[i], "/home") == 0) {
                    home = true;
                    continue;
                }
            }
            if (ext2_attach(dev, bases[i], path) == 0) {
                mounted++;
                break;
            }
            if (ext4_mount_dev_at(dev->name, bases[i], path) == 0) {
                mounted++;
                break;
            }
        }
    }
    return home || mounted ? 0 : -1;
}

int ext2_mount_dev(const char *name, const char *mountpoint)
{
    struct blkdev *dev;

    if (!name || !mountpoint)
        return -EINVAL;
    for (dev = blkdev_first(); dev; dev = blkdev_next(dev))
        if (!strcmp(dev->name, name)) {
            if (ext2_attach(dev, 0, mountpoint) == 0)
                return 0;
            return ext4_mount_dev_at(dev->name, 0, mountpoint);
        }
    return -ENODEV;
}

int ext2_umount_dev(struct blkdev *dev)
{
    for (u32 i = 0; i < ext2_fs_count; i++) {
        struct ext2_fs *fs = &ext2_fs_tab[i];

        if (!fs->used || fs->dev != dev)
            continue;
        if (vfs_mount_remove(fs->mount) != 0)
            return -EBUSY;
        page_cache_drop_id(fs->id);
        pr_info("ext2: unmounted %s %s\n", dev->name, fs->mount);
        fs->used = false;
        return 0;
    }
    return -ENOENT;
}

int ext2_umount(const char *mountpoint)
{
    struct ext2_fs *fs;

    for (u32 i = 0; i < ext2_fs_count; i++) {
        fs = &ext2_fs_tab[i];
        if (!fs->used || strcmp(fs->mount, mountpoint))
            continue;
        if (vfs_mount_remove(mountpoint) != 0)
            return -EBUSY;
        page_cache_drop_id(fs->id);
        fs->used = false;
        return 0;
    }
    return -ENOENT;
}

int ext2_read_root(void)
{
    char name[EXT2_NAME_MAX + 1];
    u32 type;
    u32 shown = 0;
    struct ext2_fs *fs = ext2_first();

    if (!fs || !fs->dev)
        return -1;
    for (u32 i = 0; i < 64; i++) {
        if (ext2_readdir_ex(fs, EXT2_ROOT_INO, i, name, &type, NULL) != 0)
            break;
        if (name[0] == '.')
            continue;
        pr_info("ext2: /%s\n", name);
        shown++;
    }
    {
        u64 hits = 0, misses = 0;
        u32 entries = 0;

        page_cache_stats(&hits, &misses, &entries);
        pr_info("ext2: root entries=%u pcache hits=%lu misses=%lu entries=%u\n",
                shown, hits, misses, entries);
    }
    return (int)shown;
}

static int block_for_index_io(struct ext2_fs *fs, struct ext2_inode *node,
                              u32 index, u32 *out, bool *ioerr)
{
    u32 per = fs->block_size / 4;
    u32 level = 12;
    u32 span = per;
    u32 iblock;
    u8 *blk;

    if (ioerr)
        *ioerr = false;
    if (index < EXT2_INLINE_BLOCKS) {
        *out = node->block[index];
        return node->block[index] ? 0 : -1;
    }
    index -= EXT2_INLINE_BLOCKS;
    /* Choose the indirect level (12 = single, 13 = double, 14 = triple).
     * The old code treated the double-indirect block as a flat map, so every
     * file beyond 12+per blocks (268 KiB with 1 KiB blocks) read indirect
     * block contents instead of data.
     */
    while (index >= span) {
        index -= span;
        level++;
        if (level > 14)
            return -1;
        span *= per;
    }
    iblock = node->block[level];
    if (!iblock)
        return -1;
    blk = kmalloc(fs->block_size);
    if (!blk) {
        if (ioerr)
            *ioerr = true;
        return -1;
    }
    for (u32 depth = level - 11; depth > 1; depth--) {
        u32 stride = 1;

        for (u32 i = 0; i + 1 < depth; i++)
            stride *= per;
        if (read_block(fs, iblock, blk) != 0) {
            if (ioerr)
                *ioerr = true;
            kfree(blk);
            return -1;
        }
        iblock = ((u32 *)blk)[index / stride];
        if (!iblock) {
            kfree(blk);
            return -1;
        }
        index %= stride;
    }
    if (read_block(fs, iblock, blk) != 0) {
        if (ioerr)
            *ioerr = true;
        kfree(blk);
        return -1;
    }
    *out = ((u32 *)blk)[index];
    kfree(blk);
    return *out ? 0 : -1;
}

static int block_for_index(struct ext2_fs *fs, struct ext2_inode *node, u32 index,
                           u32 *out)
{
    return block_for_index_io(fs, node, index, out, NULL);
}

#define EXT4_EXTENT_MAGIC 0xF30Au

struct ext4_extent_header {
    u16 magic;
    u16 entries;
    u16 max;
    u16 depth;
    u32 generation;
} __packed;

struct ext4_extent {
    u32 block;
    u16 len;
    u16 start_hi;
    u32 start_lo;
} __packed;

struct ext4_extent_idx {
    u32 block;
    u32 leaf_lo;
    u16 leaf_hi;
    u16 unused;
} __packed;

static int ext4_extent_block(struct ext2_fs *fs, struct ext2_inode *node, u32 index,
                             u32 *out, bool *ioerr)
{
    u8 *buf = kmalloc(fs->block_size);

    if (ioerr)
        *ioerr = false;
    if (!buf)
        return -1;
    memcpy(buf, node->block, 60);
    for (u32 depth = 0; depth < 6; depth++) {
        struct ext4_extent_header *hdr = (void *)buf;
        u32 entries;

        if (hdr->magic != EXT4_EXTENT_MAGIC || hdr->depth > 5)
            goto fail;
        entries = hdr->entries;
        if (entries > hdr->max || 12u + entries * 12u > fs->block_size)
            goto fail;
        if (hdr->depth == 0) {
            struct ext4_extent *ext = (void *)(buf + 12);

            for (u32 i = 0; i < entries; i++) {
                u32 len = ext[i].len & 0x7fffu;

                if (!len || index < ext[i].block)
                    continue;
                if (index < ext[i].block + len) {
                    u64 start = ((u64)ext[i].start_hi << 32) | ext[i].start_lo;

                    if (!start || start + (index - ext[i].block) >=
                        fs->sb.blocks_count)
                        goto fail;
                    *out = (u32)(start + (index - ext[i].block));
                    kfree(buf);
                    return 0;
                }
            }
            goto fail;
        }
        {
            struct ext4_extent_idx *idx = (void *)(buf + 12);
            u64 child = 0;
            u32 chosen = 0;

            for (u32 i = 0; i < entries; i++) {
                if (idx[i].block > index)
                    break;
                chosen = i;
            }
            if (!entries)
                goto fail;
            child = ((u64)idx[chosen].leaf_hi << 32) | idx[chosen].leaf_lo;
            if (!child || child >= fs->sb.blocks_count)
                goto fail;
            if (read_block(fs, (u32)child, buf) != 0) {
                if (ioerr)
                    *ioerr = true;
                goto fail;
            }
        }
    }
fail:
    kfree(buf);
    return -1;
}

static int ext2_read_inode_data(struct ext2_fs *fs, u32 ino, void *buf, usize len,
                               usize pos)
{
    struct ext2_inode node;
    u8 *blk;
    usize done = 0;

    if (!fs->dev || read_inode(fs, ino, &node) != 0)
        return -1;
    if ((node.mode & 0xF000) == 0x4000)
        return -1;
    if (pos >= node.size)
        return 0;
    if (pos + len > node.size)
        len = node.size - pos;
    blk = kmalloc(fs->block_size);
    if (!blk)
        return -1;
    while (done < len) {
        usize off = (pos + done) % fs->block_size;
        usize n = fs->block_size - off;
        u32 block;

        if (n > len - done)
            n = len - done;
        if (!(node.flags & EXT4_EXTENTS_FL) && off == 0 &&
            len - done >= fs->block_size) {
            u32 bs = fs->block_size;
            u32 per = bs / BLKDEV_SECTOR;
            u32 idx = (u32)((pos + done) / bs);
            u32 maxrun = (u32)((len - done) / bs);
            u32 block = 0;
            bool ioerr = false;

            if (maxrun > 128)
                maxrun = 128;
            if (block_for_index_io(fs, &node, idx, &block, &ioerr) != 0) {
                if (ioerr) {
                    kfree(blk);
                    return -1;
                }
            } else if (block) {
                u32 run = 1;

                while (run < maxrun) {
                    u32 b2 = 0;
                    bool e2 = false;

                    if (block_for_index_io(fs, &node, idx + run, &b2, &e2) != 0 ||
                        b2 != block + run)
                        break;
                    run++;
                }
                if (run >= 2) {
                    if (blkdev_read(fs->dev,
                                    fs->base_lba + (u64)block * per,
                                    run * per, (u8 *)buf + done) != 0) {
                        kfree(blk);
                        return -1;
                    }
                    done += (usize)run * bs;
                    continue;
                }
            }
        }
        if (node.flags & EXT4_EXTENTS_FL) {
            bool ioerr = false;

            if (ext4_extent_block(fs, &node, (u32)((pos + done) / fs->block_size),
                                  &block, &ioerr) != 0) {
                if (ioerr) {
                    kfree(blk);
                    return -1;
                }
                memset((u8 *)buf + done, 0, n);
                done += n;
                continue;
            }
        } else {
            bool ioerr = false;

            if (block_for_index_io(fs, &node,
                                   (u32)((pos + done) / fs->block_size),
                                   &block, &ioerr) != 0 || block == 0) {
                if (ioerr) {
                    kfree(blk);
                    return -1;
                }
                memset((u8 *)buf + done, 0, n);
                done += n;
                continue;
            }
        }
        if (read_block(fs, block, blk) != 0) {
            kfree(blk);
            return -1;
        }
        memcpy((u8 *)buf + done, blk + off, n);
        done += n;
    }
    kfree(blk);
    return (int)done;
}

static int ext2_readdir_entry(struct ext2_fs *fs, u32 dir_ino, u32 index, char *name,
                             u32 *type, u32 *ino)
{
    return ext2_readdir_ex(fs, dir_ino, index, name, type, ino);
}

static int ext2_lookup(struct ext2_fs *fs, u32 dir_ino, const char *name,
                      u32 *out_ino, u32 *out_type)
{
    char ent[EXT2_NAME_MAX + 1];
    u32 type;

    for (u32 i = 0; i < 256; i++) {
        u32 ino = 0;

        if (ext2_readdir_ex(fs, dir_ino, i, ent, &type, &ino) != 0)
            return -1;
        if (strcmp(ent, name) == 0) {
            *out_ino = ino;
            if (out_type)
                *out_type = type;
            return 0;
        }
    }
    return -1;
}

static int ext2_inode_type(struct ext2_fs *fs, u32 ino, u32 *type, u64 *size)
{
    struct ext2_inode node;

    if (read_inode(fs, ino, &node) != 0)
        return -1;
    if ((node.mode & 0xF000) == 0x4000)
        *type = 2;
    else if ((node.mode & 0xF000) == 0xA000)
        *type = 7;
    else
        *type = 1;
    *size = node.size;
    return 0;
}

static int ext2_vfs_lookup(const struct vfs_node *dir, const char *name,
                           struct vfs_node *out)
{
    struct ext2_fs *fs = ext2_of(dir);
    u32 ino = 0;
    u32 type = 0;

    if (!dir || !name || !out)
        return -1;
    if (ext2_lookup(fs, dir->ino, name, &ino, &type) != 0)
        return -1;
    memset(out, 0, sizeof(*out));
    out->ino = ino;
    out->dev = (u64)fs->id + 1;
    out->priv = fs;
    if (ext2_inode_type(fs, ino, &out->type, &out->size) != 0)
        return -1;
    if (out->type == 2)
        out->type = VFS_DIR;
    else if (out->type == 7)
        out->type = VFS_SYMLINK;
    else
        out->type = VFS_FILE;
    {
        struct ext2_inode in;

        if (read_inode(fs, ino, &in) == 0) {
            out->mode = in.mode & 07777u;
            out->uid = in.uid;
            out->gid = in.gid;
        }
    }
    if (strlen(dir->path) + 1 + strlen(name) >= FS_PATH_MAX)
        return -1;
    {
        usize dl = strlen(dir->path);
        usize nl = strlen(name);

        if (dl + 1 + nl >= FS_PATH_MAX)
            return -1;
        memcpy(out->path, dir->path, dl);
        out->path[dl] = '/';
        memcpy(out->path + dl + 1, name, nl);
        out->path[dl + 1 + nl] = 0;
    }
    return 0;
}

static int ext2_vfs_readdir(const struct vfs_node *dir, u32 index, char *name,
                            u32 *type, struct vfs_node *out)
{
    struct ext2_fs *fs = ext2_of(dir);

    (void)out;
    return ext2_readdir_entry(fs, dir->ino, index, name, type, NULL);
}

static int ext2_vfs_read(const struct vfs_node *node, void *buf, usize len,
                         usize pos)
{
    struct ext2_fs *fs = ext2_of(node);

    return ext2_read_inode_data(fs, node->ino, buf, len, pos);
}

static bool ext2_inode_has_extents(struct ext2_fs *fs, u32 ino)
{
    struct ext2_inode in;

    if (fs->sb.feature_incompat & 0x40u)
        return true;
    if (read_inode(fs, ino, &in) != 0)
        return true;
    return (in.flags & EXT4_EXTENTS_FL) != 0;
}

static int ext2_vfs_write(const struct vfs_node *node, const void *buf,
                          usize len, usize pos)
{
    struct ext2_fs *fs = ext2_of(node);

    if (!fs || fs->read_only)
        return -EROFS;
    if (ext2_inode_has_extents(fs, node->ino))
        return -EROFS;
    return ext2_write_data(fs, node->ino, buf, len, pos);
}

static int ext2_vfs_create(const struct vfs_node *dir, const char *name,
                           u32 mode, struct vfs_node *out)
{
    struct ext2_fs *fs = ext2_of(dir);

    u32 ino = 0;

    (void)mode;
    if (!dir || !name || !out)
        return -1;
    if (fs->read_only)
        return -EROFS;
    if (ext2_inode_has_extents(fs, dir->ino))
        return -EROFS;
    if (ext2_create(fs, dir->ino, name, &ino, 1) != 0)
        return -1;
    return ext2_vfs_lookup(dir, name, out);
}

int ext2_write_inode(struct ext2_fs *fs, u32 ino, const struct ext2_inode *node);

static int ext2_vfs_set_meta(const struct vfs_node *node, u32 mode, u32 uid,
                             u32 gid)
{
    struct ext2_fs *fs = ext2_of(node);

    struct ext2_inode in;

    if (!node || !node->ino)
        return -1;
    if (fs->read_only)
        return -EROFS;
    if (read_inode(fs, node->ino, &in) != 0)
        return -1;
    in.mode = (u16)((in.mode & 0xF000u) | (mode & 07777u));
    in.uid = (u16)uid;
    in.gid = (u16)gid;
    if (ext2_write_inode(fs, node->ino, &in) != 0)
        return -1;
    return 0;
}

static int ext2_vfs_fsync(const struct vfs_node *node)
{
    struct ext2_fs *fs = ext2_of(node);
    struct ext2_inode in;
    u8 *blk;

    if (!fs || !node || !node->ino)
        return -EINVAL;
    if (fs->read_only)
        return 0;
    if (read_inode(fs, node->ino, &in) != 0)
        return -EIO;
    blk = kmalloc(fs->block_size);
    if (!blk)
        return -ENOMEM;
    for (u32 i = 0; i < EXT2_INLINE_BLOCKS; i++) {
        if (!in.block[i])
            continue;
        if (read_block(fs, in.block[i], blk) != 0 ||
            write_block(fs, in.block[i], blk) != 0) {
            kfree(blk);
            return -EIO;
        }
    }
    kfree(blk);
    if (ext2_write_inode(fs, node->ino, &in) != 0)
        return -EIO;
    if (sb_write(fs) != 0)
        return -EIO;
    return 0;
}

static int bit_free(struct ext2_fs *fs, u32 bitmap_block, u32 idx)
{
    u8 *blk = kmalloc(fs->block_size);
    int ret = -1;

    if (!blk)
        return -1;
    if (read_block(fs, bitmap_block, blk) != 0)
        goto out;
    blk[idx / 8] &= (u8)~(1u << (idx % 8));
    ret = write_block(fs, bitmap_block, blk);
out:
    kfree(blk);
    return ret;
}

static int free_block(struct ext2_fs *fs, u32 block)
{
    u32 rel;
    u32 group;
    u32 idx;
    struct ext2_group_desc gd;

    if (block < fs->sb.first_data_block)
        return -1;
    rel = block - fs->sb.first_data_block;
    group = rel / fs->sb.blocks_per_group;
    idx = rel % fs->sb.blocks_per_group;
    if (gd_read(fs, group, &gd) != 0)
        return -1;
    if (bit_free(fs, gd.block_bitmap, idx) != 0)
        return -1;
    gd.free_blocks_count++;
    if (gd_write(fs, group, &gd) != 0)
        return -1;
    fs->sb.free_blocks++;
    return sb_write(fs);
}

static void free_indirect(struct ext2_fs *fs, u32 block, u32 depth)
{
    u8 *blk;
    if (!block)
        return;
    blk = kmalloc(fs->block_size);
    if (blk && read_block(fs, block, blk) == 0) {
        u32 per = fs->block_size / 4;
        for (u32 i = 0; i < per; i++) {
            u32 child = ((u32 *)blk)[i];
            if (!child)
                continue;
            if (depth > 1)
                free_indirect(fs, child, depth - 1);
            else
                free_block(fs, child);
        }
    }
    kfree(blk);
    free_block(fs, block);
}

static int free_file_inode(struct ext2_fs *fs, u32 ino)
{
    struct ext2_inode node;
    u32 group;
    u32 idx;
    struct ext2_group_desc gd;

    if (!ino || read_inode(fs, ino, &node) != 0)
        return -1;
    for (u32 i = 0; i < EXT2_INLINE_BLOCKS; i++)
        if (node.block[i])
            free_block(fs, node.block[i]);
    free_indirect(fs, node.block[12], 1);
    free_indirect(fs, node.block[13], 2);
    free_indirect(fs, node.block[14], 3);
    memset(&node, 0, sizeof(node));
    if (ext2_write_inode(fs, ino, &node) != 0)
        return -1;
    group = (ino - 1) / fs->sb.inodes_per_group;
    idx = (ino - 1) % fs->sb.inodes_per_group;
    if (gd_read(fs, group, &gd) != 0)
        return -1;
    if (bit_free(fs, gd.inode_bitmap, idx) != 0)
        return -1;
    gd.free_inodes_count++;
    if (gd_write(fs, group, &gd) != 0)
        return -1;
    fs->sb.free_inodes++;
    return sb_write(fs);
}

static int dir_find(struct ext2_fs *fs, u32 dir_ino, const char *name,
                    u32 *out_ino, u32 *out_type, u32 *out_block, u32 *out_off)
{
    struct ext2_inode dir;
    u8 *blk;
    u32 nlen = (u32)strlen(name);

    if (read_inode(fs, dir_ino, &dir) != 0 ||
        (dir.mode & 0xF000) != 0x4000)
        return -1;
    blk = kmalloc(fs->block_size);
    if (!blk)
        return -1;
    for (u32 b = 0; b < EXT2_INLINE_BLOCKS; b++) {
        u32 off = 0;

        if (!dir.block[b])
            continue;
        if (read_block(fs, dir.block[b], blk) != 0)
            continue;
        while (off + sizeof(struct ext2_dirent) <= fs->block_size) {
            struct ext2_dirent *de = (struct ext2_dirent *)(blk + off);
            u32 used = (u32)((sizeof(struct ext2_dirent) + de->name_len + 3) & ~3u);

            if (de->rec_len < used || off + de->rec_len > fs->block_size)
                break;
            if (de->inode && de->name_len == nlen &&
                memcmp(de->name, name, nlen) == 0) {
                *out_ino = de->inode;
                if (out_type)
                    *out_type = de->file_type;
                if (out_block)
                    *out_block = dir.block[b];
                if (out_off)
                    *out_off = off;
                kfree(blk);
                return 0;
            }
            off += de->rec_len;
        }
    }
    kfree(blk);
    return -1;
}

static int dir_remove_entry(struct ext2_fs *fs, u32 dir_ino, const char *name)
{
    u32 block = 0, off = 0;
    u8 *blk;
    struct ext2_dirent *de;

    if (dir_find(fs, dir_ino, name, &(u32){0}, NULL, &block, &off) != 0)
        return -1;
    blk = kmalloc(fs->block_size);
    if (!blk)
        return -1;
    if (read_block(fs, block, blk) != 0) {
        kfree(blk);
        return -1;
    }
    de = (struct ext2_dirent *)(blk + off);
    de->inode = 0;
    if (write_block(fs, block, blk) != 0) {
        kfree(blk);
        return -1;
    }
    kfree(blk);
    return 0;
}

static int ext2_vfs_rename(const struct vfs_node *olddir, const char *oldname,
                           const struct vfs_node *newdir, const char *newname)
{
    struct ext2_fs *fs = ext2_of(olddir);
    struct ext2_fs *nfs = ext2_of(newdir);
    u32 ino = 0, type = 0, tino = 0, ttype = 0;
    u32 block = 0, off = 0;
    struct ext2_inode node;
    u8 *blk;
    struct ext2_dirent *de;

    if (!fs || !nfs || fs != nfs)
        return -EXDEV;
    if (fs->read_only)
        return -EROFS;
    if (ext2_inode_has_extents(fs, olddir->ino) ||
        ext2_inode_has_extents(fs, newdir->ino))
        return -EROFS;
    if (!oldname || !newname || !*oldname || !*newname)
        return -EINVAL;
    if (dir_find(fs, olddir->ino, oldname, &ino, &type, NULL, NULL) != 0)
        return -ENOENT;
    if (read_inode(fs, ino, &node) != 0)
        return -EIO;
    if ((node.mode & 0xF000) == 0x4000)
        return -EISDIR;
    if (olddir->ino == newdir->ino && !strcmp(oldname, newname))
        return 0;
    if (dir_find(fs, newdir->ino, newname, &tino, &ttype, &block, &off) == 0) {
        if (ttype == 2)
            return -EISDIR;
        blk = kmalloc(fs->block_size);
        if (!blk)
            return -ENOMEM;
        if (read_block(fs, block, blk) != 0) {
            kfree(blk);
            return -EIO;
        }
        de = (struct ext2_dirent *)(blk + off);
        de->inode = ino;
        de->file_type = (u8)type;
        if (write_block(fs, block, blk) != 0) {
            kfree(blk);
            return -EIO;
        }
        kfree(blk);
        if (tino != ino)
            free_file_inode(fs, tino);
    } else {
        if (dir_add_entry(fs, newdir->ino, newname, ino, (u8)type) != 0)
            return -ENOSPC;
    }
    if (dir_remove_entry(fs, olddir->ino, oldname) != 0)
        return -EIO;
    if (ext2_write_inode(fs, ino, &node) != 0)
        return -EIO;
    return 0;
}

static int ext2_vfs_mkdir(const struct vfs_node *dir, const char *name,
                          u32 mode, struct vfs_node *out)
{
    struct ext2_fs *fs = ext2_of(dir);

    if (ext2_inode_has_extents(fs, dir->ino))
        return -EROFS;
    struct ext2_inode node, parent;
    u32 ino = 0, block = 0;
    u8 *blk;
    struct ext2_dirent *de;

    if (!fs || !name || !*name)
        return -EINVAL;
    if (fs->read_only)
        return -EROFS;
    {
        u32 exists = 0;
        if (ext2_lookup(fs, dir->ino, name, &exists, NULL) == 0)
            return -EEXIST;
    }
    if (alloc_inode(fs, &ino) != 0 || alloc_block(fs, &block) != 0)
        return -ENOSPC;
    memset(&node, 0, sizeof(node));
    node.mode = (u16)(0x4000 | (mode & 07777));
    node.links_count = 2;
    node.size = fs->block_size;
    node.block[0] = block;
    node.blocks = fs->block_size / BLKDEV_SECTOR;
    blk = kmalloc(fs->block_size);
    if (!blk)
        return -ENOMEM;
    memset(blk, 0, fs->block_size);
    de = (struct ext2_dirent *)blk;
    de->inode = ino; de->name_len = 1; de->file_type = 2; de->rec_len = 12;
    de->name[0] = '.';
    de = (struct ext2_dirent *)(blk + 12);
    de->inode = dir->ino; de->name_len = 2; de->file_type = 2;
    de->rec_len = (u16)(fs->block_size - 12); de->name[0] = '.'; de->name[1] = '.';
    if (write_block(fs, block, blk) != 0 || ext2_write_inode(fs, ino, &node) != 0)
        return -EIO;
    kfree(blk);
    if (dir_add_entry(fs, dir->ino, name, ino, 2) != 0)
        return -EIO;
    {
        struct ext2_group_desc gd;
        u32 group = (ino - 1) / fs->sb.inodes_per_group;
        if (gd_read(fs, group, &gd) == 0) {
            gd.used_dirs_count++;
            gd_write(fs, group, &gd);
        }
    }
    if (read_inode(fs, dir->ino, &parent) == 0) {
        parent.links_count++;
        ext2_write_inode(fs, dir->ino, &parent);
    }
    return ext2_vfs_lookup(dir, name, out);
}

static int ext2_vfs_unlink(const struct vfs_node *dir, const char *name)
{
    struct ext2_fs *fs = ext2_of(dir);

    if (ext2_inode_has_extents(fs, dir->ino))
        return -EROFS;
    u32 ino = 0, type = 0;
    struct ext2_inode node;

    if (!fs || !name)
        return -EINVAL;
    if (fs->read_only)
        return -EROFS;
    if (dir_find(fs, dir->ino, name, &ino, &type, NULL, NULL) != 0)
        return -ENOENT;
    if (type == 2)
        return -EISDIR;
    if (read_inode(fs, ino, &node) != 0)
        return -EIO;
    if (node.links_count > 1)
        node.links_count--;
    else
        node.links_count = 0;
    if (ext2_write_inode(fs, ino, &node) != 0)
        return -EIO;
    if (dir_remove_entry(fs, dir->ino, name) != 0)
        return -EIO;
    if (node.links_count == 0)
        free_file_inode(fs, ino);
    return ext2_vfs_fsync(dir);
}

static int ext2_vfs_rmdir(const struct vfs_node *dir, const char *name)
{
    struct ext2_fs *fs = ext2_of(dir);
    u32 ino = 0, type = 0, sub = 0, st = 0;
    struct ext2_inode node, parent;
    char ent[EXT2_NAME_MAX + 1];

    if (!fs || !name)
        return -EINVAL;
    if (fs->read_only)
        return -EROFS;
    if (ext2_inode_has_extents(fs, dir->ino))
        return -EROFS;
    if (dir_find(fs, dir->ino, name, &ino, &type, NULL, NULL) != 0)
        return -ENOENT;
    if (type != 2)
        return -ENOTDIR;
    if (ext2_readdir_ex(fs, ino, 0, ent, &st, &sub) != 0)
        return -EIO;
    for (u32 i = 1; i < 256; i++) {
        if (ext2_readdir_ex(fs, ino, i, ent, &st, &sub) != 0)
            break;
        if (strcmp(ent, ".") && strcmp(ent, ".."))
            return -ENOTEMPTY;
    }
    if (read_inode(fs, ino, &node) != 0 || read_inode(fs, dir->ino, &parent) != 0)
        return -EIO;
    node.links_count = 0;
    if (ext2_write_inode(fs, ino, &node) != 0)
        return -EIO;
    if (dir_remove_entry(fs, dir->ino, name) != 0)
        return -EIO;
    free_file_inode(fs, ino);
    {
        struct ext2_group_desc gd;
        u32 group = (ino - 1) / fs->sb.inodes_per_group;
        if (gd_read(fs, group, &gd) == 0 && gd.used_dirs_count) {
            gd.used_dirs_count--;
            gd_write(fs, group, &gd);
        }
    }
    if (parent.links_count)
        parent.links_count--;
    ext2_write_inode(fs, dir->ino, &parent);
    return ext2_vfs_fsync(dir);
}

static int set_block_ptr(struct ext2_fs *fs, struct ext2_inode *node, u32 index,
                         u32 value);

static int ext2_vfs_truncate(const struct vfs_node *node, usize size)
{
    struct ext2_fs *fs = ext2_of(node);
    struct ext2_inode in;
    u32 bs;
    u32 old_blocks;
    u32 keep;
    int ret = 0;

    if (!node || !fs || !fs->dev)
        return -EINVAL;
    if (fs->read_only)
        return -EROFS;
    if (size > FS_FILE_MAX)
        return -EFBIG;
    if (read_inode(fs, node->ino, &in) != 0)
        return -EIO;
    if ((in.mode & 0xF000) == 0x4000)
        return -EISDIR;
    if (in.flags & EXT4_EXTENTS_FL)
        return -EROFS;
    bs = fs->block_size;
    old_blocks = (u32)((in.size + bs - 1) / bs);
    keep = (u32)((size + bs - 1) / bs);
    if (size < in.size && keep < old_blocks) {
        for (u32 idx = old_blocks; idx-- > keep;) {
            u32 block = 0;

            if (block_for_index(fs, &in, idx, &block) == 0 && block)
                if (free_block(fs, block) != 0)
                    ret = -EIO;
            if (set_block_ptr(fs, &in, idx, 0) != 0 && !ret)
                ret = -EIO;
        }
    }
    if (size > in.size && (in.size % bs)) {
        u32 block = 0;
        u32 idx = (u32)(in.size / bs);
        u32 old_off = (u32)(in.size % bs);
        u32 new_off = (size / bs == idx) ? (u32)(size % bs) : bs;
        u8 *blk;

        if (block_for_index(fs, &in, idx, &block) == 0 && block) {
            blk = kmalloc(bs);
            if (!blk)
                return -ENOMEM;
            if (read_block(fs, block, blk) == 0) {
                if (new_off > old_off)
                    memset(blk + old_off, 0, new_off - old_off);
                if (write_block(fs, block, blk) != 0)
                    ret = -EIO;
            } else {
                ret = -EIO;
            }
            kfree(blk);
        }
    }
    if (size < in.size && size > 0 && (size % bs)) {
        u32 block = 0;
        u8 *blk;

        if (block_for_index(fs, &in, keep - 1, &block) == 0 && block) {
            blk = kmalloc(bs);
            if (!blk)
                return -ENOMEM;
            if (read_block(fs, block, blk) == 0) {
                memset(blk + (size % bs), 0, bs - (size % bs));
                if (write_block(fs, block, blk) != 0)
                    ret = -EIO;
            } else {
                ret = -EIO;
            }
            kfree(blk);
        }
    }
    in.size = (u32)size;
    in.blocks = recount_blocks(fs, &in);
    if (ext2_write_inode(fs, node->ino, &in) != 0)
        ret = -EIO;
    return ret;
}

static int ext2_vfs_statfs(const struct vfs_node *node,
                           struct freax_statfs *out)
{
    struct ext2_fs *fs = ext2_of(node);

    if (!fs || !out)
        return -EINVAL;
    memset(out, 0, sizeof(*out));
    out->type = 0xEF53u;
    out->bsize = fs->block_size;
    out->frsize = fs->block_size;
    out->blocks = fs->sb.blocks_count;
    out->bfree = fs->sb.free_blocks;
    out->bavail = fs->sb.free_blocks;
    out->files = fs->sb.inodes_count;
    out->ffree = fs->sb.free_inodes;
    out->namelen = 255;
    out->fsid = fs->id;
    return 0;
}

static int ext2_vfs_readlink(const struct vfs_node *node, char *buf,
                              usize cap)
{
    struct ext2_fs *fs = ext2_of(node);
    struct ext2_inode in;
    usize n;

    if (!fs || !buf || !cap)
        return -EINVAL;
    if (read_inode(fs, node->ino, &in) != 0)
        return -EIO;
    if ((in.mode & 0xF000) != 0xA000)
        return -EINVAL;
    n = MIN((usize)in.size, cap - 1);
    if (in.size < 60) {
        memcpy(buf, in.block, n);
    } else {
        int r = ext2_read_inode_data(fs, node->ino, buf, n, 0);

        if (r < 0)
            return r;
    }
    buf[n] = 0;
    return (int)n;
}

static int ext2_vfs_symlink(const struct vfs_node *dir, const char *name,
                            const char *target, struct vfs_node *out)
{
    struct ext2_fs *fs = ext2_of(dir);
    struct ext2_inode in;
    u32 ino = 0;
    usize len;

    (void)out;
    if (!fs || !name || !target)
        return -EINVAL;
    if (fs->read_only)
        return -EROFS;
    if (ext2_inode_has_extents(fs, dir->ino))
        return -EROFS;
    len = strlen(target);
    if (!len || len > FS_FILE_MAX)
        return -EINVAL;
    if (ext2_create(fs, dir->ino, name, &ino, 7) != 0)
        return -EIO;
    if (len >= 60) {
        if (ext2_write_data(fs, ino, target, len, 0) < 0)
            return -EIO;
    }
    if (read_inode(fs, ino, &in) != 0)
        return -EIO;
    in.mode = (u16)(0xA000 | 0777);
    in.size = (u32)len;
    in.links_count = 1;
    if (len < 60) {
        memset(in.block, 0, sizeof(in.block));
        memcpy(in.block, target, len);
    }
    in.blocks = recount_blocks(fs, &in);
    if (ext2_write_inode(fs, ino, &in) != 0)
        return -EIO;
    return 0;
}

static int ext2_vfs_link(const struct vfs_node *oldnode,
                         const struct vfs_node *newdir, const char *newname)
{
    struct ext2_fs *fs = ext2_of(newdir);
    struct ext2_inode in;

    if (!fs || !oldnode || !newdir || !newname)
        return -EINVAL;
    if (fs->read_only)
        return -EROFS;
    if (oldnode->type == VFS_DIR)
        return -EPERM;
    if (ext2_inode_has_extents(fs, newdir->ino))
        return -EROFS;
    if (read_inode(fs, oldnode->ino, &in) != 0)
        return -EIO;
    if (dir_add_entry(fs, newdir->ino, newname, oldnode->ino, 1) != 0)
        return -ENOSPC;
    in.links_count++;
    if (ext2_write_inode(fs, oldnode->ino, &in) != 0)
        return -EIO;
    return 0;
}

static int ext2_vfs_get_time(const struct vfs_node *node, u64 *atime,
                             u64 *mtime, u64 *ctime)
{
    struct ext2_fs *fs = ext2_of(node);
    struct ext2_inode in;

    if (!fs || read_inode(fs, node->ino, &in) != 0)
        return -EIO;
    if (atime)
        *atime = in.atime;
    if (mtime)
        *mtime = in.mtime;
    if (ctime)
        *ctime = in.ctime;
    return 0;
}

static int ext2_vfs_set_time(const struct vfs_node *node, u64 atime, u64 mtime)
{
    struct ext2_fs *fs = ext2_of(node);
    struct ext2_inode in;

    if (!fs)
        return -EINVAL;
    if (fs->read_only)
        return -EROFS;
    if (read_inode(fs, node->ino, &in) != 0)
        return -EIO;
    in.atime = (u32)atime;
    in.mtime = (u32)mtime;
    in.ctime = (u32)time_wall_unix();
    return ext2_write_inode(fs, node->ino, &in) == 0 ? 0 : -EIO;
}

static int ext2_mutate_write(const struct vfs_node *node, const void *buf,
                             usize len, usize pos)
{
    u64 flags = spin_lock_irqsave(&ext2_mutate_lock);
    int ret = ext2_vfs_write(node, buf, len, pos);

    spin_unlock_irqrestore(&ext2_mutate_lock, flags);
    return ret;
}

static int ext2_mutate_create(const struct vfs_node *dir, const char *name,
                              u32 mode, struct vfs_node *out)
{
    u64 flags = spin_lock_irqsave(&ext2_mutate_lock);
    int ret = ext2_vfs_create(dir, name, mode, out);

    spin_unlock_irqrestore(&ext2_mutate_lock, flags);
    return ret;
}

static int ext2_mutate_set_meta(const struct vfs_node *node, u32 mode,
                                u32 uid, u32 gid)
{
    u64 flags = spin_lock_irqsave(&ext2_mutate_lock);
    int ret = ext2_vfs_set_meta(node, mode, uid, gid);

    spin_unlock_irqrestore(&ext2_mutate_lock, flags);
    return ret;
}

static int ext2_mutate_fsync(const struct vfs_node *node)
{
    u64 flags = spin_lock_irqsave(&ext2_mutate_lock);
    int ret = ext2_vfs_fsync(node);

    spin_unlock_irqrestore(&ext2_mutate_lock, flags);
    return ret;
}

static int ext2_mutate_rename(const struct vfs_node *olddir, const char *oldname,
                              const struct vfs_node *newdir, const char *newname)
{
    u64 flags = spin_lock_irqsave(&ext2_mutate_lock);
    int ret = ext2_vfs_rename(olddir, oldname, newdir, newname);

    spin_unlock_irqrestore(&ext2_mutate_lock, flags);
    return ret;
}

static int ext2_mutate_mkdir(const struct vfs_node *dir, const char *name,
                             u32 mode, struct vfs_node *out)
{
    u64 flags = spin_lock_irqsave(&ext2_mutate_lock);
    int ret = ext2_vfs_mkdir(dir, name, mode, out);

    spin_unlock_irqrestore(&ext2_mutate_lock, flags);
    return ret;
}

static int ext2_mutate_unlink(const struct vfs_node *dir, const char *name)
{
    u64 flags = spin_lock_irqsave(&ext2_mutate_lock);
    int ret = ext2_vfs_unlink(dir, name);

    spin_unlock_irqrestore(&ext2_mutate_lock, flags);
    return ret;
}

static int ext2_mutate_rmdir(const struct vfs_node *dir, const char *name)
{
    u64 flags = spin_lock_irqsave(&ext2_mutate_lock);
    int ret = ext2_vfs_rmdir(dir, name);

    spin_unlock_irqrestore(&ext2_mutate_lock, flags);
    return ret;
}

static int ext2_mutate_truncate(const struct vfs_node *node, usize size)
{
    u64 flags = spin_lock_irqsave(&ext2_mutate_lock);
    int ret = ext2_vfs_truncate(node, size);

    spin_unlock_irqrestore(&ext2_mutate_lock, flags);
    return ret;
}

static int ext2_mutate_symlink(const struct vfs_node *dir, const char *name,
                               const char *target, struct vfs_node *out)
{
    u64 flags = spin_lock_irqsave(&ext2_mutate_lock);
    int ret = ext2_vfs_symlink(dir, name, target, out);

    spin_unlock_irqrestore(&ext2_mutate_lock, flags);
    return ret;
}

static int ext2_mutate_link(const struct vfs_node *oldnode,
                            const struct vfs_node *newdir, const char *newname)
{
    u64 flags = spin_lock_irqsave(&ext2_mutate_lock);
    int ret = ext2_vfs_link(oldnode, newdir, newname);

    spin_unlock_irqrestore(&ext2_mutate_lock, flags);
    return ret;
}

static int ext2_mutate_set_time(const struct vfs_node *node, u64 atime,
                                u64 mtime)
{
    u64 flags = spin_lock_irqsave(&ext2_mutate_lock);
    int ret = ext2_vfs_set_time(node, atime, mtime);

    spin_unlock_irqrestore(&ext2_mutate_lock, flags);
    return ret;
}

static const struct vfs_ops ext2_vfs_ops = {
    .lookup = ext2_vfs_lookup,
    .readdir = ext2_vfs_readdir,
    .read = ext2_vfs_read,
    .write = ext2_mutate_write,
    .create = ext2_mutate_create,
    .mkdir = ext2_mutate_mkdir,
    .unlink = ext2_mutate_unlink,
    .rmdir = ext2_mutate_rmdir,
    .set_meta = ext2_mutate_set_meta,
    .fsync = ext2_mutate_fsync,
    .truncate = ext2_mutate_truncate,
    .statfs = ext2_vfs_statfs,
    .symlink = ext2_mutate_symlink,
    .readlink = ext2_vfs_readlink,
    .link = ext2_mutate_link,
    .rename = ext2_mutate_rename,
    .get_time = ext2_vfs_get_time,
    .set_time = ext2_mutate_set_time,
    .name = "ext2",
};

int ext2_register_vfs(const char *mountpoint)
{
    struct blkdev *dev = blkdev_first();

    while (dev) {
        if (ext2_attach(dev, 0, mountpoint) == 0)
            return 0;
        dev = blkdev_next(dev);
    }
    return -1;
}

static int write_block(struct ext2_fs *fs, u32 block, const void *buf)
{
    u32 per = fs->block_size / BLKDEV_SECTOR;

    page_cache_invalidate(block_key(fs, block));
    return blkdev_write(fs->dev, fs->base_lba + (u64)block * per, per, buf);
}

static int sb_write(struct ext2_fs *fs)
{
    u8 buf[1024];

    if (blkdev_read(fs->dev, fs->base_lba + EXT2_SB_OFFSET / BLKDEV_SECTOR, 2, buf) != 0)
        return -1;
    memcpy(buf + 12, &fs->sb.free_blocks, 4);
    memcpy(buf + 16, &fs->sb.free_inodes, 4);
    memcpy(buf + 44, &fs->sb.wtime, 4);
    page_cache_invalidate(block_key(fs, 1));
    return blkdev_write(fs->dev, fs->base_lba + EXT2_SB_OFFSET / BLKDEV_SECTOR, 2, buf);
}

static u32 gd_table_block(struct ext2_fs *fs)
{
    return fs->sb.first_data_block + 1;
}

static int gd_read(struct ext2_fs *fs, u32 group, struct ext2_group_desc *gd)
{
    u8 *blk;
    u32 off = (group * fs->gd_size) % fs->block_size;
    u32 block = gd_table_block(fs) + (group * fs->gd_size) / fs->block_size;
    int ret = -1;

    blk = kmalloc(fs->block_size);
    if (!blk)
        return -1;
    if (read_block(fs, block, blk) == 0) {
        memcpy(gd, blk + off, sizeof(*gd));
        ret = 0;
    }
    kfree(blk);
    return ret;
}

static int gd_write(struct ext2_fs *fs, u32 group, const struct ext2_group_desc *gd)
{
    u8 *blk;
    u32 off = (group * fs->gd_size) % fs->block_size;
    u32 block = gd_table_block(fs) + (group * fs->gd_size) / fs->block_size;
    int ret = -1;

    blk = kmalloc(fs->block_size);
    if (!blk)
        return -1;
    if (read_block(fs, block, blk) == 0) {
        memcpy(blk + off, gd, sizeof(*gd));
        ret = write_block(fs, block, blk);
    }
    kfree(blk);
    return ret;
}

static int bit_alloc(struct ext2_fs *fs, u32 bitmap_block, u32 limit, u32 *out)
{
    u8 *blk;
    int ret = -1;

    blk = kmalloc(fs->block_size);
    if (!blk)
        return -1;
    if (read_block(fs, bitmap_block, blk) != 0) {
        kfree(blk);
        return -1;
    }
    for (u32 byte = 0; byte < fs->block_size; byte++) {
        if (blk[byte] == 0xFF)
            continue;
        for (u32 bit = 0; bit < 8; bit++) {
            u32 idx = byte * 8 + bit;

            if (idx >= limit)
                goto out;
            if (blk[byte] & (1u << bit))
                continue;
            blk[byte] |= (u8)(1u << bit);
            *out = idx;
            ret = write_block(fs, bitmap_block, blk);
            goto out;
        }
    }
out:
    kfree(blk);
    return ret;
}

static int alloc_block(struct ext2_fs *fs, u32 *out)
{
    u32 run = 1;

    return alloc_blocks(fs, &run, out) == 0 ? 0 : -1;
}

/* Allocate a contiguous run of blocks.  Updating the group descriptor and
 * superblock for every 4 KiB allocation turned a 1 MiB save into minutes
 * on real block devices, so reserve the whole run with one bitmap write. */
static int alloc_blocks(struct ext2_fs *fs, u32 *count, u32 *out)
{
    u32 groups = (fs->sb.blocks_count - fs->sb.first_data_block + fs->sb.blocks_per_group - 1) /
                 fs->sb.blocks_per_group;
    u32 want = *count;
    u8 *blk;
    int ret = -1;

    if (!want || fs->sb.free_blocks == 0)
        return -1;
    blk = kmalloc(fs->block_size);
    if (!blk)
        return -1;
    for (u32 g = 0; g < groups && ret != 0; g++) {
        struct ext2_group_desc gd;
        u32 limit = fs->sb.blocks_per_group;
        u32 idx = 0;
        u32 run = 0;
        u32 end = fs->sb.first_data_block + (g + 1) * fs->sb.blocks_per_group;
        u32 total_blocks = fs->sb.blocks_count;

        if (end > total_blocks)
            limit -= end - total_blocks;
        if (gd_read(fs, g, &gd) != 0)
            break;
        if (gd.free_blocks_count == 0)
            continue;
        if (read_block(fs, gd.block_bitmap, blk) != 0)
            continue;
        for (u32 bit = 0; bit < limit;) {
            u32 start;

            if (blk[bit / 8] & (1u << (bit % 8))) {
                bit++;
                continue;
            }
            start = bit;
            while (bit < limit && run < want &&
                   !(blk[bit / 8] & (1u << (bit % 8)))) {
                blk[bit / 8] |= (u8)(1u << (bit % 8));
                bit++;
                run++;
            }
            idx = start;
            if (run) {
                /* First free bit found; allocate up to want contiguous. */
                break;
            }
        }
        if (!run)
            continue;
        if (write_block(fs, gd.block_bitmap, blk) != 0)
            continue;
        gd.free_blocks_count -= (u16)run;
        if (gd_write(fs, g, &gd) != 0)
            continue;
        fs->sb.free_blocks -= run;
        if (sb_write(fs) != 0)
            continue;
        *out = fs->sb.first_data_block + g * fs->sb.blocks_per_group + idx;
        *count = run;
        ret = 0;
    }
    kfree(blk);
    return ret;
}

static int alloc_inode(struct ext2_fs *fs, u32 *out)
{
    u32 groups = (fs->sb.inodes_count + fs->sb.inodes_per_group - 1) / fs->sb.inodes_per_group;

    if (fs->sb.free_inodes == 0)
        return -1;
    for (u32 g = 0; g < groups; g++) {
        struct ext2_group_desc gd;
        u32 idx = 0;

        if (gd_read(fs, g, &gd) != 0)
            return -1;
        if (gd.free_inodes_count == 0)
            continue;
        if (bit_alloc(fs, gd.inode_bitmap, fs->sb.inodes_per_group, &idx) != 0)
            return -1;
        gd.free_inodes_count--;
        if (gd_write(fs, g, &gd) != 0)
            return -1;
        fs->sb.free_inodes--;
        if (sb_write(fs) != 0)
            return -1;
        *out = g * fs->sb.inodes_per_group + idx + 1;
        return 0;
    }
    return -1;
}

int ext2_write_inode(struct ext2_fs *fs, u32 ino, const struct ext2_inode *node)
{
    struct ext2_group_desc gd;
    u32 group = (ino - 1) / fs->sb.inodes_per_group;
    u32 index = (ino - 1) % fs->sb.inodes_per_group;
    u8 *blk;
    u32 off = index * fs->inode_size;
    u32 block;
    int ret = -1;

    if (gd_read(fs, group, &gd) != 0)
        return -1;
    block = gd.inode_table + off / fs->block_size;
    blk = kmalloc(fs->block_size);
    if (!blk)
        return -1;
    if (read_block(fs, block, blk) == 0) {
        memcpy(blk + (off % fs->block_size), node, sizeof(*node));
        ret = write_block(fs, block, blk);
    }
    kfree(blk);
    return ret;
}

/* Point slot[index] of an indirect block at `value`, allocating the
 * intermediate indirect blocks on the way down.  depth 1 == single indirect,
 * 2 == double, 3 == triple.  The old code wrote the data block number straight
 * into the double-indirect block, so any file beyond 12+per blocks (268 KiB
 * with 1 KiB blocks) silently lost its data and corrupted the bitmap.
 */
static int set_indirect(struct ext2_fs *fs, u32 *slot, u32 index, u32 depth,
                        u32 value)
{
    u32 per = fs->block_size / 4;
    u32 child = *slot;
    u8 *blk;
    int ret;

    if (!child) {
        u32 nb = 0;
        u8 *zero;

        if (alloc_block(fs, &nb) != 0)
            return -1;
        zero = kzalloc(fs->block_size);
        if (!zero)
            return -1;
        ret = write_block(fs, nb, zero);
        kfree(zero);
        if (ret != 0)
            return -1;
        *slot = nb;
        child = nb;
    }
    blk = kmalloc(fs->block_size);
    if (!blk)
        return -1;
    if (read_block(fs, child, blk) != 0) {
        kfree(blk);
        return -1;
    }
    if (depth > 1) {
        u32 span = 1;

        for (u32 i = 0; i + 1 < depth; i++)
            span *= per;
        if (index / span >= per) {
            kfree(blk);
            return -1;
        }
        ret = set_indirect(fs, &((u32 *)blk)[index / span], index % span,
                           depth - 1, value);
        if (ret == 0)
            ret = write_block(fs, child, blk);
        kfree(blk);
        return ret;
    }
    if (index >= per) {
        kfree(blk);
        return -1;
    }
    ((u32 *)blk)[index] = value;
    ret = write_block(fs, child, blk);
    kfree(blk);
    return ret;
}

static int set_block_ptr(struct ext2_fs *fs, struct ext2_inode *node, u32 index,
                         u32 value)
{
    u32 per = fs->block_size / 4;
    u64 span = 1;

    if (index < EXT2_INLINE_BLOCKS) {
        node->block[index] = value;
        return 0;
    }
    index -= EXT2_INLINE_BLOCKS;
    for (u32 level = 12; level <= 14; level++) {
        span *= per;
        if (index < span)
            return set_indirect(fs, &node->block[level], (u32)index,
                                level - 11, value);
        index -= (u32)span;
    }
    return -1;
}

/* Fill a contiguous run of file blocks.  The single-indirect case is the
 * common one for ordinary documents and saves; filling all entries with one
 * indirect-block write avoids one read+write per 4 KiB. */
static int set_block_range(struct ext2_fs *fs, struct ext2_inode *node,
                           u32 index, u32 start, u32 count)
{
    u32 per = fs->block_size / 4;

    while (count && index < EXT2_INLINE_BLOCKS) {
        node->block[index++] = start++;
        count--;
    }
    if (!count)
        return 0;
    if (index >= EXT2_INLINE_BLOCKS && index + count <= EXT2_INLINE_BLOCKS + per) {
        u8 *blk = kmalloc(fs->block_size);
        u32 ib = node->block[12];
        int ret;

        if (!blk)
            return -1;
        if (!ib) {
            if (alloc_block(fs, &ib) != 0) {
                kfree(blk);
                return -1;
            }
            node->block[12] = ib;
            memset(blk, 0, fs->block_size);
        } else if (read_block(fs, ib, blk) != 0) {
            kfree(blk);
            return -1;
        }
        for (u32 i = 0; i < count; i++)
            ((u32 *)blk)[index - EXT2_INLINE_BLOCKS + i] = start + i;
        ret = write_block(fs, ib, blk);
        kfree(blk);
        return ret;
    }
    if (index >= EXT2_INLINE_BLOCKS + per &&
        index < EXT2_INLINE_BLOCKS + per + per * per) {
        u32 d = index - (EXT2_INLINE_BLOCKS + per);
        u32 b1 = node->block[13];
        u8 *l1 = kmalloc(fs->block_size);
        int ret = 0;

        if (!l1)
            return -1;
        if (!b1) {
            if (alloc_block(fs, &b1) != 0) {
                kfree(l1);
                return -1;
            }
            node->block[13] = b1;
            memset(l1, 0, fs->block_size);
        } else if (read_block(fs, b1, l1) != 0) {
            kfree(l1);
            return -1;
        }
        while (count && ret == 0) {
            u32 li = d / per;
            u32 lo = d % per;
            u32 n = per - lo;
            u32 b2 = ((u32 *)l1)[li];
            u8 *l2;

            if (n > count)
                n = count;
            l2 = kmalloc(fs->block_size);
            if (!l2) {
                ret = -1;
                break;
            }
            if (!b2) {
                if (alloc_block(fs, &b2) != 0) {
                    kfree(l2);
                    ret = -1;
                    break;
                }
                ((u32 *)l1)[li] = b2;
                memset(l2, 0, fs->block_size);
            } else if (read_block(fs, b2, l2) != 0) {
                kfree(l2);
                ret = -1;
                break;
            }
            for (u32 i = 0; i < n; i++)
                ((u32 *)l2)[lo + i] = start + i;
            ret = write_block(fs, b2, l2);
            kfree(l2);
            start += n;
            d += n;
            count -= n;
        }
        if (ret == 0)
            ret = write_block(fs, b1, l1);
        kfree(l1);
        return ret;
    }
    for (u32 i = 0; i < count; i++)
        if (set_block_ptr(fs, node, index + i, start + i) != 0)
            return -1;
    return 0;
}

static int ext2_write_data(struct ext2_fs *fs, u32 ino, const void *buf, usize len,
                           usize pos)
{
    struct ext2_inode node;
    u8 *blk;
    usize done = 0;
    u64 fs_blocks = 0;

    if (!fs->dev || read_inode(fs, ino, &node) != 0)
        return -1;
    if ((node.mode & 0xF000) == 0x4000)
        return -1;
    if (pos + len > FS_FILE_MAX)
        return -1;
    blk = kmalloc(fs->block_size);
    if (!blk)
        return -1;
    while (done < len) {
        u32 index = (u32)((pos + done) / fs->block_size);
        usize off = (pos + done) % fs->block_size;
        usize n = fs->block_size - off;
        u32 block = 0;
        bool bio = false;
        int mapped;

        if (n > len - done)
            n = len - done;
        mapped = block_for_index_io(fs, &node, index, &block, &bio);
        if (mapped != 0 && bio)
            break;
        if (off == 0 && n == fs->block_size && mapped != 0) {
            u32 per = fs->block_size / 4;
            u32 sectors = fs->block_size / BLKDEV_SECTOR;
            u32 want = (u32)((len - done) / fs->block_size);
            u32 start = 0;

            if (index < EXT2_INLINE_BLOCKS + per + per * per) {
                u32 room = index < EXT2_INLINE_BLOCKS + per
                               ? EXT2_INLINE_BLOCKS + per - index
                               : EXT2_INLINE_BLOCKS + per + per * per - index;

                if (want > room)
                    want = room;
                if (want > 128)
                    want = 128;
                if (alloc_blocks(fs, &want, &start) != 0)
                    break;
                if (set_block_range(fs, &node, index, start, want) != 0)
                    break;
                node.blocks += want * sectors;
                for (u32 i = 0; i < want; i++)
                    page_cache_invalidate(block_key(fs, start + i));
                if (blkdev_write(fs->dev,
                                 fs->base_lba + (u64)start * sectors,
                                 want * sectors,
                                 (const u8 *)buf + done) != 0)
                    break;
                done += (usize)want * fs->block_size;
                continue;
            }
        }
        if (block_for_index_io(fs, &node, index, &block, &bio) != 0) {
            if (bio)
                break;
            if (alloc_block(fs, &block) != 0)
                break;
            if (set_block_ptr(fs, &node, index, block) != 0)
                break;
            node.blocks += fs->block_size / BLKDEV_SECTOR;
        }
        if (off == 0 && n == fs->block_size) {
            memset(blk, 0, fs->block_size);
            memcpy(blk, (const u8 *)buf + done, n);
        } else {
            if (read_block(fs, block, blk) != 0)
                break;
            memcpy(blk + off, (const u8 *)buf + done, n);
        }
        if (write_block(fs, block, blk) != 0)
            break;
        done += n;
    }
    kfree(blk);
    if (pos + done > node.size)
        node.size = (u32)(pos + done);
    (void)fs_blocks;
    node.blocks = recount_blocks(fs, &node);
    if (ext2_write_inode(fs, ino, &node) != 0)
        return -1;
    return (int)done;
}

static int dir_add_entry(struct ext2_fs *fs, u32 dir_ino, const char *name, u32 ino,
                         u8 type)
{
    struct ext2_inode dir;
    u8 *blk;
    u32 name_len = (u32)strlen(name);
    u32 need = (u32)((sizeof(struct ext2_dirent) + name_len + 3) & ~3u);

    if (read_inode(fs, dir_ino, &dir) != 0)
        return -1;
    if ((dir.mode & 0xF000) != 0x4000)
        return -1;
    blk = kmalloc(fs->block_size);
    if (!blk)
        return -1;
    for (u32 b = 0; b < EXT2_INLINE_BLOCKS; b++) {
        u32 off = 0;

        if (!dir.block[b])
            continue;
        if (read_block(fs, dir.block[b], blk) != 0)
            continue;
        while (off + sizeof(struct ext2_dirent) <= fs->block_size) {
            struct ext2_dirent *de = (struct ext2_dirent *)(blk + off);
            u32 used = (u32)((sizeof(struct ext2_dirent) + de->name_len + 3) & ~3u);

            if (de->rec_len < used || off + de->rec_len > fs->block_size)
                break;
            if (de->rec_len - used >= need) {
                u32 new_off = off + used;
                struct ext2_dirent *nd = (struct ext2_dirent *)(blk + new_off);

                nd->inode = ino;
                nd->name_len = (u8)name_len;
                nd->file_type = type;
                nd->rec_len = (u16)(de->rec_len - used);
                memcpy(nd->name, name, name_len);
                de->rec_len = (u16)used;
                if (write_block(fs, dir.block[b], blk) != 0) {
                    kfree(blk);
                    return -1;
                }
                kfree(blk);
                return 0;
            }
            off += de->rec_len;
        }
    }
    {
        u32 nb;
        struct ext2_dirent *nd;

        if (alloc_block(fs, &nb) != 0) {
            kfree(blk);
            return -1;
        }
        memset(blk, 0, fs->block_size);
        nd = (struct ext2_dirent *)blk;
        nd->inode = ino;
        nd->name_len = (u8)name_len;
        nd->file_type = type;
        nd->rec_len = (u16)fs->block_size;
        memcpy(nd->name, name, name_len);
        if (write_block(fs, nb, blk) != 0) {
            kfree(blk);
            return -1;
        }
        for (u32 b = 0; b < EXT2_INLINE_BLOCKS; b++) {
            if (dir.block[b])
                continue;
            dir.block[b] = nb;
            break;
        }
        if ((u64)dir.size + fs->block_size > 0xFFFFFFFFull) {
            kfree(blk);
            return -1;
        }
        dir.size += fs->block_size;
        dir.blocks = recount_blocks(fs, &dir);
        if (ext2_write_inode(fs, dir_ino, &dir) != 0) {
            kfree(blk);
            return -1;
        }
    }
    kfree(blk);
    return 0;
}

static int ext2_create(struct ext2_fs *fs, u32 dir_ino, const char *name,
                       u32 *out_ino, u8 type)
{
    struct ext2_inode node;
    u32 ino = 0;
    u32 exists = 0;

    if (!fs->dev || !name || !*name)
        return -1;
    if (ext2_lookup(fs, dir_ino, name, &exists, NULL) == 0) {
        *out_ino = exists;
        return 0;
    }
    if (alloc_inode(fs, &ino) != 0)
        return -1;
    memset(&node, 0, sizeof(node));
    node.mode = 0x8000 | 0644;
    node.links_count = 1;
    node.size = 0;
    if (ext2_write_inode(fs, ino, &node) != 0)
        return -1;
    if (dir_add_entry(fs, dir_ino, name, ino, type) != 0)
        return -1;
    *out_ino = ino;
    return 0;
}

static u32 count_indirect(struct ext2_fs *fs, u32 block, u32 depth)
{
    u8 *blk;
    u32 n = 0;
    u32 per = fs->block_size / 4;

    if (!block)
        return 0;
    blk = kmalloc(fs->block_size);
    if (!blk)
        return 0;
    if (read_block(fs, block, blk) != 0) {
        kfree(blk);
        return 0;
    }
    n = 1;
    for (u32 i = 0; i < per; i++) {
        u32 child = ((u32 *)blk)[i];

        if (!child)
            continue;
        n += (depth > 1) ? count_indirect(fs, child, depth - 1) : 1;
    }
    kfree(blk);
    return n;
}

/* Recount i_blocks for one inode through the filesystem that owns it.  Using
 * ext2_first() here read the indirect blocks through another mount's page
 * cache, which is never invalidated by writes made via this fs, so i_blocks
 * was computed from stale blocks (e2fsck: "i_blocks is 34, should be 8226").
 */
static u32 recount_blocks(struct ext2_fs *fs, const struct ext2_inode *node)
{
    u32 blocks = 0;

    if (!fs)
        return 0;
    for (u32 i = 0; i < EXT2_INLINE_BLOCKS; i++)
        if (node->block[i])
            blocks++;
    blocks += count_indirect(fs, node->block[12], 1);
    blocks += count_indirect(fs, node->block[13], 2);
    blocks += count_indirect(fs, node->block[14], 3);
    return blocks * (fs->block_size / BLKDEV_SECTOR);
}

int ext2_sync_all(void)
{
    int ret = 0;

    for (u32 i = 0; i < ext2_fs_count; i++) {
        if (!ext2_fs_tab[i].used)
            continue;
        if (sb_write(&ext2_fs_tab[i]) != 0)
            ret = -1;
    }
    return ret;
}

u32 ext2_recount_blocks(const void *inode_ptr)
{
    return recount_blocks(ext2_first(), inode_ptr);
}
