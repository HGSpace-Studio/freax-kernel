#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/vfs.h>
#include <freax/errno.h>
#include <freax/random.h>
#include <asm/serial.h>
#include <asm/console.h>
#include <freax/gpu.h>

#define DEV_NULL     1
#define DEV_ZERO     2
#define DEV_URANDOM  3
#define DEV_RANDOM   4
#define DEV_TTY      5
#define DEV_CONSOLE  6
#define DEV_DRI      7
#define DEV_VGPU     8

struct dev_entry {
    const char *name;
    u32 id;
};

static const struct dev_entry dev_entries[] = {
    { "null", DEV_NULL },
    { "zero", DEV_ZERO },
    { "urandom", DEV_URANDOM },
    { "random", DEV_RANDOM },
    { "tty", DEV_TTY },
    { "console", DEV_CONSOLE },
    { "dri", DEV_DRI },
};

static const struct dev_entry *dev_by_name(const char *name)
{
    for (u32 i = 0; i < ARRAY_SIZE(dev_entries); i++)
        if (!strcmp(dev_entries[i].name, name))
            return &dev_entries[i];
    return NULL;
}

static const struct dev_entry *dev_by_id(u32 id)
{
    for (u32 i = 0; i < ARRAY_SIZE(dev_entries); i++)
        if (dev_entries[i].id == id)
            return &dev_entries[i];
    return NULL;
}

static int dev_lookup(const struct vfs_node *dir, const char *name,
                      struct vfs_node *out)
{
    const struct dev_entry *ent;
    usize dl;

    if (!dir || !name || !out)
        return -EINVAL;
    if (!strcmp(dir->path, "/dev") && !strcmp(name, "dri")) {
        if (!vgpu3d_available())
            return -ENOENT;
        memset(out, 0, sizeof(*out));
        out->type = VFS_DIR;
        out->ino = DEV_DRI;
        out->mode = 0755;
        strlcpy(out->path, "/dev/dri", sizeof(out->path));
        return 0;
    }
    if (!strcmp(dir->path, "/dev/dri")) {
        if (!vgpu3d_available() || strcmp(name, "renderD128"))
            return -ENOENT;
        memset(out, 0, sizeof(*out));
        out->type = VFS_FILE;
        out->ino = DEV_VGPU;
        out->mode = 0666;
        strlcpy(out->path, "/dev/dri/renderD128", sizeof(out->path));
        return 0;
    }
    ent = dev_by_name(name);
    if (!ent)
        return -ENOENT;
    dl = strlen(dir->path);
    if (dl + 1 + strlen(name) >= FS_PATH_MAX)
        return -ENAMETOOLONG;
    memset(out, 0, sizeof(*out));
    out->type = VFS_FILE;
    out->ino = ent->id;
    out->mode = 0666;
    snprintf(out->path, sizeof(out->path), "%s/%s", dir->path, name);
    return 0;
}

static int dev_readdir(const struct vfs_node *dir, u32 index, char *name,
                       u32 *type, struct vfs_node *out)
{
    (void)dir;
    (void)out;
    if (!name)
        return -EINVAL;
    if (dir && !strcmp(dir->path, "/dev/dri")) {
        if (index != 0)
            return -ENOENT;
        strlcpy(name, "renderD128", FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_FILE;
        return 0;
    }
    if (index >= ARRAY_SIZE(dev_entries))
        return -ENOENT;
    strlcpy(name, dev_entries[index].name, FS_NAME_MAX);
    if (type)
        *type = FS_TYPE_FILE;
    return 0;
}

static int dev_read(const struct vfs_node *node, void *buf, usize len,
                    usize pos)
{
    (void)pos;
    if (!buf && len)
        return -EFAULT;
    switch (node->ino) {
    case DEV_NULL:
        return 0;
    case DEV_ZERO:
        memset(buf, 0, len);
        return (int)len;
    case DEV_URANDOM:
    case DEV_RANDOM:
        return random_bytes(buf, len);
    case DEV_TTY:
    case DEV_CONSOLE: {
        int c = serial_read_byte();

        if (c < 0)
            return -EAGAIN;
        *(u8 *)buf = (u8)c;
        return 1;
    }
    default:
        return -ENODEV;
    }
}

static int dev_write(const struct vfs_node *node, const void *buf, usize len,
                     usize pos)
{
    (void)pos;
    if (!buf && len)
        return -EFAULT;
    switch (node->ino) {
    case DEV_NULL:
    case DEV_ZERO:
    case DEV_URANDOM:
    case DEV_RANDOM:
        return (int)len;
    case DEV_TTY:
    case DEV_CONSOLE:
        serial_write(buf, len);
        for (usize i = 0; i < len; i++)
            console_putc(((const char *)buf)[i]);
        return (int)len;
    default:
        return -ENODEV;
    }
}

static const struct vfs_ops dev_vfs_ops = {
    .lookup = dev_lookup,
    .readdir = dev_readdir,
    .read = dev_read,
    .write = dev_write,
    .name = "devtmpfs",
};

int devtmpfs_register_vfs(void)
{
    struct vfs_node root;

    memset(&root, 0, sizeof(root));
    root.type = VFS_DIR;
    root.mode = 0755;
    strlcpy(root.path, "/dev", sizeof(root.path));
    if (vfs_mount_add("/dev", &dev_vfs_ops, &root) != 0)
        return -EBUSY;
    pr_info("devtmpfs: mounted at /dev (%u nodes)\n",
            (u32)ARRAY_SIZE(dev_entries));
    return 0;
}

int devtmpfs_is_device(const char *path)
{
    struct vfs_node node;

    if (!path || strncmp(path, "/dev/", 5) != 0)
        return 0;
    if (vfs_resolve(path, &node) != 0)
        return 0;
    return node.priv == NULL && dev_by_id(node.ino) != NULL;
}
