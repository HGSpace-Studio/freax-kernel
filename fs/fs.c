#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/spinlock.h>
#include <freax/fs.h>
#include <freax/blkdev.h>
#include <uapi/freax/syscall.h>
#include <freax/time.h>

#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif
#include <freax/mm.h>
#include <freax/mm_types.h>
#include <freax/sched.h>
#include <freax/vfs.h>
#include <freax/ipc.h>
#include <freax/audit.h>
#include <freax/security.h>
#include <freax/ipc.h>
#include <freax/version.h>
#include <boot.h>
#include <asm/boot.h>
#include <asm/pgtable.h>

struct ramfs_inode;

void ramfs_init(void);
struct ramfs_inode *ramfs_resolve(const char *path);
void ramfs_put(struct ramfs_inode *inode);
u32 ramfs_type(struct ramfs_inode *inode);
int ramfs_create(const char *path, u32 type);
int ramfs_unlink(const char *path);
int ramfs_readdir(const char *path, u32 index, char *name, usize name_len, u32 *type);
int ramfs_stat(const char *path, usize *size, u32 *type);
int ramfs_truncate_inode(struct ramfs_inode *inode, usize size);
int ramfs_read_at(struct ramfs_inode *inode, void *buf, usize len, usize pos);
int ramfs_write_at(struct ramfs_inode *inode, const void *buf, usize len, usize pos);
int cpio_unpack(const void *data, usize len);

/* 契约（锁）：fd_lock 保护所有任务的 fd 表；持 fd_lock 时只允许继续进入 ramfs 的
 * ns_lock 或 inode->lock，释放顺序相反，禁止反向获取。
 */
static struct spinlock fd_lock = SPINLOCK_INITIALIZER("fs-fd");
static bool fs_ready;
static struct freax_fd boot_fds[FS_MAX_FDS];
static bool fd_alloc_fail_next;

/* Shared open-file-description offset: dup/fork/SCM_RIGHTS must share it. */
struct fx_fpos {
    u32 refs;
    usize pos;
};

static struct fx_fpos *fpos_new(usize pos)
{
    struct fx_fpos *p = kmalloc(sizeof(*p));

    if (!p)
        return NULL;
    p->refs = 1;
    p->pos = pos;
    return p;
}

static void fpos_get(struct fx_fpos *p)
{
    if (p)
        __atomic_add_fetch(&p->refs, 1, __ATOMIC_ACQ_REL);
}

static void fpos_put(struct fx_fpos *p)
{
    if (p && __atomic_sub_fetch(&p->refs, 1, __ATOMIC_ACQ_REL) == 0)
        kfree(p);
}

void ramfs_get(struct ramfs_inode *inode);

void fs_fd_table_test_fail_next_alloc(void)
{
    __atomic_store_n(&fd_alloc_fail_next, true, __ATOMIC_RELEASE);
}

bool fs_fd_table_test_failure_pending(void)
{
    return __atomic_exchange_n(&fd_alloc_fail_next, false, __ATOMIC_ACQ_REL);
}

struct fd_table_header {
    u32 refcount;
    u32 magic;
};

#define FD_TABLE_MAGIC 0x46445854u

static struct fd_table_header *fd_header(struct freax_fd *tbl)
{
    return ((struct fd_table_header *)tbl) - 1;
}

struct freax_fd *fs_fd_table_alloc(void)
{
    struct fd_table_header *header;
    struct freax_fd *tbl;

    if (__atomic_exchange_n(&fd_alloc_fail_next, false, __ATOMIC_ACQ_REL))
        return NULL;
    header = kzalloc(sizeof(*header) + sizeof(struct freax_fd) * FS_MAX_FDS);
    if (!header)
        return NULL;
    header->refcount = 1;
    header->magic = FD_TABLE_MAGIC;
    tbl = (struct freax_fd *)(header + 1);
    for (u32 i = 0; i < 3; i++)
        tbl[i].used = 1;
    return tbl;
}

void fs_fd_table_get(struct freax_fd *tbl)
{
    struct fd_table_header *header;

    if (!tbl || tbl == boot_fds)
        return;
    header = fd_header(tbl);
    if (header->magic == FD_TABLE_MAGIC)
        __atomic_add_fetch(&header->refcount, 1, __ATOMIC_ACQ_REL);
}

void fs_fd_table_put(struct freax_fd *tbl)
{
    struct fd_table_header *header;

    if (!tbl || tbl == boot_fds)
        return;
    header = fd_header(tbl);
    if (header->magic != FD_TABLE_MAGIC)
        return;
    if (__atomic_sub_fetch(&header->refcount, 1, __ATOMIC_ACQ_REL) != 0)
        return;
    fs_fd_table_close_all(tbl);
    kfree(header);
}

void fs_fd_table_free(struct freax_fd *tbl)
{
    struct fd_table_header *header;

    if (!tbl || tbl == boot_fds)
        return;
    header = fd_header(tbl);
    if (header->magic != FD_TABLE_MAGIC)
        return;
    if (__atomic_sub_fetch(&header->refcount, 1, __ATOMIC_ACQ_REL) == 0)
        kfree(header);
}

static struct freax_fd *fd_table(void)
{
    struct task *t = sched_current();

    if (t && t->fds)
        return t->fds;
    return boot_fds;
}

void fs_fd_table_close_all(struct freax_fd *tbl)
{
    u64 irq;

    if (!tbl)
        return;
    for (u32 i = 0; i < FS_MAX_FDS; i++) {
        if (!tbl[i].used)
            continue;
        irq = spin_lock_irqsave(&fd_lock);
        tbl[i].used = 0;
        spin_unlock_irqrestore(&fd_lock, irq);
        if (tbl[i].pipe) {
            fx_pipe_put(tbl[i].pipe, tbl[i].flags == FS_O_WRONLY);
            tbl[i].pipe = NULL;
        }
        if (tbl[i].ipc) {
            void *ipc = tbl[i].ipc;

            tbl[i].ipc = NULL;
            ipc_put(ipc);
        }
        if (tbl[i].inode)
            ramfs_put(tbl[i].inode);
        if (tbl[i].vnode)
            kfree(tbl[i].vnode);
        fpos_put(tbl[i].fpos);
        tbl[i].inode = NULL;
        tbl[i].vnode = NULL;
        tbl[i].fpos = NULL;
        tbl[i].ipc_type = 0;
        tbl[i].status = 0;
        tbl[i].policy_protected = 0;
    }
}

int fs_fd_table_copy(struct freax_fd *dst, const struct freax_fd *src)
{
    if (!dst || !src)
        return 0;
    for (u32 i = 0; i < FS_MAX_FDS; i++) {
        struct vfs_node *vnode = NULL;

        if (src[i].used && src[i].vnode) {
            vnode = kmalloc(sizeof(*vnode));
            if (!vnode) {
                fs_fd_table_close_all(dst);
                return -ENOMEM;
            }
            memcpy(vnode, src[i].vnode, sizeof(*vnode));
        }
        if (src[i].used) {
            dst[i] = src[i];
            dst[i].vnode = vnode;
            fpos_get(dst[i].fpos);
        } else {
            memset(&dst[i], 0, sizeof(dst[i]));
        }
        if (dst[i].used && dst[i].inode)
            ramfs_get(dst[i].inode);
        if (dst[i].used && dst[i].pipe)
            fx_pipe_get(dst[i].pipe, dst[i].flags == FS_O_WRONLY);
        if (dst[i].used && dst[i].ipc)
            ipc_get(dst[i].ipc);
    }
    return 0;
}

static const char default_motd[] =
    "Welcome to Freax.\n"
    "This root filesystem is a RAM-backed ramfs.\n"
    "Try: ls /etc, cat /etc/motd, echo hello > /tmp/note\n";

static void seed_file(const char *path, const char *text)
{
    usize size;
    u32 type;
    int fd;

    if (fs_stat(path, &size, &type) == 0)
        return;
    fd = fs_open(path, FS_O_WRONLY | FS_O_CREAT);
    if (fd < 0)
        return;
    fs_write(fd, (void *)text, strlen(text));
    fs_close(fd);
}

static void seed_dirs(void)
{
    static const char *dirs[] = { "/etc", "/bin", "/dev", "/dev/shm", "/tmp", "/home" };

    for (u32 i = 0; i < ARRAY_SIZE(dirs); i++) {
        int ret = fs_mkdir(dirs[i]);

        if (ret < 0 && ret != -EEXIST)
            pr_warn("fs: cannot create %s (%d)\n", dirs[i], ret);
    }
}

static void fs_parse_initrd(void)
{
    const struct freax_tag_range *tag = boot_find_tag(FREAX_TAG_INITRD);
    u64 end;
    int entries;

    if (!tag || !tag->addr || !tag->length)
        return;
    end = tag->addr + tag->length;
    if (end < tag->addr || end > paging_phys_limit()) {
        pr_warn("fs: initrd %lx+%lx outside direct map\n", tag->addr, tag->length);
        return;
    }
    entries = cpio_unpack(__va(tag->addr), tag->length);
    if (entries < 0)
        pr_warn("fs: initrd parse failed (%d)\n", entries);
    else
        pr_info("fs: initrd %d entries, %lu bytes\n", entries, tag->length);
}

void fs_init(void)
{
    if (fs_ready)
        return;
    ramfs_init();
    fs_ready = true;
    fs_parse_initrd();
    seed_dirs();
    seed_file("/etc/motd", default_motd);
    seed_file("/etc/version", FREAX_VERSION_STRING "\n");
    seed_file("/etc/hosts",
              "127.0.0.1 localhost freax\n::1 localhost ip6-localhost\n");
    seed_file("/etc/resolv.conf", "nameserver 10.0.2.3\nnameserver 1.1.1.1\n");
    seed_file("/etc/nsswitch.conf", "hosts: files dns\n");
    ramfs_register_vfs();
    if (ramfs_mount_at("/tmp", 01777) == 0)
        pr_info("tmpfs: mounted at /tmp (ram-backed)\n");
    devtmpfs_register_vfs();
    if (ramfs_mount_at("/dev/shm", 01777) == 0)
        pr_info("tmpfs: mounted at /dev/shm (ram-backed)\n");
    pr_info("fs: ramfs mounted at /\n");
}

#define FS_SEEN_MAX 32

static struct blkdev *fs_seen[FS_SEEN_MAX];
static u32 fs_seen_count;
static bool fs_seen_ready;

static bool fs_seen_has(struct blkdev *dev)
{
    for (u32 i = 0; i < fs_seen_count; i++)
        if (fs_seen[i] == dev)
            return true;
    return false;
}

static bool mount_path_used(const char *path)
{
    u32 n = vfs_mount_count();

    for (u32 i = 0; i < n; i++) {
        const char *p = NULL;

        if (vfs_mount_at(i, &p) == 0 && p && !strcmp(p, path))
            return true;
    }
    return false;
}

static void pick_mountpoint(const char *base, char *out, usize cap)
{
    for (u32 n = 1; n < 64; n++) {
        if (n == 1)
            snprintf(out, cap, "/%s", base);
        else
            snprintf(out, cap, "/%s%u", base, n);
        if (!mount_path_used(out))
            return;
    }
    snprintf(out, cap, "/%s-hot", base);
}

void fs_mount_seen_reset(void)
{
    fs_seen_count = 0;
    for (struct blkdev *dev = blkdev_first(); dev; dev = blkdev_next(dev)) {
        if (fs_seen_count >= FS_SEEN_MAX)
            break;
        fs_seen[fs_seen_count++] = dev;
    }
    fs_seen_ready = true;
}

void fs_mount_new_devices(void)
{
    char path[32];

    if (!fs_seen_ready)
        return;
    for (struct blkdev *dev = blkdev_first(); dev; dev = blkdev_next(dev)) {
        if (fs_seen_has(dev))
            continue;
        if (fs_seen_count >= FS_SEEN_MAX)
            return;
        fs_seen[fs_seen_count++] = dev;
        pick_mountpoint("mnt", path, sizeof(path));
        if (ext2_mount_dev(dev->name, path) == 0)
            continue;
        pick_mountpoint("fat", path, sizeof(path));
        if (fat32_mount_dev(dev->name, path) == 0)
            continue;
        pick_mountpoint("iso", path, sizeof(path));
        if (iso9660_mount_dev(dev->name, path) == 0)
            continue;
        pick_mountpoint("exfat", path, sizeof(path));
        if (exfat_mount_dev(dev->name, path) == 0)
            continue;
        pick_mountpoint("ntfs", path, sizeof(path));
        (void)ntfs_mount_dev(dev->name, path);
    }
}

static volatile bool mount_scan_pending;

void fxlow_mount_request(void)
{
    mount_scan_pending = true;
}

void fxlow_mount_poll(void)
{
    if (!mount_scan_pending)
        return;
    mount_scan_pending = false;
    fxlow_mount_scan();
}

void fxlow_mount_scan(void)
{
    int fat = fat32_mount_scan();
    int iso = iso9660_mount_scan();
    int exfat = exfat_mount_scan();
    int f2fs = f2fs_mount_scan();
    int ntfs = ntfs_mount_scan();

    if (fat != 0)
        pr_debug("fat32: no image found\n");
    if (iso != 0)
        pr_debug("iso9660: no image found\n");
    if (exfat != 0)
        pr_debug("exfat: no image found\n");
    if (f2fs != 0)
        pr_debug("f2fs: no image found\n");
    if (ntfs != 0)
        pr_debug("ntfs: no image found\n");
}

static void fs_ensure(void)
{
    if (!fs_ready)
        fs_init();
}

int ramfs_chmod(const char *path, u32 mode);
int ramfs_symlink(const char *path, const char *target);
int ramfs_mode(const char *path, u32 *mode);
int ramfs_meta(const char *path, u32 *mode, u32 *uid, u32 *gid, u32 *type);
int ramfs_chown(const char *path, u32 uid, u32 gid);

#define FS_ACC_R 4u
#define FS_ACC_W 2u
#define FS_ACC_X 1u

static int fs_check(const char *path, u32 want);
static int fs_check_parent(const char *path, u32 want);
static int fs_meta(const char *path, u32 *mode, u32 *uid, u32 *gid, u32 *type);
static void fs_adopt(const char *path);

static void resolve_user_path(const char *path, char *out, usize cap)
{
    struct task *t = sched_current();

    if (!path) {
        if (cap)
            out[0] = 0;
        return;
    }
    if (path[0] == '/' || !t || !t->cwd[0]) {
        strlcpy(out, path, cap);
    } else if (!strcmp(t->cwd, "/")) {
        snprintf(out, cap, "/%s", path);
    } else {
        snprintf(out, cap, "%s/%s", t->cwd, path);
    }
    if (t && (!strcmp(out, "/proc/self/exe") ||
              !strcmp(out, "/proc/thread-self/exe")) && t->exe_path[0])
        strlcpy(out, t->exe_path, cap);
    else if (t && (!strcmp(out, "/proc/self/cwd") ||
                   !strcmp(out, "/proc/thread-self/cwd")) && t->cwd[0])
        strlcpy(out, t->cwd, cap);
    {
        usize len = strlen(out);

        while (len > 1 && out[len - 1] == '/')
            out[--len] = 0;
    }
}

static void normalize_path(const char *in, char *out, usize cap)
{
    const char *p = in;
    usize o = 1;

    if (!out || cap < 2)
        return;
    out[0] = '/';
    while (*p && o + 1 < cap) {
        char comp[FS_NAME_MAX];
        usize n = 0;
        usize k;

        while (*p == '/')
            p++;
        if (!*p)
            break;
        while (*p && *p != '/' && n + 1 < sizeof(comp))
            comp[n++] = *p++;
        comp[n] = 0;
        if (!strcmp(comp, "."))
            continue;
        if (!strcmp(comp, "..")) {
            while (o > 1 && out[o - 1] != '/')
                o--;
            if (o > 1)
                o--;
            continue;
        }
        if (o > 1 && o + 1 < cap)
            out[o++] = '/';
        for (k = 0; comp[k] && o + 1 < cap; k++)
            out[o++] = comp[k];
    }
    out[o] = 0;
}

int fs_chdir(const char *path)
{
    char full[FS_PATH_MAX];
    struct task *t = sched_current();
    usize size = 0;
    u32 type = 0;

    if (!t || !path)
        return -EINVAL;
    {
        char joined[FS_PATH_MAX];
        char canon[FS_PATH_MAX];

        resolve_user_path(path, joined, sizeof(joined));
        normalize_path(joined, canon, sizeof(canon));
        resolve_user_path(canon, full, sizeof(full));
    }
    if (fs_stat(full, &size, &type) != 0)
        return -ENOENT;
    if (type != FS_TYPE_DIR)
        return -ENOTDIR;
    {
        int rc = fs_check(full, FS_ACC_X);

        if (rc != 0)
            return rc;
    }
    strlcpy(t->cwd, full, sizeof(t->cwd));
    return 0;
}

int fs_getcwd(char *buf, usize cap)
{
    struct task *t = sched_current();

    if (!t || !buf || cap == 0)
        return -EINVAL;
    strlcpy(buf, t->cwd[0] ? t->cwd : "/", cap);
    return 0;
}

static bool fs_is_root(void)
{
    struct task *t = sched_current();

    return !t || t->uid == 0;
}

static bool fs_perm_ok(u32 mode, u32 uid, u32 gid, u32 want)
{
    struct task *t = sched_current();
    u32 shift;

    if (!want)
        return true;
    if (fs_is_root())
        return true;
    if (!t)
        return false;
    if (t->uid == uid)
        shift = 6;
    else if (t->gid == gid)
        shift = 3;
    else
        shift = 0;
    return ((mode >> shift) & want) == want;
}

static int fs_meta(const char *path, u32 *mode, u32 *uid, u32 *gid, u32 *type)
{
    struct vfs_node *vn;
    int ret;

    vn = kmalloc(sizeof(*vn));
    if (!vn)
        return -ENOMEM;
    ret = vfs_resolve(path, vn);
    if (ret == 0) {
        if (mode)
            *mode = vn->mode;
        if (uid)
            *uid = vn->uid;
        if (gid)
            *gid = vn->gid;
        if (type)
            *type = (vn->type == VFS_DIR) ? FS_TYPE_DIR : FS_TYPE_FILE;
        kfree(vn);
        return 0;
    }
    kfree(vn);
    return ramfs_meta(path, mode, uid, gid, type);
}

static int fs_apply_meta(const char *path, u32 mode, u32 uid, u32 gid)
{
    if (vfs_set_meta(path, mode, uid, gid) == 0)
        return 0;
    if (ramfs_chmod(path, mode) != 0)
        return -EIO;
    return ramfs_chown(path, uid, gid) == 0 ? 0 : -EIO;
}

static int fs_check_as(const char *path, u32 want, const char *audit_path)
{
    u32 mode = 0, uid = 0, gid = 0;

    if (fs_meta(path, &mode, &uid, &gid, NULL) != 0)
        return -ENOENT;
    if (!fs_perm_ok(mode, uid, gid, want)) {
        audit_log("permission denied %s", audit_path);
        return -EACCES;
    }
    return 0;
}

static int fs_path_check(const char *path)
{
    usize n = 0;

    for (const char *p = path; ; p++) {
        if (*p == '/' || *p == 0) {
            if (n >= FS_NAME_MAX)
                return -ENAMETOOLONG;
            if (*p == 0)
                break;
            n = 0;
        } else {
            n++;
            if (n >= FS_NAME_MAX)
                return -ENAMETOOLONG;
        }
    }
    return 0;
}

static int fs_check(const char *path, u32 want)
{
    return fs_check_as(path, want, path);
}

static int fs_check_parent(const char *path, u32 want)
{
    char parent[FS_PATH_MAX];
    usize len = strlen(path);
    usize i = len;
    usize n;

    while (i > 0 && path[i - 1] != '/')
        i--;
    n = i ? i - 1 : 0;
    if (n == 0) {
        strlcpy(parent, "/", sizeof(parent));
    } else {
        if (n >= sizeof(parent))
            n = sizeof(parent) - 1;
        memcpy(parent, path, n);
        parent[n] = 0;
    }
    return fs_check_as(parent, want, path);
}

static void fs_adopt(const char *path)
{
    struct task *t = sched_current();
    u32 mode = 0, uid = 0, gid = 0;

    if (!t || !t->uid)
        return;
    if (fs_meta(path, &mode, &uid, &gid, NULL) != 0)
        return;
    fs_apply_meta(path, mode, t->uid, t->gid);
}

static int vfs_open_file(const char *path, int flags)
{
    struct vfs_node *vn;
    struct freax_fd *tbl;
    struct freax_fd *tbl2;
    u64 irq;
    int fd = -1;

    vn = kmalloc(sizeof(*vn));
    if (!vn)
        return -1;
    if (flags & FS_O_CREAT) {
        if (vfs_resolve(path, vn) == 0) {
            if ((flags & FS_O_EXCL) || vn->type != VFS_FILE) {
                kfree(vn);
                return (flags & FS_O_EXCL) ? -EEXIST : -1;
            }
            if ((flags & FS_O_TRUNC) && vfs_truncate(path, 0) != 0) {
                kfree(vn);
                return -1;
            }
        } else {
            if (vfs_create_node(path, vn) != 0) {
                kfree(vn);
                return -1;
            }
            fs_adopt(path);
        }
    } else if (vfs_resolve(path, vn) != 0 ||
               (vn->type != VFS_FILE &&
                (vn->type != VFS_DIR || flags != FS_O_RDONLY))) {
        kfree(vn);
        return -1;
    }
    {
    struct ramfs_inode *rinode = NULL;
    const char *resolved = vn->path[0] ? vn->path : path;

    if (vn->type == VFS_FILE && ramfs_is_ramfs_path(resolved))
        rinode = ramfs_resolve(resolved);
    tbl = fd_table();
    tbl2 = tbl;
    struct fx_fpos *fp = fpos_new(0);
    if (!fp) {
        kfree(vn);
        return -ENOMEM;
    }
    for (u32 i = 0; i < 3; i++)
        tbl2[i].used = 1;
    irq = spin_lock_irqsave(&fd_lock);
    for (u32 i = 0; i < FS_MAX_FDS; i++) {
        if (tbl[i].used)
            continue;
        tbl[i].used = 1;
        tbl[i].inode = rinode;
        tbl[i].vnode = vn;
        tbl[i].pipe = NULL;
        tbl[i].ipc = NULL;
        tbl[i].fpos = fp;
        fp = NULL;
        tbl[i].flags = flags;
        tbl[i].append = 0;
        tbl[i].status = 0;
        tbl[i].ipc_type = 0;
        tbl[i].unlink_on_close = 0;
        tbl[i].policy_protected = security_file_protected(path);
        strlcpy(tbl[i].path, path, sizeof(tbl[i].path));
        fd = (int)i;
        break;
    }
    spin_unlock_irqrestore(&fd_lock, irq);
    if (fp)
        fpos_put(fp);
    if (fd < 0) {
        kfree(vn);
        if (rinode)
            ramfs_put(rinode);
    }
    return fd;
    }
}

int fs_open(const char *path, int flags)
{
    char full[FS_PATH_MAX];

    struct ramfs_inode *inode;
    struct freax_fd *tbl;
    u64 irq;
    int fd = -1;
    int ret;

    int vfd;
    usize existing_size = 0;
    u32 existing_type = 0;
    int exists;

    fs_ensure();
    resolve_user_path(path, full, sizeof(full));
    path = full;
    if (!path || !*path)
        return -EINVAL;
    if (fs_path_check(path) != 0)
        return -ENAMETOOLONG;
    if (flags < FS_O_RDONLY ||
        (flags & ~(FS_O_WRONLY | FS_O_RDWR | FS_O_CREAT | FS_O_TRUNC |
                   FS_O_EXCL)) ||
        ((flags & (FS_O_WRONLY | FS_O_RDWR)) ==
         (FS_O_WRONLY | FS_O_RDWR)) ||
        ((flags & FS_O_TRUNC) && (flags & (FS_O_WRONLY | FS_O_RDWR)) == 0))
        return -EINVAL;
    {
        struct task *t = sched_current();
        struct freax_fd *tbl = fd_table();

        if (t && t->rlimit_nofile) {
            u32 used = 0;

            for (u32 i = 0; i < FS_MAX_FDS; i++)
                if (tbl[i].used)
                    used++;
            if (used >= t->rlimit_nofile)
                return -EMFILE;
        }
    }
    {
        int rc;

        exists = fs_stat(path, &existing_size, &existing_type) == 0;
        if ((flags & FS_O_CREAT) && !exists)
            rc = fs_check_parent(path, FS_ACC_W | FS_ACC_X);
        else
            rc = fs_check(path, (flags & (FS_O_WRONLY | FS_O_RDWR)) ?
                          FS_ACC_W : FS_ACC_R);
        if (rc != 0)
            return rc;
    }
    ret = security_file_open(path, flags);
    if (ret != 0)
        return ret;
    if ((flags & FS_O_CREAT) && !exists) {
        ret = security_inode_change(path, SECURITY_CREATE);
        if (ret != 0)
            return ret;
    }
    vfd = vfs_open_file(path, flags);
    if (vfd >= 0)
        return vfd;
    if (vfd == -EEXIST)
        return vfd;
    if (flags & FS_O_CREAT) {
        if (vfs_path_on_submount(path) && !ramfs_is_ramfs_path(path))
            return -EROFS;
        ret = ramfs_create(path, FS_TYPE_FILE);
        if (ret < 0 && ret != -EEXIST)
            return ret;
        if (ret == -EEXIST && (flags & FS_O_EXCL))
            return -EEXIST;
    }
    inode = ramfs_resolve(path);
    if (!inode)
        return -ENOENT;
    if (ramfs_type(inode) != FS_TYPE_FILE) {
        if (ramfs_type(inode) != FS_TYPE_DIR || flags != FS_O_RDONLY) {
            ramfs_put(inode);
            return -EISDIR;
        }
    }
    if (flags & FS_O_TRUNC) {
        ret = ramfs_truncate_inode(inode, 0);
        if (ret < 0) {
            ramfs_put(inode);
            return ret;
        }
    }
    tbl = fd_table();
    for (u32 i = 0; i < 3; i++)
        tbl[i].used = 1;
    struct fx_fpos *fp = fpos_new(0);
    if (!fp) {
        ramfs_put(inode);
        return -ENOMEM;
    }
    irq = spin_lock_irqsave(&fd_lock);
    for (u32 i = 0; i < FS_MAX_FDS; i++) {
        if (tbl[i].used)
            continue;
        tbl[i].used = 1;
        tbl[i].inode = inode;
        tbl[i].vnode = NULL;
        tbl[i].pipe = NULL;
        tbl[i].ipc = NULL;
        tbl[i].fpos = fp;
        fp = NULL;
        tbl[i].flags = flags;
        tbl[i].append = 0;
        tbl[i].status = 0;
        tbl[i].ipc_type = 0;
        tbl[i].unlink_on_close = 0;
        tbl[i].policy_protected = security_file_protected(path);
        strlcpy(tbl[i].path, path, sizeof(tbl[i].path));
        fd = (int)i;
        break;
    }
    spin_unlock_irqrestore(&fd_lock, irq);
    if (fp)
        fpos_put(fp);
    if (fd < 0) {
        ramfs_put(inode);
        return -EMFILE;
    }
    return fd;
}

int fs_lseek(int fd, long offset, int whence)
{
    struct freax_fd *file;
    struct freax_fd *tbl;
    usize base = 0;
    usize size = 0;
    u32 type = 0;
    u64 irq;
    long next;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return -EBADF;
    tbl = fd_table();
    irq = spin_lock_irqsave(&fd_lock);
    file = &tbl[fd];
    if (!file->used) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    if (file->pipe || file->ipc) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -ESPIPE;
    }
    base = file->fpos ? file->fpos->pos : 0;
    if (whence == SEEK_END) {
        char path[FS_PATH_MAX];
        void *inode = file->inode;

        strlcpy(path, file->path, sizeof(path));
        spin_unlock_irqrestore(&fd_lock, irq);
        if (inode)
            base = ramfs_inode_size((struct ramfs_inode *)inode);
        else if (!path[0] || fs_stat(path, &size, &type) != 0)
            return -EINVAL;
        else
            base = size;
        irq = spin_lock_irqsave(&fd_lock);
        file = &tbl[fd];
    } else if (whence == SEEK_SET) {
        base = 0;
    } else if (whence != SEEK_CUR) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EINVAL;
    }
    next = (long)base + offset;
    if (next < 0 || (usize)next > FS_FILE_MAX) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EINVAL;
    }
    if (file->fpos)
        file->fpos->pos = (usize)next;
    spin_unlock_irqrestore(&fd_lock, irq);
    return next;
}

int fs_read(int fd, void *buf, usize len)
{
    struct freax_fd *file;
    struct freax_fd *tbl;
    struct ramfs_inode *inode = NULL;
    void *vnode = NULL;
    int file_flags;
    usize pos;
    u64 irq;
    int ret;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return -EBADF;
    if (!buf && len)
        return -EFAULT;
    tbl = fd_table();
    irq = spin_lock_irqsave(&fd_lock);
    file = &tbl[fd];
    if (!file->used || (!file->inode && !file->vnode && !file->pipe && !file->ipc)) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    inode = file->inode;
    vnode = file->vnode;
    file_flags = file->flags;
    pos = file->fpos ? file->fpos->pos : 0;
    if (file->ipc) {
        void *ipc = file->ipc;
        u32 type = file->ipc_type;
        int status = (int)file->status;
        int ir;

        spin_unlock_irqrestore(&fd_lock, irq);
        ir = ipc_read(ipc, type, buf, len, status);
        if (type == FX_IPC_UNIX && len >= 16) {
            struct task *dt = sched_current();
            if (dt && (dt->flags & TF_LINUX_ABI))
                pr_info("URD %d/%d fd=%d len=%lu r=%d h=%02x%02x%02x%02x\n",
                        dt->pid, dt->tgid, fd, (unsigned long)len, ir,
                        ir > 0 ? ((u8*)buf)[0] : 0,
                        ir > 1 ? ((u8*)buf)[1] : 0,
                        ir > 2 ? ((u8*)buf)[2] : 0,
                        ir > 3 ? ((u8*)buf)[3] : 0);
        }
        return ir;
    }
    if (file->pipe) {
        struct fx_pipe *pp = file->pipe;
        bool nb = (file->status & FS_O_NONBLOCK) != 0;

        spin_unlock_irqrestore(&fd_lock, irq);
        return fx_pipe_read(pp, buf, len, nb);
    }
    spin_unlock_irqrestore(&fd_lock, irq);
    if ((file_flags & FS_O_WRONLY) != 0)
        ret = -EBADF;
    else if (inode)
        ret = ramfs_type(inode) != FS_TYPE_FILE ? -EISDIR :
              ramfs_read_at(inode, buf, len, pos);
    else if (vnode)
        ret = ((struct vfs_node *)vnode)->type == VFS_DIR
              ? -EISDIR : vfs_read(vnode, buf, len, pos);
    else
        ret = -EBADF;
    if (ret > 0) {
        irq = spin_lock_irqsave(&fd_lock);
        if (tbl[fd].fpos)
            tbl[fd].fpos->pos += (usize)ret;
        spin_unlock_irqrestore(&fd_lock, irq);
    }
    return ret;
}

int fs_fd_set_append(int fd)
{
    struct freax_fd *tbl = fd_table();
    u64 irq;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return -EBADF;
    irq = spin_lock_irqsave(&fd_lock);
    if (!tbl[fd].used) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    tbl[fd].append = 1;
    spin_unlock_irqrestore(&fd_lock, irq);
    return 0;
}

int fs_write(int fd, void *buf, usize len)
{
    struct freax_fd *file;
    struct freax_fd *tbl;
    struct ramfs_inode *inode;
    void *vnode;
    bool protected_file;
    bool append;
    int file_flags;
    usize pos;
    u64 irq;
    int ret;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return -EBADF;
    if (!buf && len)
        return -EFAULT;
    tbl = fd_table();
    irq = spin_lock_irqsave(&fd_lock);
    file = &tbl[fd];
    if (!file->used || (!file->inode && !file->vnode && !file->pipe && !file->ipc)) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    inode = file->inode;
    vnode = file->vnode;
    protected_file = file->policy_protected;
    append = file->append != 0;
    file_flags = file->flags;
    pos = file->fpos ? file->fpos->pos : 0;
    if (file->ipc) {
        void *ipc = file->ipc;
        u32 type = file->ipc_type;
        int status = (int)file->status;
        spin_unlock_irqrestore(&fd_lock, irq);
        return ipc_write(ipc, type, buf, len, status);
    }
    if (file->pipe) {
        struct fx_pipe *pp = file->pipe;
        bool wr = file->flags == FS_O_WRONLY;
        bool nb = (file->status & FS_O_NONBLOCK) != 0;

        spin_unlock_irqrestore(&fd_lock, irq);
        if (!wr)
            return -EBADF;
        return fx_pipe_write(pp, buf, len, nb);
    }
    spin_unlock_irqrestore(&fd_lock, irq);
    if ((file_flags & (FS_O_WRONLY | FS_O_RDWR)) == 0)
        return -EBADF;
    if (append) {
        usize size = 0;
        u32 type = 0;

        if (file->path[0] && fs_stat(file->path, &size, &type) == 0)
            pos = size;
    }
    ret = security_file_write(protected_file);
    if (ret != 0)
        return ret;
    if (inode) {
        if (ramfs_type(inode) != FS_TYPE_FILE)
            ret = -EISDIR;
        else
            ret = ramfs_write_at(inode, buf, len, pos);
    } else if (vnode) {
        if (((struct vfs_node *)vnode)->type == VFS_DIR)
            return -EISDIR;
        ret = vfs_write(vnode, buf, len, pos);
    } else {
        ret = -EBADF;
    }
    if (ret > 0) {
        irq = spin_lock_irqsave(&fd_lock);
        if (tbl[fd].fpos)
            tbl[fd].fpos->pos += (usize)ret;
        spin_unlock_irqrestore(&fd_lock, irq);
    }
    return ret;
}

int fs_fd_is_valid(int fd)
{
    struct freax_fd *tbl;
    u64 irq;
    int ok;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return 0;
    tbl = fd_table();
    irq = spin_lock_irqsave(&fd_lock);
    ok = tbl[fd].used != 0;
    spin_unlock_irqrestore(&fd_lock, irq);
    return ok;
}

int fs_fd_path(int fd, char *buf, usize cap)
{
    struct freax_fd *tbl;
    u64 irq;

    if (fd < 0 || fd >= FS_MAX_FDS || !buf || !cap)
        return -EBADF;
    tbl = fd_table();
    irq = spin_lock_irqsave(&fd_lock);
    if (!tbl[fd].used || !tbl[fd].path[0]) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    strlcpy(buf, tbl[fd].path, cap);
    spin_unlock_irqrestore(&fd_lock, irq);
    return 0;
}

int fs_fsync(int fd)
{
    struct freax_fd *file;
    struct freax_fd *tbl;
    void *vnode;
    u64 irq;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return -EBADF;
    tbl = fd_table();
    irq = spin_lock_irqsave(&fd_lock);
    file = &tbl[fd];
    if (!file->used) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    vnode = file->vnode;
    spin_unlock_irqrestore(&fd_lock, irq);
    if (!vnode)
        return 0;
    return vfs_fsync((struct vfs_node *)vnode);
}

static int split_parent(const char *path, char *dir, usize dircap,
                        char *name, usize namecap)
{
    usize len = strlen(path);
    usize cut = len;

    while (cut > 0 && path[cut - 1] != '/')
        cut--;
    if (cut == 0 || cut >= dircap || len - cut >= namecap)
        return -EINVAL;
    memcpy(dir, path, cut - 1 > 0 ? cut - 1 : 0);
    dir[cut - 1 > 0 ? cut - 1 : 0] = 0;
    strlcpy(name, path + cut, namecap);
    if (!dir[0])
        strlcpy(dir, "/", dircap);
    return 0;
}

int fs_sync_path(const char *path)
{
    char full[FS_PATH_MAX];
    struct vfs_node *vn;
    int ret;

    if (!path)
        return -EINVAL;
    resolve_user_path(path, full, sizeof(full));
    vn = kmalloc(sizeof(*vn));
    if (!vn)
        return -ENOMEM;
    if (vfs_resolve(full, vn) != 0) {
        kfree(vn);
        return -ENOENT;
    }
    ret = vfs_fsync(vn);
    kfree(vn);
    return ret;
}

int fs_rename(const char *oldpath, const char *newpath)
{
    char oldc[FS_PATH_MAX];
    char newc[FS_PATH_MAX];
    char od[FS_PATH_MAX], nd[FS_PATH_MAX];
    char on[FS_NAME_MAX], nn[FS_NAME_MAX];
    struct ramfs_inode *ri;
    struct vfs_node *ov, *nv;
    int ret;

    if (!oldpath || !newpath)
        return -EINVAL;
    resolve_user_path(oldpath, oldc, sizeof(oldc));
    resolve_user_path(newpath, newc, sizeof(newc));
    ri = ramfs_resolve(oldc);
    if (ri) {
        ramfs_put(ri);
        return ramfs_rename(oldc, newc);
    }
    ret = split_parent(oldc, od, sizeof(od), on, sizeof(on));
    if (ret)
        return ret;
    ret = split_parent(newc, nd, sizeof(nd), nn, sizeof(nn));
    if (ret)
        return ret;
    ov = kmalloc(sizeof(*ov));
    nv = kmalloc(sizeof(*nv));
    if (!ov || !nv) {
        kfree(ov);
        kfree(nv);
        return -ENOMEM;
    }
    if (vfs_resolve(od, ov) != 0 || vfs_resolve(nd, nv) != 0) {
        kfree(ov);
        kfree(nv);
        return -ENOENT;
    }
    if (ov->priv != nv->priv) {
        kfree(ov);
        kfree(nv);
        return -EXDEV;
    }
    ret = vfs_rename(ov, on, nv, nn);
    kfree(ov);
    kfree(nv);
    return ret;
}

void *fs_fd_inode_keep(int fd)
{
    struct freax_fd *tbl = fd_table();
    void *inode = NULL;
    u64 irq;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return NULL;
    irq = spin_lock_irqsave(&fd_lock);
    if (tbl[fd].used && tbl[fd].inode) {
        inode = tbl[fd].inode;
        ramfs_get((struct ramfs_inode *)inode);
    }
    spin_unlock_irqrestore(&fd_lock, irq);
    return inode;
}

int fs_fd_unlink_on_close(int fd)
{
    struct freax_fd *tbl = fd_table();
    u64 irq;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return -EBADF;
    irq = spin_lock_irqsave(&fd_lock);
    if (!tbl[fd].used) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    tbl[fd].unlink_on_close = 1;
    spin_unlock_irqrestore(&fd_lock, irq);
    return 0;
}

int fs_close(int fd)
{
    struct ramfs_inode *inode;
    struct freax_fd *tbl;
    struct fx_fpos *fpos;
    void *ipc = NULL;
    int forget_epoll = 1;
    u64 irq;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return -EBADF;
    tbl = fd_table();
    irq = spin_lock_irqsave(&fd_lock);
    if (!tbl[fd].used) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    inode = tbl[fd].inode;
    fpos = tbl[fd].fpos;
    tbl[fd].fpos = NULL;
    if (tbl[fd].ipc) {
        struct ipc_hdr *h = tbl[fd].ipc;

        /* A forked/cloned fd still holds the same IPC object; only the
         * final close of the file description should drop epoll entries. */
        if (__atomic_load_n(&h->refs, __ATOMIC_ACQUIRE) > 1)
            forget_epoll = 0;
    }
    if (tbl[fd].pipe) {
        bool wr = tbl[fd].flags == FS_O_WRONLY;

        spin_unlock_irqrestore(&fd_lock, irq);
        fx_pipe_put(tbl[fd].pipe, wr);
        irq = spin_lock_irqsave(&fd_lock);
        tbl[fd].pipe = NULL;
    }
    if (tbl[fd].ipc) {
        ipc = tbl[fd].ipc;
        tbl[fd].ipc = NULL;
    }
    if (tbl[fd].vnode)
        kfree(tbl[fd].vnode);
    tbl[fd].vnode = NULL;
    {
        int unlink_now = tbl[fd].unlink_on_close;
        char path[FS_PATH_MAX];

        strlcpy(path, tbl[fd].path, sizeof(path));
        tbl[fd].unlink_on_close = 0;
        tbl[fd].used = 0;
        tbl[fd].inode = NULL;
        if (unlink_now && path[0]) {
            spin_unlock_irqrestore(&fd_lock, irq);
            fs_unlink(path);
            irq = spin_lock_irqsave(&fd_lock);
        }
    }
    tbl[fd].flags = 0;
    tbl[fd].ipc_type = 0;
    tbl[fd].status = 0;
    tbl[fd].policy_protected = 0;
    tbl[fd].path[0] = 0;
    spin_unlock_irqrestore(&fd_lock, irq);
    fpos_put(fpos);
    if (ipc)
        ipc_put(ipc);
    if (forget_epoll)
        lx_epoll_forget_fd((long)fd, ipc);
    ramfs_put(inode);
    return 0;
}

int fs_pipe(int *out)
{
    struct freax_fd *tbl = fd_table();
    struct fx_pipe *p = fx_pipe_create();
    int rfd = -1;
    int wfd = -1;
    u64 irq;

    if (!p)
        return -ENOMEM;
    irq = spin_lock_irqsave(&fd_lock);
    for (u32 i = 0; i < FS_MAX_FDS; i++) {
        if (tbl[i].used)
            continue;
        if (rfd < 0) {
            rfd = (int)i;
            continue;
        }
        wfd = (int)i;
        break;
    }
    if (rfd < 0 || wfd < 0) {
        spin_unlock_irqrestore(&fd_lock, irq);
        fx_pipe_put(p, false);
        fx_pipe_put(p, true);
        return -EMFILE;
    }
    memset(&tbl[rfd], 0, sizeof(tbl[rfd]));
    memset(&tbl[wfd], 0, sizeof(tbl[wfd]));
    tbl[rfd].used = 1;
    tbl[rfd].pipe = p;
    tbl[rfd].flags = FS_O_RDONLY;
    tbl[wfd].used = 1;
    tbl[wfd].pipe = p;
    tbl[wfd].flags = FS_O_WRONLY;
    spin_unlock_irqrestore(&fd_lock, irq);
    out[0] = rfd;
    out[1] = wfd;
    return 0;
}

int fs_dup_min(int oldfd, int minfd, int cloexec)
{
    struct freax_fd *tbl = fd_table();
    u64 irq;
    int fd = -1;

    if (oldfd < 0 || oldfd >= FS_MAX_FDS || minfd < 0 || minfd >= FS_MAX_FDS)
        return -EBADF;
    irq = spin_lock_irqsave(&fd_lock);
    if (!tbl[oldfd].used) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    for (int i = minfd; i < FS_MAX_FDS; i++) {
        if (!tbl[i].used) {
            fd = i;
            break;
        }
    }
    spin_unlock_irqrestore(&fd_lock, irq);
    if (fd < 0)
        return -EMFILE;
    if (fs_dup2(oldfd, fd) < 0)
        return -EMFILE;
    if (cloexec)
        fs_fd_set_cloexec(fd, 1);
    return fd;
}

int fs_dup(int oldfd)
{
    struct freax_fd *tbl = fd_table();
    u64 irq;
    int fd = -1;

    if (oldfd < 0 || oldfd >= FS_MAX_FDS)
        return -EBADF;
    irq = spin_lock_irqsave(&fd_lock);
    if (!tbl[oldfd].used) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    for (int i = 0; i < FS_MAX_FDS; i++) {
        if (!tbl[i].used) {
            fd = i;
            break;
        }
    }
    spin_unlock_irqrestore(&fd_lock, irq);
    if (fd < 0)
        return -EMFILE;
    return fs_dup2(oldfd, fd);
}

int fs_dup2(int oldfd, int newfd)
{
    struct freax_fd *tbl = fd_table();
    struct ramfs_inode *inode;
    struct ramfs_inode *old_inode = NULL;
    struct fx_pipe *pp;
    struct fx_pipe *old_pipe = NULL;
    void *ipc;
    void *old_ipc = NULL;
    struct vfs_node *old_vnode = NULL;
    struct vfs_node *vnode = NULL;
    struct fx_fpos *old_fpos = NULL;
    bool old_write = false;
    u64 irq;

    if (oldfd < 0 || oldfd >= FS_MAX_FDS || newfd < 0 || newfd >= FS_MAX_FDS)
        return -EBADF;
    if (oldfd == newfd)
        return newfd;
    irq = spin_lock_irqsave(&fd_lock);
    if (!tbl[oldfd].used) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    bool need_vnode = tbl[oldfd].vnode != NULL;

    spin_unlock_irqrestore(&fd_lock, irq);
    if (need_vnode) {
        vnode = kmalloc(sizeof(*vnode));
        if (!vnode)
            return -ENOMEM;
    }
    irq = spin_lock_irqsave(&fd_lock);
    if (!tbl[oldfd].used || (tbl[oldfd].vnode != NULL) != need_vnode) {
        spin_unlock_irqrestore(&fd_lock, irq);
        kfree(vnode);
        return -EBADF;
    }
    if (vnode)
        memcpy(vnode, tbl[oldfd].vnode, sizeof(*vnode));
    inode = tbl[oldfd].inode;
    pp = tbl[oldfd].pipe;
    ipc = tbl[oldfd].ipc;
    if (inode)
        ramfs_get(inode);
    if (pp)
        fx_pipe_get(pp, tbl[oldfd].flags == FS_O_WRONLY);
    if (ipc)
        ipc_get(ipc);
    fpos_get(tbl[oldfd].fpos);
    if (tbl[newfd].used) {
        old_inode = tbl[newfd].inode;
        old_pipe = tbl[newfd].pipe;
        old_ipc = tbl[newfd].ipc;
        old_vnode = tbl[newfd].vnode;
        old_fpos = tbl[newfd].fpos;
        old_write = tbl[newfd].flags == FS_O_WRONLY;
    }
    tbl[newfd] = tbl[oldfd];
    tbl[newfd].cloexec = 0; /* Linux dup2 clears FD_CLOEXEC */
    tbl[newfd].vnode = vnode;
    spin_unlock_irqrestore(&fd_lock, irq);
    if (old_pipe)
        fx_pipe_put(old_pipe, old_write);
    if (old_ipc)
        ipc_put(old_ipc);
    if (old_inode)
        ramfs_put(old_inode);
    kfree(old_vnode);
    fpos_put(old_fpos);
    return newfd;
}


int fs_fd_export(int fd, struct freax_fd **out)
{
    struct freax_fd *tbl = fd_table();
    struct freax_fd *copy;
    struct vfs_node *vnode = NULL;
    u64 irq;

    if (!out || fd < 0 || fd >= FS_MAX_FDS)
        return -EBADF;
    *out = NULL;
    copy = kmalloc(sizeof(*copy));
    if (!copy)
        return -ENOMEM;
    irq = spin_lock_irqsave(&fd_lock);
    if (!tbl[fd].used) {
        spin_unlock_irqrestore(&fd_lock, irq);
        kfree(copy);
        return -EBADF;
    }
    if (tbl[fd].vnode) {
        vnode = kmalloc(sizeof(*vnode));
        if (!vnode) {
            spin_unlock_irqrestore(&fd_lock, irq);
            kfree(copy);
            return -ENOMEM;
        }
        memcpy(vnode, tbl[fd].vnode, sizeof(*vnode));
    }
    memcpy(copy, &tbl[fd], sizeof(*copy));
    copy->vnode = vnode;
    copy->cloexec = 0;
    fpos_get(copy->fpos);
    if (copy->inode)
        ramfs_get((struct ramfs_inode *)copy->inode);
    if (copy->pipe)
        fx_pipe_get((struct fx_pipe *)copy->pipe,
                    copy->flags == FS_O_WRONLY);
    if (copy->ipc)
        ipc_get(copy->ipc);
    spin_unlock_irqrestore(&fd_lock, irq);
    *out = copy;
    return 0;
}

void fs_fd_export_put(struct freax_fd *f)
{
    if (!f)
        return;
    if (f->pipe)
        fx_pipe_put((struct fx_pipe *)f->pipe, f->flags == FS_O_WRONLY);
    if (f->ipc)
        ipc_put(f->ipc);
    if (f->inode)
        ramfs_put((struct ramfs_inode *)f->inode);
    kfree(f->vnode);
    fpos_put(f->fpos);
    kfree(f);
}

int fs_fd_install_export(struct freax_fd *f, int cloexec)
{
    struct freax_fd *tbl;
    u64 irq;
    int fd = -1;

    if (!f)
        return -EINVAL;
    tbl = fd_table();
    irq = spin_lock_irqsave(&fd_lock);
    for (u32 i = 0; i < FS_MAX_FDS; i++) {
        if (tbl[i].used)
            continue;
        tbl[i] = *f;
        tbl[i].used = 1;
        tbl[i].cloexec = cloexec ? 1 : 0;
        fd = (int)i;
        break;
    }
    spin_unlock_irqrestore(&fd_lock, irq);
    if (fd < 0)
        return -EMFILE;
    kfree(f); /* fd entry took over the cloned refs */
    return fd;
}

int fs_fd_redirected(int fd)
{
    struct freax_fd *tbl = fd_table();
    u64 irq;
    int r;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return 0;
    irq = spin_lock_irqsave(&fd_lock);
    r = tbl[fd].used && (tbl[fd].pipe || tbl[fd].inode || tbl[fd].vnode ||
                         tbl[fd].ipc);
    spin_unlock_irqrestore(&fd_lock, irq);
    return r ? 1 : 0;
}

int fs_poll(int fd)
{
    struct freax_fd *tbl = fd_table();
    u64 irq;
    int ready = 0;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return -EBADF;
    irq = spin_lock_irqsave(&fd_lock);
    if (tbl[fd].used && tbl[fd].ipc) {
        void *ipc = tbl[fd].ipc;
        u32 type = tbl[fd].ipc_type;
        spin_unlock_irqrestore(&fd_lock, irq);
        return ipc_poll(ipc, type);
    }
    if (tbl[fd].used && tbl[fd].pipe) {
        struct fx_pipe *p = tbl[fd].pipe;

        spin_unlock_irqrestore(&fd_lock, irq);
        return fx_pipe_pending(p) > 0;
    }
    spin_unlock_irqrestore(&fd_lock, irq);
    (void)ready;
    return 0;
}

int fs_fd_alloc_ipc(void *ipc, u32 ipc_type, int flags, int status)
{
    struct freax_fd *tbl;
    u64 irq;
    int fd = -1;

    if (!ipc)
        return -EINVAL;
    tbl = fd_table();
    irq = spin_lock_irqsave(&fd_lock);
    for (u32 i = 0; i < FS_MAX_FDS; i++) {
        if (tbl[i].used)
            continue;
        memset(&tbl[i], 0, sizeof(tbl[i]));
        tbl[i].used = 1;
        tbl[i].ipc = ipc;
        tbl[i].ipc_type = ipc_type;
        tbl[i].flags = flags;
        tbl[i].status = (u32)status;
        fd = (int)i;
        break;
    }
    spin_unlock_irqrestore(&fd_lock, irq);
    return fd < 0 ? -EMFILE : fd;
}

int fs_fd_ipc(int fd, void **obj, u32 *ipc_type, int *status)
{
    struct freax_fd *tbl;
    u64 irq;

    if (fd < 0 || fd >= FS_MAX_FDS || !obj)
        return -EBADF;
    tbl = fd_table();
    irq = spin_lock_irqsave(&fd_lock);
    if (!tbl[fd].used || !tbl[fd].ipc) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    *obj = tbl[fd].ipc;
    if (ipc_type)
        *ipc_type = tbl[fd].ipc_type;
    if (status)
        *status = (int)tbl[fd].status;
    spin_unlock_irqrestore(&fd_lock, irq);
    return 0;
}

int fs_fcntl(int fd, int cmd, long arg)
{
    struct freax_fd *tbl = fd_table();
    u64 irq;
    int ret;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return -EBADF;
    irq = spin_lock_irqsave(&fd_lock);
    if (!tbl[fd].used) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    if (!tbl[fd].pipe && !tbl[fd].ipc && !tbl[fd].inode && !tbl[fd].vnode) {
        if (fd < 3 && cmd == 3)
            ret = 2; /* stdio tty: O_RDWR */
        else if (fd < 3 && cmd == 4)
            ret = 0;
        else
            ret = -EINVAL;
        spin_unlock_irqrestore(&fd_lock, irq);
        return ret;
    }
    if (cmd == 3) {
        int acc = tbl[fd].flags & (FS_O_WRONLY | FS_O_RDWR);

        ret = (int)(tbl[fd].status |
                    (acc == FS_O_RDWR ? 2u :
                     (acc & FS_O_WRONLY) ? 1u : 0u));
    } else if (cmd == 4) {
        tbl[fd].status = (u32)arg & FS_O_NONBLOCK;
        ret = 0;
    } else {
        ret = -EINVAL;
    }
    spin_unlock_irqrestore(&fd_lock, irq);
    return ret;
}

int fs_fd_is_open(int fd)
{
    struct freax_fd *tbl = fd_table();
    u64 irq;
    int open;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return 0;
    irq = spin_lock_irqsave(&fd_lock);
    open = tbl[fd].used ? 1 : 0;
    spin_unlock_irqrestore(&fd_lock, irq);
    return open;
}

void *fs_fd_ident(int fd)
{
    struct freax_fd *tbl = fd_table();
    void *ident = NULL;
    u64 irq;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return NULL;
    irq = spin_lock_irqsave(&fd_lock);
    if (tbl[fd].used) {
        if (tbl[fd].ipc)
            ident = tbl[fd].ipc;
        else if (tbl[fd].pipe)
            ident = tbl[fd].pipe;
        else if (tbl[fd].inode)
            ident = tbl[fd].inode;
    }
    spin_unlock_irqrestore(&fd_lock, irq);
    return ident;
}

int fs_fd_has_ipc(void *obj)
{
    struct freax_fd *tbl = fd_table();
    u64 irq;
    int found = 0;

    if (!obj)
        return 0;
    irq = spin_lock_irqsave(&fd_lock);
    for (u32 i = 0; i < FS_MAX_FDS; i++) {
        if (tbl[i].used && tbl[i].ipc == obj) {
            found = 1;
            break;
        }
    }
    spin_unlock_irqrestore(&fd_lock, irq);
    return found;
}

int fs_fd_get_cloexec(int fd)
{
    struct freax_fd *tbl = fd_table();
    u64 irq;
    int v;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return -EBADF;
    irq = spin_lock_irqsave(&fd_lock);
    if (!tbl[fd].used) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    v = tbl[fd].cloexec ? 1 : 0;
    spin_unlock_irqrestore(&fd_lock, irq);
    return v;
}

int fs_fd_set_cloexec(int fd, int on)
{
    struct freax_fd *tbl = fd_table();
    u64 irq;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return -EBADF;
    irq = spin_lock_irqsave(&fd_lock);
    if (!tbl[fd].used) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    tbl[fd].cloexec = on ? 1 : 0;
    spin_unlock_irqrestore(&fd_lock, irq);
    return 0;
}

void fs_close_cloexec(void)
{
    struct freax_fd *tbl = fd_table();
    u64 irq;

    for (u32 i = 0; i < FS_MAX_FDS; i++) {
        int close_it;

        irq = spin_lock_irqsave(&fd_lock);
        close_it = tbl[i].used && tbl[i].cloexec;
        spin_unlock_irqrestore(&fd_lock, irq);
        if (close_it)
            (void)fs_close((int)i);
    }
}

int fs_fd_pipe_pending_count(int fd, usize *out)
{
    struct freax_fd *tbl = fd_table();
    u64 irq;
    int is_pipe = 0;
    usize pending = 0;

    if (fd < 0 || fd >= FS_MAX_FDS || !out)
        return 0;
    irq = spin_lock_irqsave(&fd_lock);
    if (tbl[fd].used && tbl[fd].pipe) {
        is_pipe = 1;
        pending = (usize)fx_pipe_pending(tbl[fd].pipe);
    }
    spin_unlock_irqrestore(&fd_lock, irq);
    if (is_pipe)
        *out = pending;
    return is_pipe;
}

int fs_write_small_text(const char *path, const char *text)
{
    struct ramfs_inode *inode;
    int ret;

    if (!path || !text)
        return -EINVAL;
    inode = ramfs_resolve(path);
    if (!inode) {
        ret = ramfs_create(path, FS_TYPE_FILE);
        if (ret != 0)
            return ret;
        inode = ramfs_resolve(path);
    }
    if (!inode)
        return -ENOENT;
    if (ramfs_type(inode) != FS_TYPE_FILE) {
        ramfs_put(inode);
        return -EISDIR;
    }
    ret = ramfs_truncate_inode(inode, 0);
    if (ret == 0)
        ret = ramfs_write_at(inode, text, strlen(text), 0);
    ramfs_put(inode);
    return ret;
}

int fs_create(const char *path)
{
    char full[FS_PATH_MAX];
    int ret;

    fs_ensure();
    resolve_user_path(path, full, sizeof(full));
    path = full;
    {
        int rc = fs_check_parent(path, FS_ACC_W | FS_ACC_X);

        if (rc != 0)
            return rc;
    }
    ret = security_inode_change(path, SECURITY_CREATE);
    if (ret != 0)
        return ret;
    ret = ramfs_create(path, FS_TYPE_FILE);
    if (ret == 0)
        fs_adopt(path);
    return ret;
}

int fs_chmod(const char *path, u32 mode)
{
    char full[FS_PATH_MAX];
    u32 cur_mode = 0, uid = 0, gid = 0;
    struct task *t = sched_current();

    fs_ensure();
    resolve_user_path(path, full, sizeof(full));
    path = full;
    if (fs_meta(path, &cur_mode, &uid, &gid, NULL) != 0)
        return -ENOENT;
    if (t && t->uid != 0 && t->uid != uid) {
        audit_log("chmod denied %s", path);
        return -EACCES;
    }
    {
        int rc = security_inode_change(path, SECURITY_CHMOD);

        if (rc != 0)
            return rc;
    }
    return fs_apply_meta(path, mode & 07777u, uid, gid);
}

int fs_exec_check(const char *path)
{
    char full[FS_PATH_MAX];

    fs_ensure();
    resolve_user_path(path, full, sizeof(full));
    return fs_check(full, FS_ACC_X);
}

int fs_chown(const char *path, u32 uid, u32 gid)
{
    char full[FS_PATH_MAX];
    u32 mode = 0, cur_uid = 0, cur_gid = 0;
    struct task *t = sched_current();

    fs_ensure();
    if (!t || t->uid != 0)
        return -EPERM;
    resolve_user_path(path, full, sizeof(full));
    path = full;
    if (fs_meta(path, &mode, &cur_uid, &cur_gid, NULL) != 0)
        return -ENOENT;
    {
        int rc = security_inode_change(path, SECURITY_CHOWN);

        if (rc != 0)
            return rc;
    }
    return fs_apply_meta(path, mode, uid, gid);
}

int fs_mode(const char *path, u32 *mode)
{
    char full[FS_PATH_MAX];

    fs_ensure();
    resolve_user_path(path, full, sizeof(full));
    return fs_meta(full, mode, NULL, NULL, NULL);
}

int fs_unlink(const char *path)
{
    char full[FS_PATH_MAX];

    fs_ensure();
    resolve_user_path(path, full, sizeof(full));
    path = full;
    if (fs_path_check(path) != 0)
        return -ENAMETOOLONG;
    {
        int rc = fs_check_parent(path, FS_ACC_W | FS_ACC_X);

        if (rc != 0)
            return rc;
    }
    {
        int rc = security_inode_change(path, SECURITY_UNLINK);

        if (rc != 0)
            return rc;
    }
    if (sched_current() && sched_current()->mm)
        mm_prefault_file(sched_current()->mm, path);
    {
        struct vfs_node *dirn, *vn;
        char parent[FS_PATH_MAX], name[FS_NAME_MAX];
        usize cut = strlen(path);

        while (cut > 0 && path[cut - 1] != '/')
            cut--;
        if (cut > 0 && cut < sizeof(parent) && strlen(path + cut) < sizeof(name)) {
            memcpy(parent, path, cut - 1 > 0 ? cut - 1 : 0);
            parent[cut - 1 > 0 ? cut - 1 : 0] = 0;
            strlcpy(name, path + cut, sizeof(name));
            dirn = kmalloc(sizeof(*dirn));
            vn = kmalloc(sizeof(*vn));
            if (dirn && vn && vfs_resolve(parent[0] ? parent : "/", dirn) == 0 &&
                dirn->priv && vfs_resolve(path, vn) == 0) {
                int rc = vn->type == VFS_DIR ? -EISDIR : vfs_unlink(dirn, name);
                kfree(dirn);
                kfree(vn);
                return rc == 0 ? 0 : rc;
            }
            kfree(dirn);
            kfree(vn);
        }
    }
    return ramfs_unlink(path);
}

int fs_rmdir(const char *path)
{
    char full[FS_PATH_MAX];
    char parent[FS_PATH_MAX], name[FS_NAME_MAX];
    struct vfs_node *dirn, *vn;
    usize cut;

    if (!path)
        return -EINVAL;
    resolve_user_path(path, full, sizeof(full));
    if (fs_path_check(full) != 0)
        return -ENAMETOOLONG;
    cut = strlen(full);
    while (cut > 0 && full[cut - 1] != '/')
        cut--;
    if (!cut || cut >= sizeof(parent) || strlen(full + cut) >= sizeof(name))
        return -EINVAL;
    memcpy(parent, full, cut - 1 > 0 ? cut - 1 : 0);
    parent[cut - 1 > 0 ? cut - 1 : 0] = 0;
    strlcpy(name, full + cut, sizeof(name));
    dirn = kmalloc(sizeof(*dirn));
    vn = kmalloc(sizeof(*vn));
    if (!dirn || !vn) {
        kfree(dirn); kfree(vn);
        return -ENOMEM;
    }
    {
        int pr = vfs_resolve(parent[0] ? parent : "/", dirn);
        int fr = pr == 0 ? vfs_resolve(full, vn) : -1;
        bool mounted = pr == 0 && dirn->priv;
        int rc;

        if (pr != 0 || fr != 0 || vn->type != VFS_DIR || !mounted)
            rc = mounted ? -ENOTDIR : ramfs_rmdir(full);
        else
            rc = vfs_rmdir(dirn, name);
        kfree(dirn);
        kfree(vn);
        return rc == 0 ? 0 : rc;
    }
}

int fs_mkdir(const char *path)
{
    char full[FS_PATH_MAX];
    int ret;

    fs_ensure();
    resolve_user_path(path, full, sizeof(full));
    path = full;
    if (fs_path_check(path) != 0)
        return -ENAMETOOLONG;
    {
        int rc = fs_check_parent(path, FS_ACC_W | FS_ACC_X);

        if (rc != 0)
            return rc;
    }
    ret = security_inode_change(path, SECURITY_MKDIR);
    if (ret != 0)
        return ret;
    {
        char parent[FS_PATH_MAX], name[FS_NAME_MAX];
        struct vfs_node *dirn;
        u32 i;
        u32 cut = (u32)strlen(path);

        while (cut > 0 && path[cut - 1] != '/')
            cut--;
        if (cut > 0 && cut < sizeof(parent) && strlen(path + cut) < sizeof(name)) {
            memcpy(parent, path, cut - 1 > 0 ? cut - 1 : 0);
            parent[cut - 1 > 0 ? cut - 1 : 0] = 0;
            strlcpy(name, path + cut, sizeof(name));
            dirn = kmalloc(sizeof(*dirn));
            if (dirn && vfs_resolve(parent[0] ? parent : "/", dirn) == 0 && dirn->priv) {
                ret = vfs_mkdir(dirn, name, 0755, dirn);
                kfree(dirn);
                if (ret == 0)
                    fs_adopt(path);
                return ret < 0 ? ret : 0;
            }
            kfree(dirn);
        }
        (void)i;
    }
    ret = ramfs_create(path, FS_TYPE_DIR);
    if (ret == 0)
        fs_adopt(path);
    return ret;
}

int fs_readdir(const char *path, u32 index, char *name, usize name_len, u32 *type)
{
    char full[FS_PATH_MAX];

    struct vfs_node dir;
    u32 vtype = 0;

    fs_ensure();
    resolve_user_path(path, full, sizeof(full));
    path = full;
    {
        int rc = fs_check(path, FS_ACC_R | FS_ACC_X);

        if (rc != 0)
            return rc;
    }
    if (vfs_resolve(path, &dir) == 0 && vfs_readdir(&dir, index, name, &vtype) == 0) {
        int normalized = vtype == VFS_DIR ? 1 : 0;

        if (type)
            *type = normalized;
        return normalized;
    }
    return ramfs_readdir(path, index, name, name_len, type);
}

int fs_stat_full(const char *path, usize *size, u32 *type, u32 *mode, u32 *uid,
                 u32 *gid)
{
    char full[FS_PATH_MAX];
    struct vfs_node *vn;
    int ret;

    fs_ensure();
    resolve_user_path(path, full, sizeof(full));
    path = full;
    if (fs_path_check(path) != 0)
        return -ENAMETOOLONG;
    vn = kmalloc(sizeof(*vn));
    if (!vn)
        return -ENOMEM;
    if (vfs_resolve(path, vn) == 0) {
        if (size)
            *size = (usize)vn->size;
        if (type)
            *type = (vn->type == VFS_DIR) ? FS_TYPE_DIR : FS_TYPE_FILE;
        if (mode)
            *mode = vn->mode;
        if (uid)
            *uid = vn->uid;
        if (gid)
            *gid = vn->gid;
        kfree(vn);
        return 0;
    }
    kfree(vn);
    ret = ramfs_stat(path, size, type);
    if (ret == 0 && (mode || uid || gid))
        ret = ramfs_meta(path, mode, uid, gid, NULL);
    return ret;
}


int fs_stat_ex(const char *path, struct freax_stat *out)
{
    char full[FS_PATH_MAX];
    struct vfs_node *vn;
    usize size = 0;
    u32 type = 0, mode = 0, uid = 0, gid = 0;
    u64 now = time_wall_unix();

    if (!out)
        return -EINVAL;
    fs_ensure();
    resolve_user_path(path, full, sizeof(full));
    if (fs_stat_full(full, &size, &type, &mode, &uid, &gid) != 0)
        return -ENOENT;
    memset(out, 0, sizeof(*out));
    out->size = size;
    out->type = type;
    out->mode = mode;
    out->uid = uid;
    out->gid = gid;
    out->nlink = type == 1 ? 2 : 1;
    if (type == 1) {
        int pn = proc_task_nlink(full);

        if (pn > 0)
            out->nlink = (u32)pn;
    }
    out->atime = now;
    out->mtime = now;
    out->ctime = now;
    {
        const struct vfs_ops *ops = vfs_path_ops(full);

        if (ops && ops->get_time)
            (void)vfs_get_time(full, &out->atime, &out->mtime, &out->ctime);
    }
    vn = kmalloc(sizeof(*vn));
    if (vn) {
        if (vfs_resolve(full, vn) == 0) {
            out->ino = vn->ino;
            out->dev = vn->dev;
        }
        kfree(vn);
    }
    return 0;
}

int fs_stat(const char *path, usize *size, u32 *type)
{
    return fs_stat_full(path, size, type, NULL, NULL, NULL);
}

int fs_utime(const char *path, u64 atime, u64 mtime)
{
    char full[FS_PATH_MAX];

    if (!path)
        return -EINVAL;
    resolve_user_path(path, full, sizeof(full));
    if (fs_path_check(full) != 0)
        return -ENAMETOOLONG;
    {
        int ret = vfs_set_time(full, atime, mtime);

        if (ret != -ENOTSUP)
            return ret;
    }
    return -ENOTSUP;
}

int fs_access(const char *path, int mode)
{
    char full[FS_PATH_MAX];
    u32 want = 0;

    fs_ensure();
    resolve_user_path(path, full, sizeof(full));
    if (!full[0])
        return -EINVAL;
    if (mode & FX_R_OK)
        want |= FS_ACC_R;
    if (mode & FX_W_OK)
        want |= FS_ACC_W;
    if (mode & FX_X_OK)
        want |= FS_ACC_X;
    if (!want) {
        struct vfs_node vn;

        return vfs_resolve(full, &vn) == 0 ? 0 : -ENOENT;
    }
    return fs_check(full, want);
}

int fs_symlink(const char *target, const char *path)
{
    char full[FS_PATH_MAX];

    fs_ensure();
    resolve_user_path(path, full, sizeof(full));
    if (!full[0])
        return -EINVAL;
    if (vfs_mount_count() == 0)
        return ramfs_symlink(full, target);
    return vfs_symlink(target, full);
}

int fs_readlink(const char *path, char *buf, usize cap)
{
    char full[FS_PATH_MAX];

    fs_ensure();
    resolve_user_path(path, full, sizeof(full));
    if (!full[0])
        return -EINVAL;
    return vfs_readlink(full, buf, cap);
}

int fs_link(const char *oldpath, const char *newpath)
{
    char ofull[FS_PATH_MAX];
    char nfull[FS_PATH_MAX];

    fs_ensure();
    resolve_user_path(oldpath, ofull, sizeof(ofull));
    resolve_user_path(newpath, nfull, sizeof(nfull));
    if (!ofull[0] || !nfull[0])
        return -EINVAL;
    return vfs_link(ofull, nfull);
}

int fs_statfs(const char *path, struct freax_statfs *out)
{
    char full[FS_PATH_MAX];

    fs_ensure();
    resolve_user_path(path, full, sizeof(full));
    if (!full[0] || !out)
        return -EINVAL;
    return vfs_statfs(full, out);
}

int fs_fstatfs(int fd, struct freax_statfs *out)
{
    char path[FS_PATH_MAX];

    if (!out || fs_fd_path(fd, path, sizeof(path)) != 0)
        return -EBADF;
    return vfs_statfs(path, out);
}

int fs_sync_all(void)
{
    extern int ext2_sync_all(void);
    int ret = 0;

    if (ext2_sync_all() != 0)
        ret = -1;
    if (blkdev_flush_all() != 0)
        ret = -1;
    return ret;
}

int fs_fd_truncate(int fd, usize size)
{
    struct freax_fd *tbl = fd_table();
    struct freax_fd *entry;
    void *inode;
    void *vnode;
    u64 irq;

    if (fd < 0 || fd >= FS_MAX_FDS)
        return -EBADF;
    irq = spin_lock_irqsave(&fd_lock);
    entry = &tbl[fd];
    if (!entry->used ||
        (entry->flags & (FS_O_WRONLY | FS_O_RDWR)) == 0 ||
        entry->pipe || entry->ipc) {
        spin_unlock_irqrestore(&fd_lock, irq);
        return -EBADF;
    }
    inode = entry->inode;
    vnode = entry->vnode;
    spin_unlock_irqrestore(&fd_lock, irq);
    if (inode)
        return ramfs_truncate_inode((struct ramfs_inode *)inode, size);
    if (vnode)
        return vfs_truncate_node((struct vfs_node *)vnode, size);
    return -EBADF;
}

int fs_truncate(const char *path, usize size)
{
    struct ramfs_inode *inode;
    int ret;

    fs_ensure();
    inode = ramfs_resolve(path);
    if (!inode)
        return vfs_truncate(path, size);
    if (ramfs_type(inode) != FS_TYPE_FILE) {
        ramfs_put(inode);
        return -EISDIR;
    }
    ret = ramfs_truncate_inode(inode, size);
    ramfs_put(inode);
    return ret;
}

int fs_fd_unix_desc(int fd, char *buf, usize cap)
{
    struct freax_fd *tbl = fd_table();
    u64 irq;
    int r = 0;

    if (fd < 0 || fd >= FS_MAX_FDS || !buf || !cap)
        return 0;
    buf[0] = 0;
    irq = spin_lock_irqsave(&fd_lock);
    if (tbl[fd].used && tbl[fd].ipc) {
        if (tbl[fd].ipc_type == FX_IPC_UNIX)
            r = sys_unix_debug_desc(tbl[fd].ipc, buf, cap);
        else
            r = snprintf(buf, cap, "ipcT=%u st=%x", tbl[fd].ipc_type,
                         tbl[fd].status);
    } else if (tbl[fd].used && tbl[fd].pipe) {
        r = snprintf(buf, cap, "pipe");
    }
    spin_unlock_irqrestore(&fd_lock, irq);
    return r;
}
