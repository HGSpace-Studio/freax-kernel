/* Minimal F2FS read-only driver: superblock, checkpoint NAT lookup, inode
 * blocks, direct data blocks, inline data and normal dentry blocks. */
#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/mm.h>
#include <freax/blkdev.h>
#include <freax/vfs.h>
#include <freax/errno.h>
#include <freax/fs.h>

#define F2FS_MAX_FS 2
#define F2FS_MAGIC 0xF2F52010u
#define F2FS_BLKSIZE 4096u
#define F2FS_NAT_ENTRIES 455u
#define F2FS_DENTRY_SLOTS 214u
#define F2FS_NAME_AREA (30u + F2FS_DENTRY_SLOTS * 11u)

struct f2fs_super {
    u32 magic;
    u16 major;
    u16 minor;
    u32 log_sectorsize;
    u32 log_sectors_per_block;
    u32 log_blocksize;
    u32 log_blocks_per_seg;
    u32 segs_per_sec;
    u32 secs_per_zone;
    u32 checksum_offset;
    u64 block_count;
    u32 section_count;
    u32 segment_count;
    u32 segment_count_ckpt;
    u32 segment_count_sit;
    u32 segment_count_nat;
    u32 segment_count_ssa;
    u32 segment_count_main;
    u32 segment0_blkaddr;
    u32 cp_blkaddr;
    u32 sit_blkaddr;
    u32 nat_blkaddr;
    u32 ssa_blkaddr;
    u32 main_blkaddr;
    u32 root_ino;
    u32 node_ino;
    u32 meta_ino;
} __packed;

struct f2fs_fs {
    struct blkdev *dev;
    u64 base_lba;
    u32 block_size;
    u32 nat_blkaddr;
    u32 main_blkaddr;
    u32 root_ino;
    u32 id;
    bool used;
    char mount[FS_PATH_MAX];
    struct vfs_ops ops;
};

static struct f2fs_fs f2fs_tab[F2FS_MAX_FS];
static u32 f2fs_count;

static u32 le32p(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) |
           ((u32)p[3] << 24);
}

static u64 le64p(const u8 *p)
{
    return (u64)le32p(p) | ((u64)le32p(p + 4) << 32);
}

static struct f2fs_fs *f2fs_of(const struct vfs_node *node)
{
    return node ? (struct f2fs_fs *)node->priv : NULL;
}

static int f2fs_read_block(struct f2fs_fs *fs, u32 block, void *buf)
{
    u32 sectors = fs->block_size / 512;

    if (!block)
        return -EIO;
    if (blkdev_read(fs->dev, fs->base_lba + (u64)block * sectors, sectors,
                    buf) != 0)
        return -EIO;
    return 0;
}

static int f2fs_nat_addr(struct f2fs_fs *fs, u32 nid, u32 *out)
{
    u8 *blk = kmalloc(fs->block_size);
    u32 block = fs->nat_blkaddr + nid / F2FS_NAT_ENTRIES;
    u32 off = (nid % F2FS_NAT_ENTRIES) * 9;
    int ret = -EIO;

    if (!blk)
        return -ENOMEM;
    if (f2fs_read_block(fs, block, blk) == 0) {
        *out = le32p(blk + off + 5);
        ret = *out ? 0 : -ENOENT;
    }
    kfree(blk);
    return ret;
}

static int f2fs_inode(struct f2fs_fs *fs, u32 nid, u8 **block_out)
{
    u32 addr = 0;
    u8 *blk;

    if (f2fs_nat_addr(fs, nid, &addr) != 0)
        return -ENOENT;
    blk = kmalloc(fs->block_size);
    if (!blk)
        return -ENOMEM;
    if (f2fs_read_block(fs, addr, blk) != 0) {
        kfree(blk);
        return -EIO;
    }
    *block_out = blk;
    return 0;
}

static int f2fs_inode_addr(struct f2fs_fs *fs, const u8 *inode, u32 index,
                           u32 *out)
{
    const u32 *addr = (const u32 *)(inode + 360);

    if (index >= 923)
        return -EIO;
    *out = addr[index];
    return *out ? 0 : -ENOENT;
}

static int f2fs_read_data(struct f2fs_fs *fs, const u8 *inode, u64 size,
                          void *buf, usize len, usize pos)
{
    u8 *tmp;
    usize done = 0;
    u8 inline_flags = inode[3];
    usize xoff = 360;

    if (pos >= size)
        return 0;
    if (len > size - pos)
        len = (usize)(size - pos);
    if ((inline_flags & 0x02) != 0) {
        if (inline_flags & 0x01) {
            u32 xlen = le32p(inode + xoff);

            xoff += 4 + xlen;
        }
        if (pos + len > fs->block_size - xoff)
            return -EIO;
        memcpy(buf, inode + xoff + pos, len);
        return (int)len;
    }
    tmp = kmalloc(fs->block_size);
    if (!tmp)
        return -ENOMEM;
    while (done < len) {
        u32 index = (u32)((pos + done) / fs->block_size);
        usize off = (pos + done) % fs->block_size;
        usize n = fs->block_size - off;
        u32 block = 0;

        if (n > len - done)
            n = len - done;
        if (f2fs_inode_addr(fs, inode, index, &block) != 0) {
            kfree(tmp);
            return -EIO;
        }
        if (f2fs_read_block(fs, block, tmp) != 0) {
            kfree(tmp);
            return -EIO;
        }
        memcpy((u8 *)buf + done, tmp + off, n);
        done += n;
    }
    kfree(tmp);
    return (int)done;
}

struct f2fs_dentry {
    u32 ino;
    u16 name_len;
    u8 type;
    char name[FS_NAME_MAX + 1];
};

static int f2fs_dir_entry(struct f2fs_fs *fs, const u8 *inode, u32 index,
                          struct f2fs_dentry *out)
{
    u8 *block;
    u32 seen = 0;
    u64 size = le64p(inode + 16);
    u32 blocks = (u32)((size + fs->block_size - 1) / fs->block_size);

    if (!size)
        return -ENOENT;
    if (blocks > 64)
        blocks = 64;
    block = kmalloc(fs->block_size);
    if (!block)
        return -ENOMEM;
    for (u32 b = 0; b < blocks; b++) {
        u32 data = 0;

        if (f2fs_inode_addr(fs, inode, b, &data) != 0)
            break;
        if (f2fs_read_block(fs, data, block) != 0) {
            kfree(block);
            return -EIO;
        }
        for (u32 i = 0; i < F2FS_DENTRY_SLOTS; i++) {
            const u8 *de = block + 30 + i * 11;
            u32 ino = le32p(de + 4);
            u16 nlen = (u16)(de[8] | (de[9] << 8));
            u8 type = de[10];

            if (!(block[i / 8] & (1u << (i % 8))) || !ino || !nlen)
                continue;
            if (seen++ != index)
                continue;
            out->ino = ino;
            out->name_len = nlen;
            out->type = type;
            if (nlen > FS_NAME_MAX)
                nlen = FS_NAME_MAX;
            memcpy(out->name, block + F2FS_NAME_AREA + i * 8, nlen);
            out->name[nlen] = 0;
            kfree(block);
            return 0;
        }
    }
    kfree(block);
    return -ENOENT;
}

static int f2fs_lookup(const struct vfs_node *dir, const char *name,
                       struct vfs_node *out)
{
    struct f2fs_fs *fs = f2fs_of(dir);
    u8 *inode;
    u32 index = 0;
    struct f2fs_dentry de;

    if (!fs || !name || !out)
        return -EINVAL;
    if (f2fs_inode(fs, dir->ino, &inode) != 0)
        return -ENOENT;
    while (f2fs_dir_entry(fs, inode, index++, &de) == 0) {
        if (strcmp(de.name, name))
            continue;
        memset(out, 0, sizeof(*out));
        out->priv = fs;
        out->ino = de.ino;
        out->type = de.type == 2 ? VFS_DIR : VFS_FILE;
        if (out->type == VFS_FILE) {
            u8 *child;

            if (f2fs_inode(fs, de.ino, &child) == 0) {
                out->size = le64p(child + 16);
                kfree(child);
            }
        }
        out->mode = out->type == VFS_DIR ? 0755 : 0644;
        snprintf(out->path, sizeof(out->path), "%s/%s",
                 strcmp(dir->path, "/") == 0 ? "" : dir->path, name);
        kfree(inode);
        return 0;
    }
    kfree(inode);
    return -ENOENT;
}

static int f2fs_readdir(const struct vfs_node *dir, u32 index, char *name,
                        u32 *type, struct vfs_node *out)
{
    struct f2fs_fs *fs = f2fs_of(dir);
    u8 *inode;
    struct f2fs_dentry de;

    (void)out;
    if (!fs || !name)
        return -EINVAL;
    if (f2fs_inode(fs, dir->ino, &inode) != 0)
        return -ENOENT;
    if (f2fs_dir_entry(fs, inode, index, &de) != 0) {
        kfree(inode);
        return -ENOENT;
    }
    kfree(inode);
    strlcpy(name, de.name, FS_NAME_MAX);
    if (type)
        *type = de.type == 2 ? FS_TYPE_DIR : FS_TYPE_FILE;
    return 0;
}

static int f2fs_vfs_read(const struct vfs_node *node, void *buf, usize len,
                         usize pos)
{
    struct f2fs_fs *fs = f2fs_of(node);
    u8 *inode;
    int ret;

    if (!fs)
        return -EINVAL;
    if (node->type == VFS_DIR)
        return -EISDIR;
    if (f2fs_inode(fs, node->ino, &inode) != 0)
        return -ENOENT;
    ret = f2fs_read_data(fs, inode, le64p(inode + 16), buf, len, pos);
    kfree(inode);
    return ret;
}

static int f2fs_vfs_statfs(const struct vfs_node *node,
                           struct freax_statfs *out)
{
    struct f2fs_fs *fs = f2fs_of(node);

    if (!fs || !out)
        return -EINVAL;
    memset(out, 0, sizeof(*out));
    out->type = 0xF2F5u;
    out->bsize = fs->block_size;
    out->frsize = fs->block_size;
    out->blocks = 0;
    out->bfree = 0;
    out->bavail = 0;
    out->namelen = 255;
    out->fsid = fs->id;
    return 0;
}

static const struct vfs_ops f2fs_vfs_ops = {
    .lookup = f2fs_lookup,
    .readdir = f2fs_readdir,
    .read = f2fs_vfs_read,
    .statfs = f2fs_vfs_statfs,
    .name = "f2fs",
};

static int f2fs_parse(struct f2fs_fs *fs, struct blkdev *dev, u64 base)
{
    u8 *sec = kmalloc(4096);
    struct f2fs_super sb;
    u32 log_blocksize;

    if (!sec)
        return -ENOMEM;
    if (blkdev_read(dev, base, 8, sec) != 0) {
        kfree(sec);
        return -EIO;
    }
    memcpy(&sb, sec + 1024, sizeof(sb));
    if (sb.magic != F2FS_MAGIC) {
        kfree(sec);
        return -EINVAL;
    }
    log_blocksize = sb.log_blocksize;
    if (log_blocksize < 9 || log_blocksize > 12) {
        kfree(sec);
        return -EINVAL;
    }
    fs->block_size = 1u << log_blocksize;
    fs->nat_blkaddr = sb.nat_blkaddr;
    fs->main_blkaddr = sb.main_blkaddr;
    fs->root_ino = sb.root_ino;
    fs->dev = dev;
    fs->base_lba = base;
    fs->used = true;
    kfree(sec);
    return 0;
}

static struct blkdev *f2fs_blkdev_name(const char *name)
{
    for (struct blkdev *dev = blkdev_first(); dev; dev = blkdev_next(dev))
        if (!strcmp(dev->name, name))
            return dev;
    return NULL;
}

static int f2fs_attach(struct blkdev *dev, u64 base, const char *mount)
{
    struct f2fs_fs *fs;
    struct vfs_node root;

    if (f2fs_count >= F2FS_MAX_FS || !dev || !mount)
        return -ENOSPC;
    fs = &f2fs_tab[f2fs_count];
    memset(fs, 0, sizeof(*fs));
    if (f2fs_parse(fs, dev, base) != 0)
        return -EINVAL;
    fs->ops = f2fs_vfs_ops;
    fs->id = f2fs_count;
    strlcpy(fs->mount, mount, sizeof(fs->mount));
    memset(&root, 0, sizeof(root));
    root.type = VFS_DIR;
    root.ino = fs->root_ino;
    root.mode = 0755;
    root.priv = fs;
    strlcpy(root.path, mount, sizeof(root.path));
    if (vfs_mount_add(mount, &fs->ops, &root) != 0) {
        fs->used = false;
        return -EBUSY;
    }
    f2fs_count++;
    pr_info("f2fs: mounted %s at %s blocks=%u root=%u\n", dev->name,
            mount, fs->block_size, fs->root_ino);
    return 0;
}

int f2fs_mount_scan(void)
{
    static const char *const prefixes[] = { "ata", "sd", "usb", "nvme" };
    u32 mounted = 0;

    for (u32 i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
        for (struct blkdev *dev = blkdev_first(); dev; dev = blkdev_next(dev)) {
            char path[16];

            if (strncmp(dev->name, prefixes[i], strlen(prefixes[i])))
                continue;
            if (mounted == 0)
                strlcpy(path, "/f2fs", sizeof(path));
            else
                snprintf(path, sizeof(path), "/f2fs%u", mounted + 1);
            if (f2fs_attach(dev, 0, path) == 0) {
                mounted++;
                if (mounted >= F2FS_MAX_FS)
                    return 0;
            }
        }
    }
    return mounted ? 0 : -1;
}

int f2fs_mount_dev(const char *name, const char *mount)
{
    struct blkdev *dev = f2fs_blkdev_name(name);

    if (!dev || !mount)
        return -ENODEV;
    return f2fs_attach(dev, 0, mount) == 0 ? 0 : -EINVAL;
}
