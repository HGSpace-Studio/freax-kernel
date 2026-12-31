#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/fs.h>
#include <freax/vfs.h>
#include <freax/errno.h>

#define OVERLAY_MAX 4
#define OVERLAY_NAME 256

struct overlay_fs {
    char lower[FS_PATH_MAX];
    char upper[FS_PATH_MAX];
    char mount[FS_PATH_MAX];
    bool used;
    u32 id;
    struct vfs_ops ops;
};

static struct overlay_fs overlay_tab[OVERLAY_MAX];
static u32 overlay_count;

static struct overlay_fs *overlay_of(const struct vfs_node *node)
{
    return node ? (struct overlay_fs *)node->priv : NULL;
}

static void join_path(char *out, usize cap, const char *base, const char *name)
{
    if (!name || !*name)
        snprintf(out, cap, "%s", base);
    else
        snprintf(out, cap, "%s/%s", base, name);
}

static int overlay_lookup(const struct vfs_node *dir, const char *name,
                          struct vfs_node *out)
{
    struct overlay_fs *ofs = overlay_of(dir);
    char path[FS_PATH_MAX];
    struct vfs_node node;

    if (!ofs || !name || !out)
        return -EINVAL;
    join_path(path, sizeof(path), ofs->upper, name);
    if (vfs_resolve(path, &node) != 0) {
        join_path(path, sizeof(path), ofs->lower, name);
        if (vfs_resolve(path, &node) != 0)
            return -ENOENT;
    }
    *out = node;
    out->priv = ofs;
    join_path(out->path, sizeof(out->path), ofs->mount, name);
    return 0;
}

static int overlay_readdir(const struct vfs_node *dir, u32 index, char *name,
                           u32 *type, struct vfs_node *out)
{
    struct overlay_fs *ofs = overlay_of(dir);
    struct vfs_node upper;
    struct vfs_node lower;
    u32 up_count = 0;
    u32 lo_count = 0;
    char tmp[FS_NAME_MAX];
    u32 t;

    (void)out;
    if (!ofs || !name)
        return -EINVAL;
    if (vfs_resolve(ofs->upper, &upper) != 0)
        return -ENOENT;
    if (vfs_resolve(ofs->lower, &lower) != 0)
        return -ENOENT;
    while (vfs_readdir(&upper, up_count, tmp, &t) == 0) {
        up_count++;
        if (strcmp(tmp, ".") && strcmp(tmp, "..")) {
            if (index == 0) {
                strlcpy(name, tmp, FS_NAME_MAX);
                if (type)
                    *type = t;
                return 0;
            }
            index--;
        }
    }
    while (vfs_readdir(&lower, lo_count, tmp, &t) == 0) {
        u32 j;
        int dup = 0;

        lo_count++;
        if (!strcmp(tmp, ".") || !strcmp(tmp, ".."))
            continue;
        for (j = 0; j < up_count; j++) {
            char u[FS_NAME_MAX];
            u32 ut;

            if (vfs_readdir(&upper, j, u, &ut) == 0 && !strcmp(u, tmp)) {
                dup = 1;
                break;
            }
        }
        if (dup)
            continue;
        if (index == 0) {
            strlcpy(name, tmp, FS_NAME_MAX);
            if (type)
                *type = t;
            return 0;
        }
        index--;
    }
    return -ENOENT;
}

static int overlay_read(const struct vfs_node *node, void *buf, usize len,
                        usize pos)
{
    struct overlay_fs *ofs = overlay_of(node);
    char rel[FS_PATH_MAX];
    char path[FS_PATH_MAX];
    struct vfs_node under;
    usize mlen;

    if (!ofs || !node)
        return -EINVAL;
    mlen = strlen(ofs->mount);
    if (strncmp(node->path, ofs->mount, mlen) != 0)
        return -EINVAL;
    strlcpy(rel, node->path + mlen, sizeof(rel));
    if (rel[0] == '/')
        memmove(rel, rel + 1, strlen(rel) + 1);
    join_path(path, sizeof(path), ofs->upper, rel);
    if (vfs_resolve(path, &under) != 0) {
        join_path(path, sizeof(path), ofs->lower, rel);
        if (vfs_resolve(path, &under) != 0)
            return -ENOENT;
    }
    return vfs_read(&under, buf, len, pos);
}

static const struct vfs_ops overlay_vfs_ops = {
    .lookup = overlay_lookup,
    .readdir = overlay_readdir,
    .read = overlay_read,
    .name = "overlay",
};

int overlay_mount(const char *lower, const char *upper, const char *target)
{
    struct overlay_fs *ofs;
    struct vfs_node root;

    if (!lower || !upper || !target || !*lower || !*upper || !*target)
        return -EINVAL;
    if (overlay_count >= OVERLAY_MAX)
        return -ENOSPC;
    ofs = &overlay_tab[overlay_count];
    memset(ofs, 0, sizeof(*ofs));
    strlcpy(ofs->lower, lower, sizeof(ofs->lower));
    strlcpy(ofs->upper, upper, sizeof(ofs->upper));
    strlcpy(ofs->mount, target, sizeof(ofs->mount));
    ofs->ops = overlay_vfs_ops;
    ofs->id = overlay_count;
    memset(&root, 0, sizeof(root));
    root.type = VFS_DIR;
    root.mode = 0555;
    root.priv = ofs;
    strlcpy(root.path, target, sizeof(root.path));
    if (vfs_mount_add(target, &ofs->ops, &root) != 0)
        return -EBUSY;
    ofs->used = true;
    overlay_count++;
    pr_info("overlay: %s + %s -> %s\n", lower, upper, target);
    return 0;
}

int overlay_umount(const char *target)
{
    for (u32 i = 0; i < overlay_count; i++) {
        struct overlay_fs *ofs = &overlay_tab[i];

        if (ofs->used && !strcmp(ofs->mount, target)) {
            if (vfs_mount_remove(target) != 0)
                return -EBUSY;
            ofs->used = false;
            return 0;
        }
    }
    return -ENOENT;
}
