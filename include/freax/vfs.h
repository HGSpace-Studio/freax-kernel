#ifndef FREAX_VFS_H
#define FREAX_VFS_H

#include <freax/types.h>
#include <uapi/freax/syscall.h>
#include <freax/fs.h>

#define VFS_FILE 1
#define VFS_DIR  2
#define VFS_SYMLINK 3

struct vfs_node {
    u32 type;
    u32 ino;
    u64 dev;
    u64 size;
    u32 mode;
    u32 uid;
    u32 gid;
    void *priv;
    char path[FS_PATH_MAX];
    u32 flags;
};

#define VFS_NODE_NOFAT 0x1u

struct vfs_ops {
    int (*lookup)(const struct vfs_node *dir, const char *name,
                  struct vfs_node *out);
    int (*readdir)(const struct vfs_node *dir, u32 index, char *name, u32 *type,
                   struct vfs_node *out);
    int (*read)(const struct vfs_node *node, void *buf, usize len, usize pos);
    int (*write)(const struct vfs_node *node, const void *buf, usize len, usize pos);
    int (*create)(const struct vfs_node *dir, const char *name, u32 mode,
                  struct vfs_node *out);
    int (*mkdir)(const struct vfs_node *dir, const char *name, u32 mode,
                 struct vfs_node *out);
    int (*unlink)(const struct vfs_node *dir, const char *name);
    int (*rmdir)(const struct vfs_node *dir, const char *name);
    int (*set_meta)(const struct vfs_node *node, u32 mode, u32 uid, u32 gid);
    int (*fsync)(const struct vfs_node *node);
    int (*truncate)(const struct vfs_node *node, usize size);
    int (*statfs)(const struct vfs_node *node, struct freax_statfs *out);
    int (*symlink)(const struct vfs_node *dir, const char *name,
                   const char *target, struct vfs_node *out);
    int (*readlink)(const struct vfs_node *node, char *buf, usize cap);
    int (*link)(const struct vfs_node *oldnode, const struct vfs_node *newdir,
                const char *newname);
    int (*rename)(const struct vfs_node *olddir, const char *oldname,
                  const struct vfs_node *newdir, const char *newname);
    int (*get_time)(const struct vfs_node *node, u64 *atime, u64 *mtime,
                    u64 *ctime);
    int (*set_time)(const struct vfs_node *node, u64 atime, u64 mtime);
    const char *name;
};

struct vfs_mount {
    char path[FS_PATH_MAX];
    const struct vfs_ops *ops;
    struct vfs_node root;
    bool used;
};

struct mnt_ns;
struct mnt_ns *mnt_ns_default(void);
struct mnt_ns *mnt_ns_current(void);
struct mnt_ns *mnt_ns_copy(struct mnt_ns *src);
void mnt_ns_get(struct mnt_ns *ns);
void mnt_ns_put(struct mnt_ns *ns);

int vfs_mount_add(const char *path, const struct vfs_ops *ops,
                  const struct vfs_node *root);
int vfs_mount_remove(const char *path);
struct blkdev;
void vfs_blkdev_removed(struct blkdev *dev);
int vfs_resolve(const char *path, struct vfs_node *out);
int vfs_read(const struct vfs_node *node, void *buf, usize len, usize pos);
int vfs_readdir(const struct vfs_node *dir, u32 index, char *name, u32 *type);
int vfs_write(const struct vfs_node *node, const void *buf, usize len, usize pos);
int vfs_fsync(const struct vfs_node *node);
int vfs_truncate_node(const struct vfs_node *node, usize size);
int vfs_truncate(const char *path, usize size);
int vfs_statfs(const char *path, struct freax_statfs *out);
int vfs_symlink(const char *target, const char *path);
int vfs_readlink(const char *path, char *buf, usize cap);
int vfs_link(const char *oldpath, const char *newpath);
int vfs_get_time(const char *path, u64 *atime, u64 *mtime, u64 *ctime);
int vfs_set_time(const char *path, u64 atime, u64 mtime);
int vfs_rename(const struct vfs_node *olddir, const char *oldname,
               const struct vfs_node *newdir, const char *newname);
int vfs_create_node(const char *path, struct vfs_node *out);
int vfs_mkdir(const struct vfs_node *dir, const char *name, u32 mode,
              struct vfs_node *out);
int vfs_unlink(const struct vfs_node *dir, const char *name);
int vfs_rmdir(const struct vfs_node *dir, const char *name);
int vfs_set_meta(const char *path, u32 mode, u32 uid, u32 gid);
u32 vfs_mount_count(void);
bool vfs_path_on_submount(const char *path);
const struct vfs_ops *vfs_path_ops(const char *path);
int vfs_mount_at(u32 idx, const char **path);
const char *vfs_mount_type_at(u32 idx);

#endif
