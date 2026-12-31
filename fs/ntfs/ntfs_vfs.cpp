// SPDX-License-Identifier: Apache-2.0
// Freax VFS glue for the ported NTFS 3.1 driver in fs/ntfs.
// The on-disk parser, namespace, journal, recovery and formatter are kept
// unchanged; this file supplies Freax block-device callbacks, workspace
// storage, VFS node mapping and mount registration.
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

#include "native.h"
#include "write.h"
#include "mkfs.h"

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

extern "C"
{
void *kzalloc(usize size);
void kfree(void *ptr);
struct blkdev *blkdev_first(void);
struct blkdev *blkdev_next(struct blkdev *dev);
int blkdev_read(struct blkdev *dev, u64 lba, u32 count, void *buf);
int blkdev_write(struct blkdev *dev, u64 lba, u32 count, const void *buf);
int blkdev_flush(struct blkdev *dev);
int printk(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
struct spinlock;
u64 spin_lock_irqsave(struct spinlock *lock);
void spin_unlock_irqrestore(struct spinlock *lock, u64 flags);
}

// Keep the layout identical to include/freax/spinlock.h; the C header uses the
// C++ keyword "class" for its final field, so the C++ TU mirrors the structure.
struct spinlock {
    volatile u32 locked;
    const char *name;
    u32 irq_flags;
    void *klass;
};

namespace {

constexpr u32 NTFS_MAX_MOUNTS = 8;
constexpr u64 NTFS_EPOCH = 116444736000000000ull;
constexpr u64 NTFS_TICKS_PER_SEC = 10000000ull;

struct NtfsFs;

struct NtfsCs {
    struct blkdev *dev;
    u64 bytes;
};

struct NtfsFs {
    u32 id;
    struct blkdev *dev;
    u64 bytes;
    NtfsCs cs;
    char mount[FS_PATH_MAX];
    xjntfs::Volume *volume;
    xjntfs::Workspace *work;
    xjntfs::WriteSession *writer;
    bool writable;
    bool overwrite_only;
    bool io_failed;
    bool used;
    struct spinlock lock;
    struct vfs_ops ops;
};

static NtfsFs ntfs_tab[NTFS_MAX_MOUNTS];
static u32 ntfs_next_id;

// The metadata writer needs a bounded 6.8 MiB workspace. One writable mount
// at a time uses this static page-aligned area; other mounts stay read-only.
alignas(4096) static u8 ntfs_rw_workspace_mem[sizeof(xjntfs::WriteWorkspace)];
static xjntfs::WriteSession ntfs_rw_session;
static bool ntfs_rw_busy;

static void ntfs_lock_init(NtfsFs *fs)
{
    fs->lock.locked = 0;
    fs->lock.name = "ntfs";
    fs->lock.irq_flags = 0;
    fs->lock.klass = nullptr;
}

static u64 ntfs_lock(NtfsFs *fs)
{
    return spin_lock_irqsave(&fs->lock);
}

static void ntfs_unlock(NtfsFs *fs, u64 flags)
{
    spin_unlock_irqrestore(&fs->lock, flags);
}

static bool ntfs_read_cb(void *context, uint64_t offset, void *output,
                         xjntfs::Size length)
{
    NtfsCs *cs = static_cast<NtfsCs *>(context);
    u8 *out = static_cast<u8 *>(output);

    if (!cs || !cs->dev)
        return false;
    if (offset > cs->bytes || length > cs->bytes - offset)
        return false;
    while (length) {
        u32 within = (u32)(offset & (BLKDEV_SECTOR - 1));

        if (!within) {
            u64 sectors = length / BLKDEV_SECTOR;

            if (sectors) {
                if (sectors > 128)
                    sectors = 128;
                if (blkdev_read(cs->dev, offset / BLKDEV_SECTOR,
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
        if (blkdev_read(cs->dev, offset / BLKDEV_SECTOR, 1, sector) != 0)
            return false;
        memcpy(out, sector + within, n);
        offset += n;
        out += n;
        length -= n;
    }
    return true;
}

static bool ntfs_write_cb(void *context, uint64_t offset, const void *input,
                          xjntfs::Size length)
{
    NtfsCs *cs = static_cast<NtfsCs *>(context);
    const u8 *in = static_cast<const u8 *>(input);

    if (!cs || !cs->dev)
        return false;
    if (offset > cs->bytes || length > cs->bytes - offset)
        return false;
    while (length) {
        u32 within = (u32)(offset & (BLKDEV_SECTOR - 1));

        if (!within) {
            u64 sectors = length / BLKDEV_SECTOR;

            if (sectors) {
                if (sectors > 128)
                    sectors = 128;
                if (blkdev_write(cs->dev, offset / BLKDEV_SECTOR,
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
        if (blkdev_read(cs->dev, offset / BLKDEV_SECTOR, 1, sector) != 0)
            return false;
        memcpy(sector + within, in, n);
        if (blkdev_write(cs->dev, offset / BLKDEV_SECTOR, 1, sector) != 0)
            return false;
        offset += n;
        in += n;
        length -= n;
    }
    return true;
}

static bool ntfs_flush_cb(void *context)
{
    NtfsCs *cs = static_cast<NtfsCs *>(context);

    return cs && cs->dev && blkdev_flush(cs->dev) == 0;
}

static NtfsFs *ntfs_of(const struct vfs_node *node)
{
    return node ? static_cast<NtfsFs *>(node->priv) : nullptr;
}

static uint64_t ntfs_ref(const struct vfs_node *node)
{
    return node ? node->dev : 0;
}

static void ntfs_join_path(const char *dir, const char *name, char *out,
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

static u64 ntfs_to_unix(u64 t)
{
    if (t < NTFS_EPOCH)
        return 0;
    return (t - NTFS_EPOCH) / NTFS_TICKS_PER_SEC;
}

static u64 ntfs_now(void)
{
    return time_wall_unix() * NTFS_TICKS_PER_SEC + NTFS_EPOCH;
}

static void ntfs_metadata(struct vfs_node *out, NtfsFs *fs,
                          const xjntfs::Inode &inode, const char *path)
{
    memset(out, 0, sizeof(*out));
    out->type = inode.directory ? VFS_DIR : VFS_FILE;
    out->ino = (u32)inode.reference;
    out->dev = inode.reference;
    out->size = inode.directory ? 0 : inode.size;
    if (fs->writable && !inode.unsupported)
        out->mode = inode.directory ? 0755 : 0644;
    else
        out->mode = inode.directory ? 0555 : 0444;
    out->uid = 0;
    out->gid = 0;
    out->priv = fs;
    if (path)
        strlcpy(out->path, path, sizeof(out->path));
}

struct ReaddirCtx {
    u32 index;
    u32 target;
    char *name;
    u32 *type;
    bool found;
};

static int ntfs_readdir_visitor(void *context,
                                const xjntfs::DirectoryEntry &entry)
{
    ReaddirCtx *ctx = static_cast<ReaddirCtx *>(context);

    if (ctx->index == ctx->target) {
        strlcpy(ctx->name, entry.name, FS_NAME_MAX);
        if (ctx->type)
            *ctx->type = entry.directory ? VFS_DIR : VFS_FILE;
        ctx->found = true;
        return 1;
    }
    ctx->index++;
    return 0;
}

static int ntfs_lookup(const struct vfs_node *dir, const char *name,
                       struct vfs_node *out)
{
    NtfsFs *fs = ntfs_of(dir);
    u64 flags;
    int error;

    if (!fs || !name || !*name || !out)
        return -EINVAL;
    if (!strcmp(name, ".")) {
        *out = *dir;
        return 0;
    }
    flags = ntfs_lock(fs);
    if (fs->io_failed) {
        ntfs_unlock(fs, flags);
        return -EIO;
    }
    xjntfs::Inode directory;
    error = fs->volume->read_inode(ntfs_ref(dir), directory, *fs->work);
    if (!error) {
        xjntfs::DirectoryEntry entry;
        error = fs->volume->lookup_entry(directory, name, entry, *fs->work);
        if (!error) {
            xjntfs::Inode child;
            error = fs->volume->read_inode(entry.reference, child, *fs->work);
            if (!error) {
                char path[FS_PATH_MAX];

                ntfs_join_path(dir->path, entry.name, path, sizeof(path));
                ntfs_metadata(out, fs, child, path);
            }
        }
    }
    ntfs_unlock(fs, flags);
    return error;
}

static int ntfs_readdir(const struct vfs_node *dir, u32 index, char *name,
                        u32 *type, struct vfs_node *out)
{
    NtfsFs *fs = ntfs_of(dir);
    u64 flags;
    int error;

    (void)out;
    if (!fs || !name)
        return -EINVAL;
    flags = ntfs_lock(fs);
    xjntfs::Inode directory;
    error = fs->volume->read_inode(ntfs_ref(dir), directory, *fs->work);
    if (!error) {
        ReaddirCtx ctx = {0, index, name, type, false};

        error = fs->volume->list_directory(directory, ntfs_readdir_visitor,
                                           &ctx, *fs->work);
        if (!error && !ctx.found)
            error = -ENOENT;
    }
    ntfs_unlock(fs, flags);
    return error;
}

static int ntfs_read(const struct vfs_node *node, void *buf, usize len,
                     usize pos)
{
    NtfsFs *fs = ntfs_of(node);
    u64 flags;
    int error;

    if (!fs || !buf)
        return -EINVAL;
    if (node->type == VFS_DIR)
        return -EISDIR;
    if (len > 0x7fffffffU)
        len = 0x7fffffffU;
    flags = ntfs_lock(fs);
    if (fs->io_failed) {
        ntfs_unlock(fs, flags);
        return -EIO;
    }
    xjntfs::Inode inode;
    error = fs->volume->read_inode(ntfs_ref(node), inode, *fs->work);
    if (!error) {
        xjntfs::Size completed = 0;

        error = fs->volume->read(inode, pos, buf, len, completed, *fs->work);
        if (!error)
            error = (int)completed;
    }
    ntfs_unlock(fs, flags);
    return error;
}

static int ntfs_write(const struct vfs_node *node, const void *buf, usize len,
                      usize pos)
{
    NtfsFs *fs = ntfs_of(node);
    u64 flags;
    int error = 0;
    usize done = 0;

    if (!fs || (!buf && len))
        return -EINVAL;
    if (node->type == VFS_DIR)
        return -EISDIR;
    if (!fs->writable)
        return -EROFS;
    flags = ntfs_lock(fs);
    if (fs->io_failed) {
        ntfs_unlock(fs, flags);
        return -EIO;
    }
    while (done < len) {
        usize chunk = len - done;

        if (chunk > 1024 * 1024)
            chunk = 1024 * 1024;
        xjntfs::Inode inode;
        error = fs->volume->read_inode(ntfs_ref(node), inode, *fs->work);
        if (error)
            break;
        xjntfs::Size completed = 0;

        if (fs->writer)
            error = fs->writer->pwrite(inode, pos + done,
                                       (const u8 *)buf + done, chunk, ntfs_now(),
                                       completed);
        else if (fs->overwrite_only)
            error = fs->volume->overwrite(inode, pos + done,
                                          (const u8 *)buf + done, chunk,
                                          completed, *fs->work);
        else
            error = -EROFS;
        if (error)
            break;
        if (!completed) {
            error = -EIO;
            break;
        }
        done += (usize)completed;
    }
    if (error && fs->writer && fs->writer->failed())
        fs->io_failed = true;
    ntfs_unlock(fs, flags);
    return error ? error : (int)done;
}

static int ntfs_create_common(const struct vfs_node *dir, const char *name,
                              u32 mode, struct vfs_node *out, bool is_dir)
{
    NtfsFs *fs = ntfs_of(dir);
    u64 flags;
    int error = 0;

    (void)mode;
    if (!fs || !name || !*name || !out)
        return -EINVAL;
    if (!fs->writable)
        return -EROFS;
    if (!fs->writer)
        return -EOPNOTSUPP;
    flags = ntfs_lock(fs);
    if (fs->io_failed) {
        ntfs_unlock(fs, flags);
        return -EIO;
    }
    xjntfs::Inode parent;
    error = fs->volume->read_inode(ntfs_ref(dir), parent, *fs->work);
    if (!error) {
        xjntfs::Inode created;
        error = fs->writer->create(parent, name, is_dir, ntfs_now(), created);
        if (!error) {
            char path[FS_PATH_MAX];

            ntfs_join_path(dir->path, name, path, sizeof(path));
            ntfs_metadata(out, fs, created, path);
        }
    }
    if (error && fs->writer->failed())
        fs->io_failed = true;
    ntfs_unlock(fs, flags);
    return error;
}

static int ntfs_create(const struct vfs_node *dir, const char *name, u32 mode,
                       struct vfs_node *out)
{
    return ntfs_create_common(dir, name, mode, out, false);
}

static int ntfs_mkdir(const struct vfs_node *dir, const char *name, u32 mode,
                      struct vfs_node *out)
{
    return ntfs_create_common(dir, name, mode, out, true);
}

static int ntfs_unlink(const struct vfs_node *dir, const char *name)
{
    NtfsFs *fs = ntfs_of(dir);
    u64 flags;
    int error = 0;

    if (!fs || !name || !*name)
        return -EINVAL;
    if (!fs->writable)
        return -EROFS;
    if (!fs->writer)
        return -EOPNOTSUPP;
    flags = ntfs_lock(fs);
    if (fs->io_failed) {
        ntfs_unlock(fs, flags);
        return -EIO;
    }
    xjntfs::Inode parent;
    error = fs->volume->read_inode(ntfs_ref(dir), parent, *fs->work);
    if (!error)
        error = fs->writer->unlink(parent, name);
    if (error && fs->writer->failed())
        fs->io_failed = true;
    ntfs_unlock(fs, flags);
    return error;
}

static int ntfs_rename(const struct vfs_node *olddir, const char *oldname,
                       const struct vfs_node *newdir, const char *newname)
{
    NtfsFs *fs = ntfs_of(olddir);
    u64 flags;
    int error = 0;

    if (!fs || fs != ntfs_of(newdir) || !oldname || !newname)
        return -EINVAL;
    if (!fs->writable)
        return -EROFS;
    if (!fs->writer)
        return -EOPNOTSUPP;
    flags = ntfs_lock(fs);
    if (fs->io_failed) {
        ntfs_unlock(fs, flags);
        return -EIO;
    }
    xjntfs::Inode from, to;
    error = fs->volume->read_inode(ntfs_ref(olddir), from, *fs->work);
    if (!error)
        error = fs->volume->read_inode(ntfs_ref(newdir), to, *fs->work);
    if (!error)
        error = fs->writer->rename(from, oldname, to, newname);
    if (error && fs->writer->failed())
        fs->io_failed = true;
    ntfs_unlock(fs, flags);
    return error;
}

static int ntfs_vfs_truncate(const struct vfs_node *node, usize size)
{
    NtfsFs *fs = ntfs_of(node);
    u64 flags;
    int error = 0;

    if (!fs)
        return -EINVAL;
    if (node->type == VFS_DIR)
        return -EISDIR;
    if (!fs->writable)
        return -EROFS;
    if (!fs->writer)
        return -EOPNOTSUPP;
    flags = ntfs_lock(fs);
    if (fs->io_failed) {
        ntfs_unlock(fs, flags);
        return -EIO;
    }
    xjntfs::Inode inode;
    error = fs->volume->read_inode(ntfs_ref(node), inode, *fs->work);
    if (!error)
        error = fs->writer->resize(inode, size, ntfs_now());
    if (error && fs->writer->failed())
        fs->io_failed = true;
    ntfs_unlock(fs, flags);
    return error;
}

static int ntfs_fsync(const struct vfs_node *node)
{
    NtfsFs *fs = ntfs_of(node);
    u64 flags;
    int error;

    if (!fs)
        return -EINVAL;
    flags = ntfs_lock(fs);
    if (fs->io_failed)
        error = -EIO;
    else if (fs->writer)
        error = fs->writer->sync();
    else
        error = fs->volume->sync();
    ntfs_unlock(fs, flags);
    return error;
}

static int ntfs_statfs(const struct vfs_node *node, struct freax_statfs *out)
{
    NtfsFs *fs = ntfs_of(node);
    u32 cluster;

    if (!fs || !out)
        return -EINVAL;
    cluster = fs->volume->cluster_size();
    if (!cluster)
        return -EIO;
    memset(out, 0, sizeof(*out));
    out->type = 0x5346544eu;
    out->bsize = cluster;
    out->frsize = cluster;
    out->blocks = fs->volume->bytes() / cluster;
    out->bfree = 0;
    out->bavail = 0;
    out->namelen = 255;
    out->fsid = fs->id;
    return 0;
}

static int ntfs_get_time(const struct vfs_node *node, u64 *atime, u64 *mtime,
                         u64 *ctime)
{
    NtfsFs *fs = ntfs_of(node);
    u64 flags;
    int error;

    if (!fs)
        return -EINVAL;
    flags = ntfs_lock(fs);
    xjntfs::Inode inode;
    error = fs->volume->read_inode(ntfs_ref(node), inode, *fs->work);
    if (!error) {
        if (atime)
            *atime = ntfs_to_unix(inode.accessed);
        if (mtime)
            *mtime = ntfs_to_unix(inode.modified);
        if (ctime)
            *ctime = ntfs_to_unix(inode.modified);
    }
    ntfs_unlock(fs, flags);
    return error;
}

static void ntfs_init_ops(struct vfs_ops *ops)
{
    memset(ops, 0, sizeof(*ops));
    ops->lookup = ntfs_lookup;
    ops->readdir = ntfs_readdir;
    ops->read = ntfs_read;
    ops->write = ntfs_write;
    ops->create = ntfs_create;
    ops->mkdir = ntfs_mkdir;
    ops->unlink = ntfs_unlink;
    ops->rmdir = ntfs_unlink;
    ops->fsync = ntfs_fsync;
    ops->truncate = ntfs_vfs_truncate;
    ops->statfs = ntfs_statfs;
    ops->rename = ntfs_rename;
    ops->get_time = ntfs_get_time;
}

static struct blkdev *ntfs_find_dev(const char *name)
{
    for (struct blkdev *dev = blkdev_first(); dev; dev = blkdev_next(dev))
        if (!strcmp(dev->name, name))
            return dev;
    return nullptr;
}

static bool ntfs_probe(struct blkdev *dev)
{
    u8 boot[512];

    if (!dev || dev->sectors < 1 || blkdev_read(dev, 0, 1, boot) != 0)
        return false;
    if (memcmp(boot + 3, "NTFS    ", 8) != 0)
        return false;
    return boot[510] == 0x55 && boot[511] == 0xaa;
}

static void ntfs_release_fs(NtfsFs *fs)
{
    if (fs->writer)
        ntfs_rw_busy = false;
    fs->writer = nullptr;
    fs->overwrite_only = false;
    if (fs->work) {
        kfree(fs->work);
        fs->work = nullptr;
    }
    if (fs->volume) {
        kfree(fs->volume);
        fs->volume = nullptr;
    }
    memset(fs, 0, sizeof(*fs));
}

static int ntfs_mount_common(const char *name, const char *mount,
                             bool allow_rw)
{
    struct blkdev *dev;
    NtfsFs *fs = nullptr;
    struct vfs_node root;
    int error = -ENOMEM;

    if (!name || !mount)
        return -EINVAL;
    dev = ntfs_find_dev(name);
    if (!dev)
        return -ENODEV;
    if (!ntfs_probe(dev))
        return -EINVAL;
    for (u32 i = 0; i < NTFS_MAX_MOUNTS; i++)
        if (!ntfs_tab[i].used) {
            fs = &ntfs_tab[i];
            break;
        }
    if (!fs)
        return -ENOSPC;
    memset(fs, 0, sizeof(*fs));
    ntfs_lock_init(fs);
    fs->id = ntfs_next_id;
    fs->dev = dev;
    fs->bytes = dev->sectors * BLKDEV_SECTOR;
    fs->cs.dev = dev;
    fs->cs.bytes = fs->bytes;
    strlcpy(fs->mount, mount, sizeof(fs->mount));
    ntfs_init_ops(&fs->ops);
    fs->volume = static_cast<xjntfs::Volume *>(kzalloc(sizeof(xjntfs::Volume)));
    fs->work = static_cast<xjntfs::Workspace *>(kzalloc(sizeof(xjntfs::Workspace)));
    if (!fs->volume || !fs->work)
        goto fail;
    {
        NtfsCs *cs = &fs->cs;
        bool mounted = false;
        if (allow_rw && !ntfs_rw_busy && dev->ops && dev->ops->write &&
            dev->ops->flush) {
            ntfs_rw_busy = true;
            memset(&ntfs_rw_session, 0, sizeof(ntfs_rw_session));
            memset(ntfs_rw_workspace_mem, 0, sizeof(ntfs_rw_workspace_mem));
            xjntfs::WriteDevice wd;
            wd.read = ntfs_read_cb;
            wd.write = ntfs_write_cb;
            wd.flush = ntfs_flush_cb;
            wd.context = cs;
            wd.bytes = fs->bytes;
            wd.logical_sector = BLKDEV_SECTOR;
            auto *ww = reinterpret_cast<xjntfs::WriteWorkspace *>(
                ntfs_rw_workspace_mem);
            int werr = ntfs_rw_session.open(wd, *fs->volume, *fs->work, *ww);

            if (!werr) {
                fs->writer = &ntfs_rw_session;
                fs->writable = true;
                mounted = true;
            } else {
                ntfs_rw_busy = false;
                memset(fs->volume, 0, sizeof(*fs->volume));
                memset(fs->work, 0, sizeof(*fs->work));
                if (werr == -EOPNOTSUPP && !ntfs_rw_session.failed() &&
                    !fs->io_failed) {
                    error = fs->volume->mount(ntfs_read_cb, cs, fs->bytes,
                                              *fs->work);
                    if (!error)
                        error = fs->volume->enable_overwrite(
                            ntfs_write_cb, ntfs_flush_cb, *fs->work);
                    if (!error) {
                        fs->writable = true;
                        fs->overwrite_only = true;
                        mounted = true;
                    } else {
                        memset(fs->volume, 0, sizeof(*fs->volume));
                        memset(fs->work, 0, sizeof(*fs->work));
                    }
                }
            }
        }
        if (!mounted) {
            error = fs->volume->mount(ntfs_read_cb, cs, fs->bytes,
                                      *fs->work);
            if (error)
                goto fail;
        }
        xjntfs::Inode root_inode;
        error = fs->volume->root(root_inode, *fs->work);
        if (error)
            goto fail;
        memset(&root, 0, sizeof(root));
        root.type = VFS_DIR;
        root.ino = (u32)root_inode.reference;
        root.dev = root_inode.reference;
        root.mode = fs->writable ? 0755 : 0555;
        root.priv = fs;
        strlcpy(root.path, mount, sizeof(root.path));
        if (vfs_mount_add(mount, &fs->ops, &root) != 0) {
            error = -EBUSY;
            goto fail;
        }
        fs->used = true;
        ntfs_next_id++;
        if (fs->writer)
            printk("<6>ntfs: mounted %s at %s (rw, journaled)\n", dev->name,
                   mount);
        else if (fs->writable)
            printk("<6>ntfs: mounted %s at %s (rw, initialized-data mode)\n",
                   dev->name, mount);
        else
            printk("<6>ntfs: mounted %s at %s (ro)\n", dev->name, mount);
        return 0;
    }
fail:
    if (fs) {
        if (fs->writer == &ntfs_rw_session)
            ntfs_rw_busy = false;
        if (fs->work)
            kfree(fs->work);
        if (fs->volume)
            kfree(fs->volume);
        memset(fs, 0, sizeof(*fs));
    }
    return error ? error : -EIO;
}

// Formatting callbacks use a small independent context so a format can run on
// a device without creating a VFS mount.
static bool ntfs_mkfs_read(void *context, uint64_t offset, void *output,
                           xjntfs::Size length)
{
    NtfsCs cs = *static_cast<NtfsCs *>(context);

    return ntfs_read_cb(&cs, offset, output, length);
}

static bool ntfs_mkfs_write(void *context, uint64_t offset, const void *input,
                            xjntfs::Size length)
{
    NtfsCs cs = *static_cast<NtfsCs *>(context);

    return ntfs_write_cb(&cs, offset, input, length);
}

static bool ntfs_mkfs_flush(void *context)
{
    NtfsCs cs = *static_cast<NtfsCs *>(context);

    return ntfs_flush_cb(&cs);
}

} // namespace

extern "C" int ntfs_mount_scan(void)
{
    u32 mounted = 0;
    char path[16];

    for (u32 i = 1; i < 8; i++) {
        char name[8];
        struct blkdev *dev;

        snprintf(name, sizeof(name), "ata%u", i);
        dev = ntfs_find_dev(name);
        if (!dev)
            continue;
        if (mounted == 0)
            strlcpy(path, "/ntfs", sizeof(path));
        else
            snprintf(path, sizeof(path), "/ntfs%u", mounted + 1);
        if (ntfs_mount_common(name, path, true) == 0)
            mounted++;
    }
    for (struct blkdev *dev = blkdev_first(); dev; dev = blkdev_next(dev)) {
        const char *name = dev->name;
        bool used = false;

        if (strncmp(name, "sd", 2) && strncmp(name, "usb", 3) &&
            strncmp(name, "nvme", 4))
            continue;
        for (u32 i = 0; i < NTFS_MAX_MOUNTS; i++)
            if (ntfs_tab[i].used && ntfs_tab[i].dev == dev)
                used = true;
        if (used)
            continue;
        if (mounted == 0)
            strlcpy(path, "/ntfs", sizeof(path));
        else
            snprintf(path, sizeof(path), "/ntfs%u", mounted + 1);
        if (ntfs_mount_common(name, path, true) == 0)
            mounted++;
    }
    return mounted ? 0 : -1;
}

extern "C" int ntfs_mount_dev(const char *name, const char *mount)
{
    return ntfs_mount_common(name, mount, true);
}

extern "C" int ntfs_mount_dev_ro(const char *name, const char *mount)
{
    return ntfs_mount_common(name, mount, false);
}

extern "C" int ntfs_mount_dev_rw(const char *name, const char *mount)
{
    return ntfs_mount_common(name, mount, true);
}

extern "C" int ntfs_umount(const char *mount)
{
    if (!mount)
        return -EINVAL;
    for (u32 i = 0; i < NTFS_MAX_MOUNTS; i++) {
        NtfsFs *fs = &ntfs_tab[i];

        if (!fs->used || strcmp(fs->mount, mount))
            continue;
        if (fs->writer && fs->writer->failed())
            return -EIO;
        if (fs->writer)
            fs->writer->sync();
        if (vfs_mount_remove(mount) != 0)
            return -EBUSY;
        ntfs_release_fs(fs);
        return 0;
    }
    return -ENOENT;
}

extern "C" int ntfs_format_dev(const char *name, u64 serial)
{
    struct blkdev *dev = ntfs_find_dev(name);
    NtfsCs cs;
    xjntfs::mkfs::Workspace *work;
    xjntfs::mkfs::Device device;
    xjntfs::mkfs::Options options;
    xjntfs::mkfs::Status status;
    int error;

    if (!dev)
        return -ENODEV;
    if (!dev->ops || !dev->ops->write || !dev->ops->flush)
        return -EROFS;
    cs.dev = dev;
    cs.bytes = dev->sectors * BLKDEV_SECTOR;
    work = static_cast<xjntfs::mkfs::Workspace *>(
        kzalloc(sizeof(xjntfs::mkfs::Workspace)));
    if (!work)
        return -ENOMEM;
    memset(&device, 0, sizeof(device));
    device.context = &cs;
    device.bytes = cs.bytes;
    device.read = ntfs_mkfs_read;
    device.write = ntfs_mkfs_write;
    device.flush = ntfs_mkfs_flush;
    memset(&options, 0, sizeof(options));
    options.serial = serial;
    options.time_seconds = time_wall_unix();
    options.partition_lba = 0;
    options.uppercase = nullptr;
    memset(&status, 0, sizeof(status));
    error = xjntfs::mkfs::format(device, options, *work, status);
    kfree(work);
    if (error)
        return error;
    return status.complete && !status.io_failed ? 0 : -EIO;
}
