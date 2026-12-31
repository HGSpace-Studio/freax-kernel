#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/vfs.h>
#include <freax/mm.h>
#include <freax/sched.h>
#include <freax/blkdev.h>

int fat32_umount_dev(struct blkdev *dev);
int ext2_umount_dev(struct blkdev *dev);

void vfs_blkdev_removed(struct blkdev *dev)
{
    fat32_umount_dev(dev);
    ext2_umount_dev(dev);
}

#define VFS_MAX_MOUNTS 24

struct mnt_ns {
    struct vfs_mount mounts[VFS_MAX_MOUNTS];
    u32 count;
    u32 refs;
    bool dynamic;
};

static struct mnt_ns init_mnt_ns = {
    .refs = 1,
    .dynamic = false,
};

struct mnt_ns *mnt_ns_default(void)
{
    return &init_mnt_ns;
}

struct mnt_ns *mnt_ns_current(void)
{
    struct task *t = sched_current();

    if (t && t->mnt_ns)
        return t->mnt_ns;
    return &init_mnt_ns;
}

void mnt_ns_get(struct mnt_ns *ns)
{
    if (ns)
        ns->refs++;
}

void mnt_ns_put(struct mnt_ns *ns)
{
    if (!ns || !ns->dynamic)
        return;
    if (ns->refs > 1) {
        ns->refs--;
        return;
    }
    kfree(ns);
}

struct mnt_ns *mnt_ns_copy(struct mnt_ns *src)
{
    struct mnt_ns *ns;

    if (!src)
        src = &init_mnt_ns;
    ns = kmalloc(sizeof(*ns));
    if (!ns)
        return NULL;
    memcpy(ns, src, sizeof(*ns));
    ns->refs = 1;
    ns->dynamic = true;
    return ns;
}

int vfs_mount_add(const char *path, const struct vfs_ops *ops,
                  const struct vfs_node *root)
{
    struct mnt_ns *ns = mnt_ns_current();
    struct vfs_mount *m;

    if (!path || !ops || !root || ns->count >= VFS_MAX_MOUNTS)
        return -1;
    m = &ns->mounts[ns->count];
    strlcpy(m->path, path, sizeof(m->path));
    m->ops = ops;
    m->root = *root;
    m->used = true;
    ns->count++;
    pr_info("vfs: mount %s (%s)\n", path,
            root->type == VFS_DIR ? "dir" : "file");
    return 0;
}

int vfs_mount_remove(const char *path)
{
    struct mnt_ns *ns = mnt_ns_current();

    for (u32 i = 0; i < ns->count; i++) {
        if (strcmp(ns->mounts[i].path, path))
            continue;
        for (u32 j = i + 1; j < ns->count; j++)
            ns->mounts[j - 1] = ns->mounts[j];
        ns->count--;
        memset(&ns->mounts[ns->count], 0, sizeof(ns->mounts[0]));
        return 0;
    }
    return -1;
}

u32 vfs_mount_count(void)
{
    return mnt_ns_current()->count;
}

int vfs_mount_at(u32 idx, const char **path)
{
    struct mnt_ns *ns = mnt_ns_current();

    if (idx >= ns->count)
        return -1;
    *path = ns->mounts[idx].path;
    return 0;
}

const char *vfs_mount_type_at(u32 idx)
{
    struct mnt_ns *ns = mnt_ns_current();

    if (idx >= ns->count || !ns->mounts[idx].ops ||
        !ns->mounts[idx].ops->name)
        return "unknown";
    return ns->mounts[idx].ops->name;
}

static struct vfs_mount *pick(const char *path, const char **rest)
{
    struct mnt_ns *ns = mnt_ns_current();
    struct vfs_mount *best = NULL;
    usize best_len = 0;

    for (u32 i = 0; i < ns->count; i++) {
        usize len = strlen(ns->mounts[i].path);
        const char *p;

        if (len == 0) {
            if (!best) {
                best = &ns->mounts[i];
                best_len = 0;
            }
            continue;
        }
        if (strncmp(path, ns->mounts[i].path, len) != 0)
            continue;
        p = path + len;
        if (*p != 0 && *p != '/')
            continue;
        if (len > best_len) {
            best = &ns->mounts[i];
            best_len = len;
        }
    }
    if (!best)
        return NULL;
    path += best_len;
    while (*path == '/')
        path++;
    *rest = path;
    return best;
}

static struct vfs_mount *owner(const struct vfs_node *node)
{
    struct mnt_ns *ns = mnt_ns_current();
    struct vfs_mount *best = NULL;
    usize best_len = 0;

    for (u32 i = 0; i < ns->count; i++) {
        usize len = strlen(ns->mounts[i].path);

        if (len == 0) {
            if (!best) {
                best = &ns->mounts[i];
                best_len = 0;
            }
            continue;
        }
        if (strncmp(node->path, ns->mounts[i].path, len) != 0)
            continue;
        if (node->path[len] != 0 && node->path[len] != '/')
            continue;
        if (len > best_len) {
            best = &ns->mounts[i];
            best_len = len;
        }
    }
    return best;
}

static int vfs_normalize(const char *in, char *out, usize cap)
{
    const char *p = in;
    usize o = 1;

    if (!in || !out || cap < 2)
        return -1;
    out[0] = '/';
    out[1] = 0;
    while (*p) {
        char comp[FS_NAME_MAX];
        usize n = 0;

        while (*p == '/')
            p++;
        if (!*p)
            break;
        while (*p && *p != '/') {
            if (n + 1 >= sizeof(comp))
                return -1;
            comp[n++] = *p++;
        }
        comp[n] = 0;
        if (n == 1 && comp[0] == '.')
            continue;
        if (n == 2 && comp[0] == '.' && comp[1] == '.') {
            while (o > 1 && out[o - 1] != '/')
                o--;
            if (o > 1)
                o--;
            out[o] = 0;
            continue;
        }
        if (o + n + 2 > cap)
            return -1;
        if (o > 1)
            out[o++] = '/';
        memcpy(out + o, comp, n);
        o += n;
        out[o] = 0;
    }
    return 0;
}

static int vfs_symlink_join(const char *linkpath, const char *target, char *out,
                            usize cap)
{
    char tmp[FS_PATH_MAX];
    usize len, cut, tl = strlen(target), pl;

    if (target[0] == '/') {
        if (tl + 1 > sizeof(tmp))
            return -1;
        memcpy(tmp, target, tl + 1);
    } else {
        len = strlen(linkpath);
        cut = len;
        while (cut > 1 && linkpath[cut - 1] != '/')
            cut--;
        pl = cut == 1 ? 1 : cut - 1;
        if (pl + 1 + tl + 1 > sizeof(tmp))
            return -1;
        memcpy(tmp, linkpath, pl);
        tmp[pl] = '/';
        memcpy(tmp + pl + 1, target, tl + 1);
    }
    return vfs_normalize(tmp, out, cap);
}

static int vfs_resolve_depth(const char *path, struct vfs_node *out, u32 depth,
                             bool follow_final)
{
    const char *rest;
    struct vfs_mount *m;
    struct vfs_node cur;
    char name[FS_NAME_MAX];

    if (!path || !out || depth > 8)
        return -1;
    m = pick(path, &rest);
    if (!m)
        return -1;
    cur = m->root;
    while (*rest) {
        usize n = 0;
        struct vfs_node next;
        const char *tail;

        while (rest[n] && rest[n] != '/' && n < FS_NAME_MAX - 1) {
            name[n] = rest[n];
            n++;
        }
        name[n] = 0;
        rest += n;
        while (*rest == '/')
            rest++;
        if (!m->ops->lookup)
            return -1;
        if (m->ops->lookup(&cur, name, &next) != 0)
            return -1;
        cur = next;
        for (tail = rest; *tail == '/'; tail++)
            ;
        if (cur.type == VFS_SYMLINK && (follow_final || *tail)) {
            struct vfs_mount *sm = owner(&cur);
            char target[FS_PATH_MAX];
            char joined[FS_PATH_MAX];
            int n2;

            if (!sm || !sm->ops->readlink || depth >= 8)
                return -1;
            n2 = sm->ops->readlink(&cur, target, sizeof(target) - 1);
            if (n2 <= 0)
                return -1;
            target[n2] = 0;
            if (vfs_symlink_join(cur.path, target, joined, sizeof(joined)) != 0)
                return -1;
            return vfs_resolve_depth(joined, out, depth + 1, follow_final);
        }
    }
    *out = cur;
    return 0;
}

int vfs_resolve(const char *path, struct vfs_node *out)
{
    return vfs_resolve_depth(path, out, 0, true);
}

int vfs_read(const struct vfs_node *node, void *buf, usize len, usize pos)
{
    struct vfs_mount *m = owner(node);

    if (!m || !m->ops->read)
        return -1;
    return m->ops->read(node, buf, len, pos);
}

int vfs_get_time(const char *path, u64 *atime, u64 *mtime, u64 *ctime)
{
    struct vfs_node node;
    struct vfs_mount *m;

    if (!path || vfs_resolve(path, &node) != 0)
        return -ENOENT;
    m = owner(&node);
    if (!m || !m->ops->get_time)
        return -ENOTSUP;
    return m->ops->get_time(&node, atime, mtime, ctime);
}

int vfs_set_time(const char *path, u64 atime, u64 mtime)
{
    struct vfs_node node;
    struct vfs_mount *m;

    if (!path || vfs_resolve(path, &node) != 0)
        return -ENOENT;
    m = owner(&node);
    if (!m || !m->ops->set_time)
        return -ENOTSUP;
    return m->ops->set_time(&node, atime, mtime);
}

int vfs_write(const struct vfs_node *node, const void *buf, usize len, usize pos)
{
    struct vfs_mount *m = owner(node);

    if (!m)
        return -1;
    if (!m->ops->write)
        return -EROFS;
    return m->ops->write(node, buf, len, pos);
}

int vfs_fsync(const struct vfs_node *node)
{
    struct vfs_mount *m = owner(node);

    if (!m)
        return -EINVAL;
    if (!m->ops->fsync)
        return -EINVAL;
    return m->ops->fsync(node);
}

int vfs_rename(const struct vfs_node *olddir, const char *oldname,
               const struct vfs_node *newdir, const char *newname)
{
    struct vfs_mount *om = owner(olddir);
    struct vfs_mount *nm = owner(newdir);

    if (!om || !nm || !om->ops->rename || !nm->ops->rename)
        return -EINVAL;
    if (om != nm)
        return -EXDEV;
    return om->ops->rename(olddir, oldname, newdir, newname);
}

int vfs_mkdir(const struct vfs_node *dir, const char *name, u32 mode,
              struct vfs_node *out)
{
    struct vfs_mount *m = owner(dir);

    if (!m || !m->ops->mkdir)
        return -1;
    return m->ops->mkdir(dir, name, mode, out);
}

int vfs_unlink(const struct vfs_node *dir, const char *name)
{
    struct vfs_mount *m = owner(dir);
    if (!m || !m->ops->unlink)
        return -1;
    return m->ops->unlink(dir, name);
}

int vfs_rmdir(const struct vfs_node *dir, const char *name)
{
    struct vfs_mount *m = owner(dir);
    if (!m || !m->ops->rmdir)
        return -1;
    return m->ops->rmdir(dir, name);
}

const struct vfs_ops *vfs_path_ops(const char *path)
{
    const char *rest;
    struct vfs_mount *m = pick(path, &rest);

    return m ? m->ops : NULL;
}

bool vfs_path_on_submount(const char *path)
{
    const char *rest;
    struct vfs_mount *m = pick(path, &rest);

    return m && m->path[0] != 0;
}

static int split_parent(const char *path, char *parent, char *base, usize cap)
{
    usize len, cut;

    if (!path || !path[0] || path[0] != '/')
        return -EINVAL;
    len = strlen(path);
    if (len >= cap)
        return -ENAMETOOLONG;
    cut = len;
    while (cut > 1 && path[cut - 1] != '/')
        cut--;
    if (cut == 1) {
        strlcpy(parent, "/", cap);
        strlcpy(base, path + 1, cap);
    } else {
        if (cut - 1 >= cap)
            return -ENAMETOOLONG;
        memcpy(parent, path, cut - 1);
        parent[cut - 1] = 0;
        strlcpy(base, path + cut, cap);
    }
    return base[0] ? 0 : -EINVAL;
}

int vfs_symlink(const char *target, const char *path)
{
    char parent[FS_PATH_MAX];
    char base[FS_NAME_MAX];
    struct vfs_node dir;
    struct vfs_mount *m;
    int ret;

    if (!target || !*target)
        return -EINVAL;
    ret = split_parent(path, parent, base, sizeof(parent));
    if (ret)
        return ret;
    if (vfs_resolve(parent, &dir) != 0)
        return -ENOENT;
    if (dir.type != VFS_DIR)
        return -ENOTDIR;
    m = owner(&dir);
    if (!m || !m->ops->symlink)
        return -ENOTSUP;
    return m->ops->symlink(&dir, base, target, NULL);
}

int vfs_readlink(const char *path, char *buf, usize cap)
{
    struct vfs_node node;
    struct vfs_mount *m;

    if (!path || !buf || !cap)
        return -EINVAL;
    if (vfs_resolve_depth(path, &node, 0, false) != 0)
        return -ENOENT;
    if (node.type != VFS_SYMLINK)
        return -EINVAL;
    m = owner(&node);
    if (!m || !m->ops->readlink)
        return -ENOTSUP;
    return m->ops->readlink(&node, buf, cap);
}

int vfs_link(const char *oldpath, const char *newpath)
{
    char parent[FS_PATH_MAX];
    char base[FS_NAME_MAX];
    struct vfs_node old;
    struct vfs_node dir;
    struct vfs_mount *om;
    struct vfs_mount *nm;
    int ret;

    if (vfs_resolve_depth(oldpath, &old, 0, false) != 0)
        return -ENOENT;
    if (old.type == VFS_SYMLINK)
        return -EPERM;
    ret = split_parent(newpath, parent, base, sizeof(parent));
    if (ret)
        return ret;
    if (vfs_resolve(parent, &dir) != 0)
        return -ENOENT;
    om = owner(&old);
    nm = owner(&dir);
    if (!om || !nm || om != nm || !om->ops->link)
        return om != nm ? -EXDEV : -ENOTSUP;
    return om->ops->link(&old, &dir, base);
}

int vfs_statfs(const char *path, struct freax_statfs *out)
{
    struct vfs_node node;
    struct vfs_mount *m;

    if (!path || !out)
        return -EINVAL;
    if (vfs_resolve(path, &node) != 0)
        return -ENOENT;
    m = owner(&node);
    if (!m || !m->ops->statfs)
        return -ENOTSUP;
    return m->ops->statfs(&node, out);
}

int vfs_truncate_node(const struct vfs_node *node, usize size)
{
    struct vfs_mount *m;

    if (!node)
        return -EINVAL;
    if (node->type != VFS_FILE)
        return -EISDIR;
    m = owner(node);
    if (!m || !m->ops->truncate)
        return -ENOTSUP;
    return m->ops->truncate(node, size);
}

int vfs_truncate(const char *path, usize size)
{
    struct vfs_node node;

    if (!path)
        return -EINVAL;
    if (vfs_resolve(path, &node) != 0)
        return -ENOENT;
    return vfs_truncate_node(&node, size);
}

int vfs_set_meta(const char *path, u32 mode, u32 uid, u32 gid)
{
    struct vfs_node node;
    struct vfs_mount *m;

    if (vfs_resolve(path, &node) != 0)
        return -1;
    m = owner(&node);
    if (!m || !m->ops->set_meta)
        return -1;
    return m->ops->set_meta(&node, mode, uid, gid);
}

int vfs_create_node(const char *path, struct vfs_node *out)
{
    char dirpath[FS_PATH_MAX];
    const char *base;
    struct vfs_node dir;
    struct vfs_mount *m;
    usize len;
    usize cut;

    if (!path || !out)
        return -1;
    len = strlen(path);
    if (len == 0 || len >= FS_PATH_MAX)
        return -1;
    cut = len;
    while (cut > 0 && path[cut - 1] != '/')
        cut--;
    if (cut == 0)
        return -1;
    base = path + cut;
    if (!*base)
        return -1;
    memcpy(dirpath, path, cut);
    dirpath[cut] = 0;
    while (cut > 1 && dirpath[cut - 1] == '/') {
        cut--;
        dirpath[cut] = 0;
    }
    if (vfs_resolve(dirpath, &dir) != 0 || dir.type != VFS_DIR)
        return -1;
    m = owner(&dir);
    if (!m || !m->ops->create)
        return -1;
    return m->ops->create(&dir, base, 0644, out);
}

int vfs_readdir(const struct vfs_node *dir, u32 index, char *name, u32 *type)
{
    struct vfs_mount *m = owner(dir);

    if (!m || !m->ops->readdir)
        return -1;
    return m->ops->readdir(dir, index, name, type, NULL);
}
