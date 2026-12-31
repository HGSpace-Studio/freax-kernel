// SPDX-License-Identifier: Apache-2.0
// Freax VFS glue for the ported ext4 driver in fs/ext4.
// The native parser, journaled writer, attributes, xattr and formatter are
// kept intact; this file supplies Freax block I/O, node mapping and locking.
#include <stddef.h>
#include <stdint.h>

extern "C"
{
#include <freax/types.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/fs.h>
#include <freax/vfs.h>
#include <freax/time.h>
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
int blkdev_write(struct blkdev *dev, u64 lba, u32 count, const void *buf);
int blkdev_flush(struct blkdev *dev);
u64 spin_lock_irqsave(struct spinlock *lock);
void spin_unlock_irqrestore(struct spinlock *lock, u64 flags);
int printk(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

#include "native.h"
#include "write.h"
#include "attributes.h"
#include "format.h"

namespace {

constexpr u32 EXT4_MAX_MOUNTS = 8;
constexpr u16 EXT4_MAGIC = 0xef53;
constexpr u32 EXT4_ROOT_INO = 2;
constexpr u16 EXT4_TYPE_MASK = 0170000;
constexpr u16 EXT4_TYPE_DIR = 0040000;
constexpr u16 EXT4_TYPE_LINK = 0120000;

struct Ext4Io {
    struct blkdev *dev;
    u64 base_lba;
    u64 bytes;
};

struct Ext4Fs {
    u32 id;
    struct blkdev *dev;
    u64 base_lba;
    u64 bytes;
    char mount[FS_PATH_MAX];
    Ext4Io io;
    xjext4::Volume *volume;
    xjext4::WriteSession *writer;
    xjext4::WriteWorkspace *work;
    void *storage;
    usize storage_bytes;
    bool writable;
    bool io_failed;
    bool used;
    struct spinlock lock;
    struct vfs_ops ops;
};

static Ext4Fs ext4_tab[EXT4_MAX_MOUNTS];
static u32 ext4_next_id;

static void ext4_lock_init(Ext4Fs *fs)
{
    fs->lock.locked = 0;
    fs->lock.name = "ext4";
    fs->lock.irq_flags = 0;
    fs->lock.klass = nullptr;
}

static u64 ext4_lock(Ext4Fs *fs)
{
    return spin_lock_irqsave(&fs->lock);
}

static void ext4_unlock(Ext4Fs *fs, u64 flags)
{
    spin_unlock_irqrestore(&fs->lock, flags);
}

static bool ext4_io_read(void *context, uint64_t offset, void *output,
                         xjext4::Size length)
{
    Ext4Io *io = static_cast<Ext4Io *>(context);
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
                if (blkdev_read(io->dev, io->base_lba + offset / BLKDEV_SECTOR,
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
        if (blkdev_read(io->dev, io->base_lba + offset / BLKDEV_SECTOR, 1,
                        sector) != 0)
            return false;
        memcpy(out, sector + within, n);
        offset += n;
        out += n;
        length -= n;
    }
    return true;
}

static bool ext4_io_write(void *context, uint64_t offset, const void *input,
                          xjext4::Size length)
{
    Ext4Io *io = static_cast<Ext4Io *>(context);
    const u8 *in = static_cast<const u8 *>(input);

    if (!io || !io->dev || offset > io->bytes || length > io->bytes - offset)
        return false;
    while (length) {
        u32 within = (u32)(offset & (BLKDEV_SECTOR - 1));

        if (!within) {
            u64 sectors = length / BLKDEV_SECTOR;

            if (sectors) {
                if (sectors > 128)
                    sectors = 128;
                if (blkdev_write(io->dev, io->base_lba + offset / BLKDEV_SECTOR,
                                 (u32)sectors, in) != 0)
                    return false;
                usize bytes = (usize)sectors * BLKDEV_SECTOR;

                offset += bytes;
                in += bytes;
                length -= bytes;
                continue;
            }
        }
        u8 sector[BLKDEV_SECTOR];
        usize n = BLKDEV_SECTOR - within;

        if (n > length)
            n = length;
        if (blkdev_read(io->dev, io->base_lba + offset / BLKDEV_SECTOR, 1,
                        sector) != 0)
            return false;
        memcpy(sector + within, in, n);
        if (blkdev_write(io->dev, io->base_lba + offset / BLKDEV_SECTOR, 1,
                         sector) != 0)
            return false;
        offset += n;
        in += n;
        length -= n;
    }
    return true;
}

static bool ext4_io_flush(void *context)
{
    Ext4Io *io = static_cast<Ext4Io *>(context);

    return io && io->dev && blkdev_flush(io->dev) == 0;
}

static Ext4Fs *ext4_of(const struct vfs_node *node)
{
    return node ? static_cast<Ext4Fs *>(node->priv) : nullptr;
}

static const xjext4::Volume &ext4_view(Ext4Fs *fs)
{
    if (fs->writer)
        return fs->writer->view();
    return *fs->volume;
}

static u64 ext4_now(void)
{
    return time_wall_unix();
}

static void ext4_join_path(const char *dir, const char *name, char *out,
                           usize cap)
{
    if (!out || !cap)
        return;
    if (!dir || !dir[0]) {
        strlcpy(out, name ? name : "", cap);
        return;
    }
    if (dir[0] == '/' && dir[1] == 0)
        snprintf(out, cap, "/%s", name ? name : "");
    else
        snprintf(out, cap, "%s/%s", dir, name ? name : "");
}

static void ext4_fill_node(struct vfs_node *out, Ext4Fs *fs,
                           const xjext4::Inode &inode, const char *path)
{
    u16 type = inode.mode & EXT4_TYPE_MASK;

    memset(out, 0, sizeof(*out));
    out->ino = inode.number;
    out->dev = fs->id + 1;
    out->priv = fs;
    out->size = inode.size;
    out->mode = inode.mode & 07777u;
    out->uid = inode.uid;
    out->gid = inode.gid;
    if (type == EXT4_TYPE_DIR)
        out->type = VFS_DIR;
    else if (type == EXT4_TYPE_LINK)
        out->type = VFS_SYMLINK;
    else
        out->type = VFS_FILE;
    if (path)
        strlcpy(out->path, path, sizeof(out->path));
}

struct Ext4ReaddirCtx {
    u32 index;
    u32 target;
    char *name;
    u32 *type;
    bool found;
};

static int ext4_readdir_visitor(void *context, const char *name,
                                uint32_t number, uint8_t type)
{
    Ext4ReaddirCtx *ctx = static_cast<Ext4ReaddirCtx *>(context);

    (void)number;
    if (!name || !strcmp(name, ".") || !strcmp(name, ".."))
        return 0;
    if (ctx->index == ctx->target) {
        strlcpy(ctx->name, name, FS_NAME_MAX);
        if (ctx->type) {
            if (type == 2)
                *ctx->type = VFS_DIR;
            else if (type == 7)
                *ctx->type = VFS_SYMLINK;
            else
                *ctx->type = VFS_FILE;
        }
        ctx->found = true;
        return 1;
    }
    ctx->index++;
    return 0;
}

static int ext4_lookup(const struct vfs_node *dir, const char *name,
                       struct vfs_node *out)
{
    Ext4Fs *fs = ext4_of(dir);
    u64 flags;
    int error;

    if (!fs || !name || !*name || !out)
        return -EINVAL;
    if (!strcmp(name, ".")) {
        *out = *dir;
        return 0;
    }
    flags = ext4_lock(fs);
    if (fs->io_failed) {
        ext4_unlock(fs, flags);
        return -EIO;
    }
    xjext4::Inode parent;
    error = ext4_view(fs).read_inode(dir->ino, parent);
    if (!error) {
        xjext4::Inode child;

        error = ext4_view(fs).lookup(parent, name, child);
        if (!error) {
            char path[FS_PATH_MAX];

            ext4_join_path(dir->path, name, path, sizeof(path));
            ext4_fill_node(out, fs, child, path);
        }
    }
    ext4_unlock(fs, flags);
    return error;
}

static int ext4_readdir(const struct vfs_node *dir, u32 index, char *name,
                        u32 *type, struct vfs_node *out)
{
    Ext4Fs *fs = ext4_of(dir);
    u64 flags;
    int error;

    (void)out;
    if (!fs || !name)
        return -EINVAL;
    flags = ext4_lock(fs);
    if (fs->io_failed) {
        ext4_unlock(fs, flags);
        return -EIO;
    }
    xjext4::Inode directory;
    error = ext4_view(fs).read_inode(dir->ino, directory);
    if (!error) {
        Ext4ReaddirCtx ctx = {0, index, name, type, false};

        error = ext4_view(fs).list_directory(directory, ext4_readdir_visitor,
                                             &ctx);
        if (!error && !ctx.found)
            error = -ENOENT;
    }
    ext4_unlock(fs, flags);
    return error;
}

static int ext4_read(const struct vfs_node *node, void *buf, usize len,
                     usize pos)
{
    Ext4Fs *fs = ext4_of(node);
    u64 flags;
    int error;

    if (!fs || (!buf && len))
        return -EINVAL;
    if (len > 0x7fffffffU)
        len = 0x7fffffffU;
    flags = ext4_lock(fs);
    if (fs->io_failed) {
        ext4_unlock(fs, flags);
        return -EIO;
    }
    xjext4::Inode inode;
    error = ext4_view(fs).read_inode(node->ino, inode);
    if (!error) {
        xjext4::Size completed = 0;

        error = ext4_view(fs).read(inode, pos, buf, len, completed, 1);
        if (!error)
            error = (int)completed;
    }
    ext4_unlock(fs, flags);
    return error;
}

static int ext4_readlink(const struct vfs_node *node, char *buf, usize cap)
{
    Ext4Fs *fs = ext4_of(node);
    u64 flags;
    int error;

    if (!fs || !buf || !cap)
        return -EINVAL;
    flags = ext4_lock(fs);
    xjext4::Inode inode;
    error = ext4_view(fs).read_inode(node->ino, inode);
    if (!error) {
        xjext4::Size completed = 0;
        usize want = cap - 1;

        error = ext4_view(fs).read(inode, 0, buf, want, completed, 1);
        if (!error) {
            buf[completed] = 0;
            error = (int)completed;
        }
    }
    ext4_unlock(fs, flags);
    return error;
}

static int ext4_write(const struct vfs_node *node, const void *buf, usize len,
                      usize pos)
{
    Ext4Fs *fs = ext4_of(node);
    u64 flags;
    int error = 0;
    usize done = 0;

    if (!fs || (!buf && len))
        return -EINVAL;
    if (node->type == VFS_DIR)
        return -EISDIR;
    if (node->type == VFS_SYMLINK)
        return -EINVAL;
    if (!fs->writable)
        return -EROFS;
    if (!fs->writer)
        return -EOPNOTSUPP;
    flags = ext4_lock(fs);
    if (fs->io_failed || fs->writer->failed()) {
        ext4_unlock(fs, flags);
        return -EIO;
    }
    while (done < len) {
        usize chunk = len - done;
        xjext4::Size completed = 0;

        if (chunk > 256 * 1024)
            chunk = 256 * 1024;
        error = fs->writer->pwrite(node->ino, pos + done,
                                   static_cast<const u8 *>(buf) + done, chunk,
                                   ext4_now(), completed);
        if (completed) {
            done += (usize)completed;
            if (error)
                break;
            continue;
        }
        if (error)
            break;
        error = -EIO;
        break;
    }
    if (fs->writer->failed())
        fs->io_failed = true;
    ext4_unlock(fs, flags);
    if (error && done)
        return (int)done;
    return error ? error : (int)done;
}

static int ext4_create_common(const struct vfs_node *dir, const char *name,
                              u32 mode, struct vfs_node *out, bool is_dir)
{
    Ext4Fs *fs = ext4_of(dir);
    u64 flags;
    int error;

    if (!fs || !name || !*name || !out)
        return -EINVAL;
    if (!fs->writable)
        return -EROFS;
    if (!fs->writer)
        return -EOPNOTSUPP;
    flags = ext4_lock(fs);
    if (fs->io_failed || fs->writer->failed()) {
        ext4_unlock(fs, flags);
        return -EIO;
    }
    xjext4::Inode parent;
    error = ext4_view(fs).read_inode(dir->ino, parent);
    if (!error) {
        u16 full = (u16)((is_dir ? EXT4_TYPE_DIR : 0100000) |
                         (mode & 07777u));
        xjext4::Inode created;

        error = fs->writer->create(parent.number, name, full, 0, 0,
                                   ext4_now(), created);
        if (!error) {
            char path[FS_PATH_MAX];

            ext4_join_path(dir->path, name, path, sizeof(path));
            ext4_fill_node(out, fs, created, path);
        }
    }
    if (fs->writer->failed())
        fs->io_failed = true;
    ext4_unlock(fs, flags);
    return error;
}

static int ext4_create(const struct vfs_node *dir, const char *name, u32 mode,
                       struct vfs_node *out)
{
    return ext4_create_common(dir, name, mode, out, false);
}

static int ext4_mkdir(const struct vfs_node *dir, const char *name, u32 mode,
                      struct vfs_node *out)
{
    return ext4_create_common(dir, name, mode, out, true);
}

static int ext4_unlink(const struct vfs_node *dir, const char *name)
{
    Ext4Fs *fs = ext4_of(dir);
    u64 flags;
    int error;

    if (!fs || !name || !*name)
        return -EINVAL;
    if (!fs->writable)
        return -EROFS;
    if (!fs->writer)
        return -EOPNOTSUPP;
    flags = ext4_lock(fs);
    if (fs->io_failed || fs->writer->failed()) {
        ext4_unlock(fs, flags);
        return -EIO;
    }
    xjext4::Inode parent;
    error = ext4_view(fs).read_inode(dir->ino, parent);
    if (!error)
        error = fs->writer->unlink(parent.number, name, ext4_now(), false);
    if (fs->writer->failed())
        fs->io_failed = true;
    ext4_unlock(fs, flags);
    return error;
}

static int ext4_rename(const struct vfs_node *olddir, const char *oldname,
                       const struct vfs_node *newdir, const char *newname)
{
    Ext4Fs *fs = ext4_of(olddir);
    u64 flags;
    int error;

    if (!fs || fs != ext4_of(newdir) || !oldname || !newname)
        return -EXDEV;
    if (!fs->writable)
        return -EROFS;
    if (!fs->writer)
        return -EOPNOTSUPP;
    flags = ext4_lock(fs);
    if (fs->io_failed || fs->writer->failed()) {
        ext4_unlock(fs, flags);
        return -EIO;
    }
    error = fs->writer->rename(olddir->ino, oldname, newdir->ino, newname,
                               ext4_now(), false);
    if (fs->writer->failed())
        fs->io_failed = true;
    ext4_unlock(fs, flags);
    return error;
}

static int ext4_link(const struct vfs_node *oldnode,
                     const struct vfs_node *newdir, const char *newname)
{
    Ext4Fs *fs = ext4_of(newdir);
    u64 flags;
    int error;

    if (!fs || fs != ext4_of(oldnode) || !newname || !*newname)
        return -EXDEV;
    if (!fs->writable)
        return -EROFS;
    if (!fs->writer)
        return -EOPNOTSUPP;
    flags = ext4_lock(fs);
    if (fs->io_failed || fs->writer->failed()) {
        ext4_unlock(fs, flags);
        return -EIO;
    }
    error = fs->writer->link(newdir->ino, newname, oldnode->ino, ext4_now());
    if (fs->writer->failed())
        fs->io_failed = true;
    ext4_unlock(fs, flags);
    return error;
}

static int ext4_symlink(const struct vfs_node *dir, const char *name,
                        const char *target, struct vfs_node *out)
{
    Ext4Fs *fs = ext4_of(dir);
    u64 flags;
    int error;

    if (!fs || !name || !target || !*name)
        return -EINVAL;
    if (!fs->writable)
        return -EROFS;
    if (!fs->writer)
        return -EOPNOTSUPP;
    flags = ext4_lock(fs);
    if (fs->io_failed || fs->writer->failed()) {
        ext4_unlock(fs, flags);
        return -EIO;
    }
    xjext4::Inode created;
    error = fs->writer->symlink(dir->ino, name, target, 0, 0, ext4_now(),
                                created);
    if (!error && out) {
        char path[FS_PATH_MAX];

        ext4_join_path(dir->path, name, path, sizeof(path));
        ext4_fill_node(out, fs, created, path);
    }
    if (fs->writer->failed())
        fs->io_failed = true;
    ext4_unlock(fs, flags);
    return error;
}

static int ext4_vfs_truncate(const struct vfs_node *node, usize size)
{
    Ext4Fs *fs = ext4_of(node);
    u64 flags;
    int error;

    if (!fs)
        return -EINVAL;
    if (node->type == VFS_DIR)
        return -EISDIR;
    if (!fs->writable)
        return -EROFS;
    if (!fs->writer)
        return -EOPNOTSUPP;
    flags = ext4_lock(fs);
    if (fs->io_failed || fs->writer->failed()) {
        ext4_unlock(fs, flags);
        return -EIO;
    }
    error = fs->writer->truncate(node->ino, size, ext4_now());
    if (fs->writer->failed())
        fs->io_failed = true;
    ext4_unlock(fs, flags);
    return error;
}

static int ext4_fsync(const struct vfs_node *node)
{
    Ext4Fs *fs = ext4_of(node);
    u64 flags;
    int error = 0;

    if (!fs)
        return -EINVAL;
    if (!fs->writer)
        return 0;
    flags = ext4_lock(fs);
    if (fs->io_failed)
        error = -EIO;
    else
        error = fs->writer->sync();
    if (fs->writer->failed())
        fs->io_failed = true;
    ext4_unlock(fs, flags);
    return error;
}

static int ext4_set_meta(const struct vfs_node *node, u32 mode, u32 uid,
                         u32 gid)
{
    Ext4Fs *fs = ext4_of(node);
    u64 flags;
    int error;
    xjext4::AttributeUpdate upd = {};

    if (!fs)
        return -EINVAL;
    if (!fs->writable)
        return -EROFS;
    if (!fs->writer)
        return -EOPNOTSUPP;
    upd.mask = xjext4::kAttributeMode | xjext4::kAttributeUid |
               xjext4::kAttributeGid;
    upd.mode = (u16)mode;
    upd.uid = uid;
    upd.gid = gid;
    flags = ext4_lock(fs);
    if (fs->io_failed || fs->writer->failed()) {
        ext4_unlock(fs, flags);
        return -EIO;
    }
    error = fs->writer->set_attributes(node->ino, upd, ext4_now());
    if (fs->writer->failed())
        fs->io_failed = true;
    ext4_unlock(fs, flags);
    return error;
}

static int ext4_get_time(const struct vfs_node *node, u64 *atime, u64 *mtime,
                         u64 *ctime)
{
    Ext4Fs *fs = ext4_of(node);
    u64 flags;
    int error;

    if (!fs)
        return -EINVAL;
    flags = ext4_lock(fs);
    xjext4::Inode inode;
    error = ext4_view(fs).read_inode(node->ino, inode);
    if (!error) {
        if (atime)
            *atime = inode.atime;
        if (mtime)
            *mtime = inode.mtime;
        if (ctime)
            *ctime = inode.ctime;
    }
    ext4_unlock(fs, flags);
    return error;
}

static int ext4_set_time(const struct vfs_node *node, u64 atime, u64 mtime)
{
    Ext4Fs *fs = ext4_of(node);
    u64 flags;
    int error;
    xjext4::AttributeUpdate upd = {};

    if (!fs)
        return -EINVAL;
    if (!fs->writable)
        return -EROFS;
    if (!fs->writer)
        return -EOPNOTSUPP;
    upd.mask = xjext4::kAttributeAtime | xjext4::kAttributeMtime;
    upd.atime_seconds = (int64_t)atime;
    upd.mtime_seconds = (int64_t)mtime;
    flags = ext4_lock(fs);
    if (fs->io_failed || fs->writer->failed()) {
        ext4_unlock(fs, flags);
        return -EIO;
    }
    error = fs->writer->set_attributes(node->ino, upd, ext4_now());
    if (fs->writer->failed())
        fs->io_failed = true;
    ext4_unlock(fs, flags);
    return error;
}

static int ext4_statfs(const struct vfs_node *node, struct freax_statfs *out)
{
    Ext4Fs *fs = ext4_of(node);

    if (!fs || !out)
        return -EINVAL;
    const xjext4::Volume &view = ext4_view(fs);
    memset(out, 0, sizeof(*out));
    out->type = 0xef53u;
    out->bsize = view.block_size();
    out->frsize = view.block_size();
    out->blocks = view.blocks_count();
    out->bfree = view.free_blocks();
    out->bavail = view.free_blocks();
    out->files = view.inodes_count();
    out->ffree = view.free_inodes();
    out->namelen = 255;
    out->fsid = fs->id;
    return 0;
}

static void ext4_init_ops(struct vfs_ops *ops)
{
    memset(ops, 0, sizeof(*ops));
    ops->lookup = ext4_lookup;
    ops->readdir = ext4_readdir;
    ops->read = ext4_read;
    ops->write = ext4_write;
    ops->create = ext4_create;
    ops->mkdir = ext4_mkdir;
    ops->unlink = ext4_unlink;
    ops->rmdir = ext4_unlink;
    ops->set_meta = ext4_set_meta;
    ops->fsync = ext4_fsync;
    ops->truncate = ext4_vfs_truncate;
    ops->statfs = ext4_statfs;
    ops->symlink = ext4_symlink;
    ops->readlink = ext4_readlink;
    ops->link = ext4_link;
    ops->rename = ext4_rename;
    ops->get_time = ext4_get_time;
    ops->set_time = ext4_set_time;
}

static struct blkdev *ext4_find_dev(const char *name)
{
    for (struct blkdev *dev = blkdev_first(); dev; dev = blkdev_next(dev))
        if (!strcmp(dev->name, name))
            return dev;
    return nullptr;
}

static bool ext4_probe(struct blkdev *dev, u64 base_lba)
{
    u8 sec[1024];
    u16 magic;

    if (!dev || base_lba >= dev->sectors || dev->sectors - base_lba < 3)
        return false;
    if (blkdev_read(dev, base_lba + 2, 2, sec) != 0)
        return false;
    magic = (u16)(sec[56] | ((u16)sec[57] << 8));
    return magic == EXT4_MAGIC;
}


static int ext4_mount_common(const char *name, u64 base_lba,
                             const char *mount, bool allow_rw)
{
    struct blkdev *dev;
    Ext4Fs *fs = nullptr;
    struct vfs_node root;
    int error = -ENOMEM;

    if (!name || !mount)
        return -EINVAL;
    dev = ext4_find_dev(name);
    if (!dev)
        return -ENODEV;
    if (!ext4_probe(dev, base_lba))
        return -EINVAL;
    for (u32 i = 0; i < EXT4_MAX_MOUNTS; i++)
        if (!ext4_tab[i].used) {
            fs = &ext4_tab[i];
            break;
        }
    if (!fs)
        return -ENOSPC;
    memset(fs, 0, sizeof(*fs));
    ext4_lock_init(fs);
    fs->id = ext4_next_id;
    fs->dev = dev;
    fs->base_lba = base_lba;
    fs->bytes = (dev->sectors - base_lba) * BLKDEV_SECTOR;
    fs->io.dev = dev;
    fs->io.base_lba = base_lba;
    fs->io.bytes = fs->bytes;
    strlcpy(fs->mount, mount, sizeof(fs->mount));
    ext4_init_ops(&fs->ops);

    bool mounted = false;
    if (allow_rw && dev->ops && dev->ops->write && dev->ops->flush) {
        xjext4::WriteDevice wd = {};
        wd.read = ext4_io_read;
        wd.write = ext4_io_write;
        wd.flush = ext4_io_flush;
        wd.context = &fs->io;
        wd.bytes = fs->bytes;
        wd.performance = nullptr;
        xjext4::Size storage_bytes = 0;
        error = xjext4::WriteSession::storage_size(wd, storage_bytes);
        if (!error) {
            fs->writer = static_cast<xjext4::WriteSession *>(
                kzalloc(sizeof(xjext4::WriteSession)));
            fs->work = static_cast<xjext4::WriteWorkspace *>(
                kzalloc(sizeof(xjext4::WriteWorkspace)));
            if (storage_bytes) {
                if (storage_bytes > (1024 * 1024 * 4)) {
                    error = -ENOMEM;
                } else {
                    fs->storage = kzalloc(storage_bytes);
                    if (!fs->storage)
                        error = -ENOMEM;
                    else
                        fs->storage_bytes = storage_bytes;
                }
            }
            if (!error && (!fs->writer || !fs->work))
                error = -ENOMEM;
            if (!error) {
                xjext4::WriteStorage storage = {fs->storage,
                                                fs->storage_bytes};
                error = fs->writer->open(wd, *fs->work, nullptr, nullptr,
                                         fs->storage ? &storage : nullptr,
                                         xjext4::Journal::kMaximumUpdates);
                if (!error) {
                    fs->writer->enable_large_writes();
                    fs->writable = true;
                    mounted = true;
                }
            }
        }
        if (!mounted) {
            if (fs->writer) {
                kfree(fs->writer);
                fs->writer = nullptr;
            }
            if (fs->work) {
                kfree(fs->work);
                fs->work = nullptr;
            }
            if (fs->storage) {
                kfree(fs->storage);
                fs->storage = nullptr;
                fs->storage_bytes = 0;
            }
        }
    }
    if (!mounted) {
        fs->volume = static_cast<xjext4::Volume *>(
            kzalloc(sizeof(xjext4::Volume)));
        if (!fs->volume)
            goto fail;
        error = fs->volume->mount(ext4_io_read, &fs->io, fs->bytes);
        if (error)
            goto fail;
        fs->writable = false;
    }
    {
        xjext4::Inode root_inode;
        error = ext4_view(fs).read_inode(EXT4_ROOT_INO, root_inode);
        if (error)
            goto fail;
        ext4_fill_node(&root, fs, root_inode, mount);
        root.type = VFS_DIR;
        if (vfs_mount_add(mount, &fs->ops, &root) != 0) {
            error = -EBUSY;
            goto fail;
        }
    }
    fs->used = true;
    ext4_next_id++;
    if (fs->writer)
        printk("<6>ext4: mounted %s at %s base=%lu (rw, journaled)\n",
               dev->name, mount, (unsigned long)base_lba);
    else
        printk("<6>ext4: mounted %s at %s base=%lu (ro)\n", dev->name,
               mount, (unsigned long)base_lba);
    return 0;
fail:
    if (fs) {
        if (fs->writer)
            kfree(fs->writer);
        if (fs->work)
            kfree(fs->work);
        if (fs->storage)
            kfree(fs->storage);
        if (fs->volume)
            kfree(fs->volume);
        memset(fs, 0, sizeof(*fs));
    }
    return error ? error : -EIO;
}

static bool ext4_mkfs_read(void *context, uint64_t offset, void *output,
                           xjext4::Size length)
{
    Ext4Io io = *static_cast<Ext4Io *>(context);

    return ext4_io_read(&io, offset, output, length);
}

static bool ext4_mkfs_write(void *context, uint64_t offset, const void *input,
                            xjext4::Size length)
{
    Ext4Io io = *static_cast<Ext4Io *>(context);

    return ext4_io_write(&io, offset, input, length);
}

static bool ext4_mkfs_flush(void *context)
{
    Ext4Io io = *static_cast<Ext4Io *>(context);

    return ext4_io_flush(&io);
}

} // namespace

extern "C" int ext4_mount_dev_at(const char *name, u64 base_lba,
                                 const char *mount)
{
    return ext4_mount_common(name, base_lba, mount, true);
}

extern "C" int ext4_mount_dev_ro_at(const char *name, u64 base_lba,
                                    const char *mount)
{
    return ext4_mount_common(name, base_lba, mount, false);
}

extern "C" int ext4_mount_dev(const char *name, const char *mount)
{
    return ext4_mount_common(name, 0, mount, true);
}

extern "C" int ext4_mount_dev_ro(const char *name, const char *mount)
{
    return ext4_mount_common(name, 0, mount, false);
}

extern "C" int ext4_umount(const char *mount)
{
    if (!mount)
        return -EINVAL;
    for (u32 i = 0; i < EXT4_MAX_MOUNTS; i++) {
        Ext4Fs *fs = &ext4_tab[i];

        if (!fs->used || strcmp(fs->mount, mount))
            continue;
        if (fs->writer) {
            int error = fs->writer->close();

            if (error)
                return error;
        }
        if (vfs_mount_remove(mount) != 0)
            return -EBUSY;
        if (fs->writer)
            kfree(fs->writer);
        if (fs->work)
            kfree(fs->work);
        if (fs->storage)
            kfree(fs->storage);
        if (fs->volume)
            kfree(fs->volume);
        memset(fs, 0, sizeof(*fs));
        return 0;
    }
    return -ENOENT;
}

extern "C" int ext4_format_dev(const char *name, const char *label)
{
    struct blkdev *dev = ext4_find_dev(name);
    Ext4Io io;
    xjext4::FormatWorkspace *work;
    xjext4::Ext4FormatDevice device;
    xjext4::FormatOptions options;
    xjext4::FormatGeometry geometry;
    int error;
    u64 seed;

    if (!dev)
        return -ENODEV;
    if (!dev->ops || !dev->ops->write || !dev->ops->flush)
        return -EROFS;
    if (dev->sectors < 2048)
        return -EINVAL;
    io.dev = dev;
    io.base_lba = 0;
    io.bytes = dev->sectors * BLKDEV_SECTOR;
    work = static_cast<xjext4::FormatWorkspace *>(
        kzalloc(sizeof(xjext4::FormatWorkspace)));
    if (!work)
        return -ENOMEM;
    memset(&device, 0, sizeof(device));
    device.context = &io;
    device.read = ext4_mkfs_read;
    device.write = ext4_mkfs_write;
    device.flush = ext4_mkfs_flush;
    device.bytes = io.bytes;
    memset(&options, 0, sizeof(options));
    seed = time_wall_unix() ^ (u64)(uintptr_t)dev;
    for (u32 i = 0; i < 16; i++) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        options.uuid[i] = (u8)(seed >> 32);
    }
    options.uuid[6] = (u8)((options.uuid[6] & 0x0f) | 0x40);
    options.uuid[8] = (u8)((options.uuid[8] & 0x3f) | 0x80);
    options.time_seconds = time_wall_unix();
    options.journal_mib = 0;
    if (label)
        strlcpy(options.label, label, sizeof(options.label));
    memset(&geometry, 0, sizeof(geometry));
    error = xjext4::format(device, options, *work, geometry, nullptr,
                           nullptr);
    kfree(work);
    return error ? error : (geometry.primary_attempted ? 0 : -EIO);
}
