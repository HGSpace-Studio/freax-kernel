// SPDX-License-Identifier: Apache-2.0
// Freax VFS glue for the ported ISO 9660 / Rock Ridge / Joliet reader in
// fs/iso9660. Read-only, with symlinks and Rock Ridge continuation areas.
#include <stddef.h>
#include <stdint.h>

extern "C"
{
#include <freax/types.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/fs.h>
#include <freax/vfs.h>
}

struct blkdev;
struct blkdev_ops {
    int (*read)(struct blkdev *dev, u64 lba, u32 count, void *buf);
    int (*write)(struct blkdev *dev, u64 lba, u32 count, const void *buf);
    int (*flush)(struct blkdev *dev);
    u64 (*capacity)(struct blkdev *dev);
};
#define BLKDEV_NAME_LEN 16
#define BLKDEV_SECTOR 512
struct blkdev {
    char name[BLKDEV_NAME_LEN];
    const struct blkdev_ops *ops;
    u64 sectors;
    void *priv;
    struct blkdev *next;
};
struct spinlock {
    volatile u32 locked;
    const char *name;
    u32 irq_flags;
    void *klass;
};

extern "C"
{
void *kzalloc(usize size);
void kfree(void *ptr);
struct blkdev *blkdev_first(void);
struct blkdev *blkdev_next(struct blkdev *dev);
int blkdev_read(struct blkdev *dev, u64 lba, u32 count, void *buf);
u64 spin_lock_irqsave(struct spinlock *lock);
void spin_unlock_irqrestore(struct spinlock *lock, u64 flags);
int printk(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

#include "native.h"

namespace {

constexpr u32 ISO_MAX_FS = 4;
constexpr u32 ISO_NODE_CACHE = 512;

struct IsoIo {
    struct blkdev *dev;
    u64 bytes;
};

struct IsoFs;

struct IsoNode {
    IsoFs *fs;
    xjiso::Inode inode;
    bool used;
};

struct IsoFs {
    u32 id;
    struct blkdev *dev;
    u64 bytes;
    char mount[FS_PATH_MAX];
    IsoIo io;
    xjiso::Volume *volume;
    xjiso::Workspace *work;
    IsoNode *nodes;
    u32 node_count;
    char label[33];
    bool used;
    struct spinlock lock;
    struct vfs_ops ops;
};

static IsoFs iso_tab[ISO_MAX_FS];
static u32 iso_next_id;

static void iso_lock_init(IsoFs *fs)
{
    fs->lock.locked = 0;
    fs->lock.name = "iso9660";
    fs->lock.irq_flags = 0;
    fs->lock.klass = nullptr;
}

static bool iso_read_cb(void *context, uint64_t offset, void *output,
                        xjiso::Size length)
{
    IsoIo *io = static_cast<IsoIo *>(context);
    u8 *out = static_cast<u8 *>(output);

    if (!io || !io->dev || offset > io->bytes || length > io->bytes - offset)
        return false;
    while (length) {
        u32 within = (u32)(offset & (BLKDEV_SECTOR - 1));

        if (!within) {
            u64 sectors = length / BLKDEV_SECTOR;

            if (sectors) {
                if (sectors > 128)
                    sectors = 128;
                if (blkdev_read(io->dev, offset / BLKDEV_SECTOR,
                                (u32)sectors, out) != 0)
                    return false;
                usize bytes = (usize)sectors * BLKDEV_SECTOR;

                offset += bytes;
                out += bytes;
                length -= bytes;
                continue;
            }
        }
        u8 sector[BLKDEV_SECTOR];
        usize n = BLKDEV_SECTOR - within;

        if (n > length)
            n = length;
        if (blkdev_read(io->dev, offset / BLKDEV_SECTOR, 1, sector) != 0)
            return false;
        memcpy(out, sector + within, n);
        offset += n;
        out += n;
        length -= n;
    }
    return true;
}

static IsoFs *iso_of_node(const struct vfs_node *node)
{
    IsoNode *n = node ? static_cast<IsoNode *>(node->priv) : nullptr;

    return n ? n->fs : nullptr;
}

static IsoNode *iso_node_ref(const struct vfs_node *node)
{
    return node ? static_cast<IsoNode *>(node->priv) : nullptr;
}

static IsoNode *iso_alloc_node(IsoFs *fs, const xjiso::Inode &inode)
{
    for (u32 i = 0; i < fs->node_count; i++)
        if (fs->nodes[i].used && fs->nodes[i].inode.identifier == inode.identifier) {
            fs->nodes[i].inode = inode;
            return &fs->nodes[i];
        }
    if (fs->node_count >= ISO_NODE_CACHE)
        return nullptr;
    IsoNode *n = &fs->nodes[fs->node_count++];

    n->fs = fs;
    n->used = true;
    n->inode = inode;
    return n;
}

static void iso_join_path(const char *dir, const char *name, char *out,
                          usize cap)
{
    if (!dir || !dir[0]) {
        strlcpy(out, name ? name : "", cap);
    } else if (dir[0] == '/' && dir[1] == 0) {
        snprintf(out, cap, "/%s", name ? name : "");
    } else {
        snprintf(out, cap, "%s/%s", dir, name ? name : "");
    }
}

static void iso_fill_node(struct vfs_node *out, IsoFs *fs, IsoNode *node,
                          const char *path)
{
    memset(out, 0, sizeof(*out));
    out->ino = (u32)node->inode.identifier;
    out->dev = fs->id + 1;
    out->priv = node;
    out->size = node->inode.size;
    out->mode = node->inode.mode & 07777u;
    out->uid = node->inode.uid;
    out->gid = node->inode.gid;
    if (node->inode.directory)
        out->type = VFS_DIR;
    else if (node->inode.symlink)
        out->type = VFS_SYMLINK;
    else
        out->type = VFS_FILE;
    if (path)
        strlcpy(out->path, path, sizeof(out->path));
}

static int iso_lookup(const struct vfs_node *dir, const char *name,
                      struct vfs_node *out)
{
    IsoFs *fs = iso_of_node(dir);
    IsoNode *dn = iso_node_ref(dir);
    u64 flags;
    int error;

    if (!fs || !dn || !name || !out)
        return -EINVAL;
    if (!strcmp(name, ".")) {
        *out = *dir;
        return 0;
    }
    flags = spin_lock_irqsave(&fs->lock);
    xjiso::Entry entry;
    error = fs->volume->lookup(dn->inode, name, entry, *fs->work);
    if (!error) {
        IsoNode *node = iso_alloc_node(fs, entry.inode);

        if (!node) {
            error = -ENOMEM;
        } else {
            char path[FS_PATH_MAX];

            iso_join_path(dir->path, entry.name, path, sizeof(path));
            iso_fill_node(out, fs, node, path);
        }
    }
    spin_unlock_irqrestore(&fs->lock, flags);
    return error;
}

static int iso_readdir(const struct vfs_node *dir, u32 index, char *name,
                       u32 *type, struct vfs_node *out)
{
    IsoFs *fs = iso_of_node(dir);
    IsoNode *dn = iso_node_ref(dir);
    u64 flags;
    int error;

    (void)out;
    if (!fs || !dn || !name)
        return -EINVAL;
    flags = spin_lock_irqsave(&fs->lock);
    xjiso::Cursor cursor;
    error = fs->volume->cursor(dn->inode, cursor);
    u32 seen = 0;

    while (!error) {
        xjiso::Entry entry;
        int r = fs->volume->next(cursor, entry, *fs->work);

        if (r <= 0) {
            if (r == 0)
                error = -ENOENT;
            else
                error = r;
            break;
        }
        if (!strcmp(entry.name, ".") || !strcmp(entry.name, ".."))
            continue;
        if (seen == index) {
            strlcpy(name, entry.name, FS_NAME_MAX);
            if (type) {
                if (entry.inode.directory)
                    *type = VFS_DIR;
                else if (entry.inode.symlink)
                    *type = VFS_SYMLINK;
                else
                    *type = VFS_FILE;
            }
            error = 0;
            break;
        }
        seen++;
        if (seen > 200000u) {
            error = -ENAMETOOLONG;
            break;
        }
    }
    spin_unlock_irqrestore(&fs->lock, flags);
    return error;
}

static int iso_read(const struct vfs_node *node, void *buf, usize len,
                    usize pos)
{
    IsoFs *fs = iso_of_node(node);
    IsoNode *in = iso_node_ref(node);
    u64 flags;
    int error;

    if (!fs || !in)
        return -EINVAL;
    if (node->type == VFS_DIR)
        return -EISDIR;
    if (len > 0x7fffffffU)
        len = 0x7fffffffU;
    flags = spin_lock_irqsave(&fs->lock);
    xjiso::Size completed = 0;

    error = fs->volume->read(in->inode, pos, buf, len, completed, *fs->work);
    if (!error)
        error = (int)completed;
    spin_unlock_irqrestore(&fs->lock, flags);
    return error;
}

static int iso_readlink(const struct vfs_node *node, char *buf, usize cap)
{
    IsoFs *fs = iso_of_node(node);
    IsoNode *in = iso_node_ref(node);
    u64 flags;
    int error;

    if (!fs || !in || !buf || !cap)
        return -EINVAL;
    if (!in->inode.symlink)
        return -EINVAL;
    flags = spin_lock_irqsave(&fs->lock);
    xjiso::Size completed = 0;

    error = fs->volume->readlink(in->inode, buf, cap, completed, *fs->work);
    if (!error)
        error = (int)completed;
    spin_unlock_irqrestore(&fs->lock, flags);
    return error;
}

static int iso_statfs(const struct vfs_node *node, struct freax_statfs *out)
{
    IsoFs *fs = iso_of_node(node);

    if (!fs || !out)
        return -EINVAL;
    memset(out, 0, sizeof(*out));
    out->type = 0x9660u;
    out->bsize = xjiso::Sector;
    out->frsize = xjiso::Sector;
    out->blocks = fs->volume->volume_bytes() / xjiso::Sector;
    out->bfree = 0;
    out->bavail = 0;
    out->namelen = 255;
    out->fsid = fs->id;
    return 0;
}

static int iso_get_time(const struct vfs_node *node, u64 *atime, u64 *mtime,
                        u64 *ctime)
{
    IsoFs *fs = iso_of_node(node);
    IsoNode *in = iso_node_ref(node);

    if (!fs || !in)
        return -EINVAL;
    if (atime)
        *atime = in->inode.accessed;
    if (mtime)
        *mtime = in->inode.modified;
    if (ctime)
        *ctime = in->inode.changed;
    return 0;
}

static void iso_init_ops(struct vfs_ops *ops)
{
    memset(ops, 0, sizeof(*ops));
    ops->lookup = iso_lookup;
    ops->readdir = iso_readdir;
    ops->read = iso_read;
    ops->readlink = iso_readlink;
    ops->statfs = iso_statfs;
    ops->get_time = iso_get_time;
}

static struct blkdev *iso_find_dev(const char *name)
{
    for (struct blkdev *dev = blkdev_first(); dev; dev = blkdev_next(dev))
        if (!strcmp(dev->name, name))
            return dev;
    return nullptr;
}

static bool iso_probe(struct blkdev *dev)
{
    u8 sec[xjiso::Sector];

    if (!dev || dev->sectors < xjiso::Sector / BLKDEV_SECTOR * 18)
        return false;
    if (blkdev_read(dev, (16 * xjiso::Sector) / BLKDEV_SECTOR,
                    xjiso::Sector / BLKDEV_SECTOR, sec) != 0)
        return false;
    return memcmp(sec + 1, "CD001", 5) == 0 && sec[0] == 1;
}

static void iso_read_label(struct blkdev *dev, char *out, usize cap)
{
    u8 sec[xjiso::Sector];

    if (!out || !cap)
        return;
    out[0] = 0;
    if (blkdev_read(dev, (16 * xjiso::Sector) / BLKDEV_SECTOR,
                    xjiso::Sector / BLKDEV_SECTOR, sec) != 0)
        return;
    usize n = 32;

    if (n >= cap)
        n = cap - 1;
    memcpy(out, sec + 40, n);
    out[n] = 0;
    while (n > 0 && out[n - 1] == ' ')
        out[--n] = 0;
}

static int iso_attach(struct blkdev *dev, const char *mount)
{
    IsoFs *fs = nullptr;
    struct vfs_node root;
    int error;

    if (!dev || !mount)
        return -EINVAL;
    if (!iso_probe(dev))
        return -EINVAL;
    for (u32 i = 0; i < ISO_MAX_FS; i++)
        if (!iso_tab[i].used) {
            fs = &iso_tab[i];
            break;
        }
    if (!fs)
        return -ENOSPC;
    for (u32 i = 0; i < ISO_MAX_FS; i++)
        if (iso_tab[i].used && iso_tab[i].dev == dev)
            return -EBUSY;
    memset(fs, 0, sizeof(*fs));
    iso_lock_init(fs);
    fs->id = iso_next_id;
    fs->dev = dev;
    fs->bytes = dev->sectors * BLKDEV_SECTOR;
    fs->io.dev = dev;
    fs->io.bytes = fs->bytes;
    strlcpy(fs->mount, mount, sizeof(fs->mount));
    iso_init_ops(&fs->ops);
    iso_read_label(dev, fs->label, sizeof(fs->label));
    fs->volume = static_cast<xjiso::Volume *>(kzalloc(sizeof(xjiso::Volume)));
    fs->work = static_cast<xjiso::Workspace *>(
        kzalloc(sizeof(xjiso::Workspace)));
    fs->nodes = static_cast<IsoNode *>(
        kzalloc(sizeof(IsoNode) * ISO_NODE_CACHE));
    if (!fs->volume || !fs->work || !fs->nodes) {
        error = -ENOMEM;
        goto fail;
    }
    error = fs->volume->mount(iso_read_cb, &fs->io, fs->bytes, *fs->work);
    if (error)
        goto fail;
    {
        xjiso::Inode root_inode = fs->volume->root();
        IsoNode *root_node = iso_alloc_node(fs, root_inode);

        if (!root_node) {
            error = -ENOMEM;
            goto fail;
        }
        iso_fill_node(&root, fs, root_node, mount);
        root.type = VFS_DIR;
        root.mode = 0555;
        if (vfs_mount_add(mount, &fs->ops, &root) != 0) {
            error = -EBUSY;
            goto fail;
        }
    }
    fs->used = true;
    iso_next_id++;
    printk("<6>iso9660: mounted %s at %s rr=%s label=%s\n", dev->name, mount,
           fs->volume->rock_ridge() ? "yes" : "no",
           fs->label[0] ? fs->label : "-");
    return 0;
fail:
    if (fs->nodes)
        kfree(fs->nodes);
    if (fs->work)
        kfree(fs->work);
    if (fs->volume)
        kfree(fs->volume);
    memset(fs, 0, sizeof(*fs));
    return error ? error : -EIO;
}

} // namespace

extern "C" int iso9660_mount_scan(void)
{
    u32 mounted = 0;

    for (struct blkdev *dev = blkdev_first(); dev; dev = blkdev_next(dev)) {
        char path[16];
        bool already = false;

        for (u32 i = 0; i < ISO_MAX_FS; i++)
            if (iso_tab[i].used && iso_tab[i].dev == dev)
                already = true;
        if (already)
            continue;
        if (mounted == 0)
            strlcpy(path, "/iso", sizeof(path));
        else
            snprintf(path, sizeof(path), "/iso%u", mounted + 1);
        if (iso_attach(dev, path) == 0)
            mounted++;
    }
    return mounted ? 0 : -1;
}

extern "C" int iso9660_mount_dev(const char *name, const char *mount)
{
    struct blkdev *dev;

    if (!name || !mount)
        return -EINVAL;
    dev = iso_find_dev(name);
    if (!dev)
        return -ENODEV;
    return iso_attach(dev, mount) == 0 ? 0 : -EINVAL;
}

extern "C" int iso9660_umount(const char *mount)
{
    if (!mount)
        return -EINVAL;
    for (u32 i = 0; i < ISO_MAX_FS; i++) {
        IsoFs *fs = &iso_tab[i];

        if (!fs->used || strcmp(fs->mount, mount))
            continue;
        if (vfs_mount_remove(mount) != 0)
            return -EBUSY;
        if (fs->nodes)
            kfree(fs->nodes);
        if (fs->work)
            kfree(fs->work);
        if (fs->volume)
            kfree(fs->volume);
        memset(fs, 0, sizeof(*fs));
        return 0;
    }
    return -ENOENT;
}
