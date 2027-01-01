#include <freax/types.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/vfs.h>
#include <freax/fs.h>
#include <freax/printk.h>
#include <freax/pci.h>
#include <freax/blkdev.h>
#include <freax/net.h>
#include <asm/smp.h>

#define SYSFS_TEXT_MAX 256
#define SYSFS_PCI_BUSES 256

static struct vfs_node sysfs_root = {
    .type = VFS_DIR,
    .ino = 1,
    .size = 0,
    .mode = 0555,
    .path = "/sys",
};

static void node_fill(struct vfs_node *out, u32 type, u32 ino, const char *path)
{
    out->type = type;
    out->ino = ino;
    out->size = 0;
    out->mode = (type == VFS_DIR) ? 0555 : 0444;
    out->uid = 0;
    out->gid = 0;
    out->priv = NULL;
    strlcpy(out->path, path, sizeof(out->path));
}

static int join_path(char *buf, usize cap, const char *dir, const char *name)
{
    int n = snprintf(buf, cap, "%s/%s", dir, name);

    return (n > 0 && (usize)n < cap) ? 0 : -ENAMETOOLONG;
}

static struct blkdev *blk_by_name(const char *name)
{
    for (struct blkdev *d = blkdev_first(); d; d = blkdev_next(d))
        if (!strcmp(d->name, name))
            return d;
    return NULL;
}

static u32 blk_index(struct blkdev *dev)
{
    u32 i = 0;

    for (struct blkdev *d = blkdev_first(); d; d = blkdev_next(d), i++)
        if (d == dev)
            return i;
    return 0;
}

static struct netdev *net_by_name(const char *name)
{
    for (struct netdev *d = netdev_first(); d; d = netdev_next(d))
        if (!strcmp(d->name, name))
            return d;
    return NULL;
}

static u32 net_index(struct netdev *dev)
{
    u32 i = 0;

    for (struct netdev *d = netdev_first(); d; d = netdev_next(d), i++)
        if (d == dev)
            return i;
    return 0;
}

static u32 hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return (u32)(c - '0');
    if (c >= 'a' && c <= 'f')
        return (u32)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F')
        return (u32)(c - 'A' + 10);
    return 0xFFFFFFFFu;
}

static u32 hex_field(const char *p, u32 count)
{
    u32 v = 0;

    for (u32 i = 0; i < count; i++) {
        u32 d = hex_digit(p[i]);

        if (d == 0xFFFFFFFFu)
            return 0xFFFFFFFFu;
        v = v * 16 + d;
    }
    return v;
}

static bool bdf_parse(const char *name, struct pci_dev *out)
{
    u32 bus, slot, func;

    if (strlen(name) != 12)
        return false;
    if (name[4] != ':' || name[7] != ':' || name[10] != '.')
        return false;
    bus = hex_field(name + 5, 2);
    slot = hex_field(name + 8, 2);
    func = hex_field(name + 11, 1);
    if (bus == 0xFFFFFFFFu || slot == 0xFFFFFFFFu || func == 0xFFFFFFFFu)
        return false;
    if (bus >= SYSFS_PCI_BUSES || slot > 31 || func > 7)
        return false;
    if (!pci_read_dev((u8)bus, (u8)slot, (u8)func, out))
        return false;
    return out->vendor != 0xFFFF;
}

static struct pci_dev *pci_by_index(u32 want)
{
    static struct pci_dev dev;
    const struct pci_dev *cached = pci_device_get(want);

    if (!cached)
        return NULL;
    dev = *cached;
    return &dev;
}

static void bdf_name(const struct pci_dev *dev, char *buf, usize cap)
{
    snprintf(buf, cap, "%04x:%02x:%02x.%x", 0, dev->bus, dev->slot, dev->func);
}

static const char *const pci_attrs[] = {
    "vendor", "device", "class", "irq",
};

static const char *const net_attrs[] = {
    "address", "mtu", "operstate", "statistics",
};

static const char *const net_stats[] = {
    "rx_packets", "tx_packets", "rx_dropped",
};

static const char *const blk_attrs[] = {
    "size", "dev",
};

static bool in_list(const char *const *list, u32 count, const char *name)
{
    for (u32 i = 0; i < count; i++)
        if (!strcmp(list[i], name))
            return true;
    return false;
}

static int pci_attr_lookup(const char *dir, const char *name,
                           struct vfs_node *out)
{
    char path[FS_PATH_MAX];
    char bdf[16];
    struct pci_dev dev;
    const char *last = strrchr(dir, '/');
    u32 ino;

    if (!last || !bdf_parse(last + 1, &dev))
        return -ENOENT;
    if (!in_list(pci_attrs, sizeof(pci_attrs) / sizeof(pci_attrs[0]), name))
        return -ENOENT;
    bdf_name(&dev, bdf, sizeof(bdf));
    if (join_path(path, sizeof(path), dir, name) != 0)
        return -ENAMETOOLONG;
    ino = 0x4000 + (u32)(name[0] == 'v' ? 1 : name[0] == 'd' ? 2 :
                         name[0] == 'c' ? 3 : 4);
    node_fill(out, VFS_FILE, ino, path);
    return 0;
}

static int sysfs_lookup(const struct vfs_node *dir, const char *name,
                        struct vfs_node *out)
{
    char path[FS_PATH_MAX];
    const char *d = dir->path;

    if (!strcmp(d, "/sys")) {
        if (!strcmp(name, "block") || !strcmp(name, "class") ||
            !strcmp(name, "devices") || !strcmp(name, "bus") ||
            !strcmp(name, "dev")) {
            snprintf(path, sizeof(path), "/sys/%s", name);
            node_fill(out, VFS_DIR, 2, path);
            return 0;
        }
        return -ENOENT;
    }
    if (!strcmp(d, "/sys/dev")) {
        if (strcmp(name, "char"))
            return -ENOENT;
        node_fill(out, VFS_DIR, 0x510, "/sys/dev/char");
        return 0;
    }
    if (!strcmp(d, "/sys/dev/char")) {
        if (strcmp(name, "226:128"))
            return -ENOENT;
        node_fill(out, VFS_DIR, 0x511, "/sys/dev/char/226:128");
        return 0;
    }
    if (!strcmp(d, "/sys/dev/char/226:128")) {
        if (strcmp(name, "device"))
            return -ENOENT;
        node_fill(out, VFS_DIR, 0x512, "/sys/dev/char/226:128/device");
        return 0;
    }
    if (!strcmp(d, "/sys/dev/char/226:128/device/drm")) {
        if (strcmp(name, "renderD128"))
            return -ENOENT;
        node_fill(out, VFS_DIR, 0x51b,
                  "/sys/dev/char/226:128/device/drm/renderD128");
        return 0;
    }
    if (!strcmp(d, "/sys/dev/char/226:128/device")) {
        static const char *const attrs[] = {
            "subsystem", "uevent", "revision", "vendor", "device",
            "subsystem_vendor", "subsystem_device"
        };
        bool found = false;

        for (u32 i = 0; i < ARRAY_SIZE(attrs); i++)
            if (!strcmp(name, attrs[i]))
                found = true;
        if (!strcmp(name, "drm")) {
            node_fill(out, VFS_DIR, 0x51a,
                      "/sys/dev/char/226:128/device/drm");
            return 0;
        }
        if (!found)
            return -ENOENT;
        snprintf(path, sizeof(path), "/sys/dev/char/226:128/device/%s", name);
        node_fill(out, !strcmp(name, "subsystem") ? VFS_SYMLINK : VFS_FILE,
                  0x513 + (u32)(name[0] == 's' && name[1] == 'u' && name[2] == 'b' && name[3] == 's' ? 1 : 0),
                  path);
        return 0;
    }
    if (!strcmp(d, "/sys/block")) {
        struct blkdev *b = blk_by_name(name);

        if (!b)
            return -ENOENT;
        snprintf(path, sizeof(path), "/sys/block/%s", name);
        node_fill(out, VFS_DIR, 0x100 + blk_index(b), path);
        return 0;
    }
    if (!strncmp(d, "/sys/block/", 11) && !strchr(d + 11, '/')) {
        if (!in_list(blk_attrs, sizeof(blk_attrs) / sizeof(blk_attrs[0]), name))
            return -ENOENT;
        if (join_path(path, sizeof(path), d, name) != 0)
            return -ENAMETOOLONG;
        node_fill(out, VFS_FILE, 0x200 + (u32)(name[0] == 'd'), path);
        return 0;
    }
    if (!strcmp(d, "/sys/class")) {
        if (strcmp(name, "net"))
            return -ENOENT;
        node_fill(out, VFS_DIR, 3, "/sys/class/net");
        return 0;
    }
    if (!strcmp(d, "/sys/class/net")) {
        struct netdev *n = net_by_name(name);

        if (!n)
            return -ENOENT;
        snprintf(path, sizeof(path), "/sys/class/net/%s", name);
        node_fill(out, VFS_DIR, 0x300 + net_index(n), path);
        return 0;
    }
    if (!strncmp(d, "/sys/class/net/", 15)) {
        const char *rest = d + 15;
        const char *slash = strchr(rest, '/');

        if (!slash) {
            if (!in_list(net_attrs, sizeof(net_attrs) / sizeof(net_attrs[0]),
                         name))
                return -ENOENT;
            if (join_path(path, sizeof(path), d, name) != 0)
                return -ENAMETOOLONG;
            if (!strcmp(name, "statistics")) {
                node_fill(out, VFS_DIR, 0x380, path);
                return 0;
            }
            node_fill(out, VFS_FILE, 0x310 + (u32)(name[0] == 'm') +
                                    (u32)(name[0] == 'o'), path);
            return 0;
        }
        if (!strcmp(slash, "/statistics")) {
            if (!in_list(net_stats, sizeof(net_stats) / sizeof(net_stats[0]),
                         name))
                return -ENOENT;
            if (join_path(path, sizeof(path), d, name) != 0)
                return -ENAMETOOLONG;
            node_fill(out, VFS_FILE, 0x390 + (u32)(name[3] == 'p') +
                                    (u32)(name[0] == 't'), path);
            return 0;
        }
        return -ENOENT;
    }
    if (!strcmp(d, "/sys/devices")) {
        u32 bus;

        if (!strcmp(name, "system")) {
            node_fill(out, VFS_DIR, 0x3c, "/sys/devices/system");
            return 0;
        }
        if (strncmp(name, "pci0000:", 8) || strlen(name) != 10)
            return -ENOENT;
        bus = hex_field(name + 8, 2);
        if (bus == 0xFFFFFFFFu || bus >= SYSFS_PCI_BUSES)
            return -ENOENT;
        snprintf(path, sizeof(path), "/sys/devices/%s", name);
        node_fill(out, VFS_DIR, 0x40 + bus, path);
        return 0;
    }
    if (!strcmp(d, "/sys/devices/system")) {
        if (strcmp(name, "cpu"))
            return -ENOENT;
        node_fill(out, VFS_DIR, 0x3d, "/sys/devices/system/cpu");
        return 0;
    }
    if (!strcmp(d, "/sys/devices/system/cpu")) {
        if (strcmp(name, "online") && strcmp(name, "possible") &&
            strcmp(name, "present"))
            return -ENOENT;
        snprintf(path, sizeof(path), "/sys/devices/system/cpu/%s", name);
        node_fill(out, VFS_FILE, 0x3e, path);
        return 0;
    }
    if (!strncmp(d, "/sys/devices/pci0000:", 21) && !strchr(d + 21, '/')) {
        struct pci_dev dev;

        if (!bdf_parse(name, &dev))
            return -ENOENT;
        snprintf(path, sizeof(path), "%s/%s", d, name);
        node_fill(out, VFS_DIR, 0x500, path);
        return 0;
    }
    if (!strncmp(d, "/sys/devices/", 13))
        return pci_attr_lookup(d, name, out);
    if (!strcmp(d, "/sys/bus")) {
        if (strcmp(name, "pci"))
            return -ENOENT;
        node_fill(out, VFS_DIR, 4, "/sys/bus/pci");
        return 0;
    }
    if (!strcmp(d, "/sys/bus/pci")) {
        if (strcmp(name, "devices"))
            return -ENOENT;
        node_fill(out, VFS_DIR, 5, "/sys/bus/pci/devices");
        return 0;
    }
    if (!strcmp(d, "/sys/bus/pci/devices")) {
        struct pci_dev *dev = pci_by_index(0);
        char bdf[16];
        u32 i = 0;

        while (dev) {
            bdf_name(dev, bdf, sizeof(bdf));
            if (!strcmp(bdf, name)) {
                snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s", bdf);
                node_fill(out, VFS_DIR, 0x600 + i, path);
                return 0;
            }
            i++;
            dev = pci_by_index(i);
        }
        return -ENOENT;
    }
    if (!strncmp(d, "/sys/bus/pci/devices/", 21))
        return pci_attr_lookup(d, name, out);
    return -ENOENT;
}

static int sysfs_readdir(const struct vfs_node *dir, u32 index, char *name,
                         u32 *type, struct vfs_node *out)
{
    const char *d = dir->path;

    (void)out;
    if (!strcmp(d, "/sys")) {
        static const char *const top[] = { "block", "bus", "class", "dev", "devices" };

        if (index >= 5)
            return -1;
        strlcpy(name, top[index], FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_DIR;
        return 0;
    }
    if (!strcmp(d, "/sys/dev")) {
        if (index != 0)
            return -1;
        strlcpy(name, "char", FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_DIR;
        return 0;
    }
    if (!strcmp(d, "/sys/dev/char")) {
        if (index != 0)
            return -1;
        strlcpy(name, "226:128", FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_DIR;
        return 0;
    }
    if (!strcmp(d, "/sys/dev/char/226:128")) {
        if (index != 0)
            return -1;
        strlcpy(name, "device", FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_DIR;
        return 0;
    }
    if (!strcmp(d, "/sys/dev/char/226:128/device")) {
        static const char *const attrs[] = {
            "subsystem", "uevent", "revision", "vendor", "device",
            "subsystem_vendor", "subsystem_device", "drm"
        };

        if (index >= ARRAY_SIZE(attrs))
            return -1;
        if (index == ARRAY_SIZE(attrs) - 1) {
            strlcpy(name, "drm", FS_NAME_MAX);
            if (type)
                *type = FS_TYPE_DIR;
            return 0;
        }
        strlcpy(name, attrs[index], FS_NAME_MAX);
        if (type)
            *type = index == 0 ? FS_TYPE_SYMLINK : FS_TYPE_FILE;
        return 0;
    }
    if (!strcmp(d, "/sys/dev/char/226:128/device/drm")) {
        if (index != 0)
            return -1;
        strlcpy(name, "renderD128", FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_DIR;
        return 0;
    }
    if (!strcmp(d, "/sys/block")) {
        u32 i = 0;

        for (struct blkdev *b = blkdev_first(); b; b = blkdev_next(b), i++) {
            if (i != index)
                continue;
            strlcpy(name, b->name, FS_NAME_MAX);
            if (type)
                *type = FS_TYPE_DIR;
            return 0;
        }
        return -1;
    }
    if (!strncmp(d, "/sys/block/", 11) && !strchr(d + 11, '/')) {
        if (index >= sizeof(blk_attrs) / sizeof(blk_attrs[0]))
            return -1;
        strlcpy(name, blk_attrs[index], FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_FILE;
        return 0;
    }
    if (!strcmp(d, "/sys/class")) {
        if (index >= 1)
            return -1;
        strlcpy(name, "net", FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_DIR;
        return 0;
    }
    if (!strcmp(d, "/sys/class/net")) {
        u32 i = 0;

        for (struct netdev *n = netdev_first(); n; n = netdev_next(n), i++) {
            if (i != index)
                continue;
            strlcpy(name, n->name, FS_NAME_MAX);
            if (type)
                *type = FS_TYPE_DIR;
            return 0;
        }
        return -1;
    }
    if (!strncmp(d, "/sys/class/net/", 15)) {
        if (!strchr(d + 15, '/')) {
            if (index >= sizeof(net_attrs) / sizeof(net_attrs[0]))
                return -1;
            strlcpy(name, net_attrs[index], FS_NAME_MAX);
            if (type)
                *type = (index == 3) ? FS_TYPE_DIR : FS_TYPE_FILE;
            return 0;
        }
        if (index >= sizeof(net_stats) / sizeof(net_stats[0]))
            return -1;
        strlcpy(name, net_stats[index], FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_FILE;
        return 0;
    }
    if (!strcmp(d, "/sys/devices")) {
        char buf[16];
        int n;

        if (index == SYSFS_PCI_BUSES) {
            strlcpy(name, "system", FS_NAME_MAX);
            if (type)
                *type = FS_TYPE_DIR;
            return 0;
        }
        if (index > SYSFS_PCI_BUSES)
            return -1;
        n = snprintf(buf, sizeof(buf), "pci0000:%02x", index);
        if (n <= 0)
            return -1;
        strlcpy(name, buf, FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_DIR;
        return 0;
    }
    if (!strcmp(d, "/sys/devices/system")) {
        if (index >= 1)
            return -1;
        strlcpy(name, "cpu", FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_DIR;
        return 0;
    }
    if (!strcmp(d, "/sys/devices/system/cpu")) {
        static const char *const cpu_attrs[] = { "online", "possible", "present" };

        if (index >= 3)
            return -1;
        strlcpy(name, cpu_attrs[index], FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_FILE;
        return 0;
    }
    if (!strncmp(d, "/sys/devices/pci0000:", 21) && !strchr(d + 21, '/')) {
        struct pci_dev *dev = pci_by_index(index);
        char bdf[16];

        if (!dev)
            return -1;
        bdf_name(dev, bdf, sizeof(bdf));
        strlcpy(name, bdf, FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_DIR;
        return 0;
    }
    if (!strncmp(d, "/sys/devices/", 13) ||
        !strncmp(d, "/sys/bus/pci/devices/", 21)) {
        if (index >= sizeof(pci_attrs) / sizeof(pci_attrs[0]))
            return -1;
        strlcpy(name, pci_attrs[index], FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_FILE;
        return 0;
    }
    if (!strcmp(d, "/sys/bus")) {
        if (index >= 1)
            return -1;
        strlcpy(name, "pci", FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_DIR;
        return 0;
    }
    if (!strcmp(d, "/sys/bus/pci")) {
        if (index >= 1)
            return -1;
        strlcpy(name, "devices", FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_DIR;
        return 0;
    }
    if (!strcmp(d, "/sys/bus/pci/devices")) {
        struct pci_dev *dev = pci_by_index(index);
        char bdf[16];

        if (!dev)
            return -1;
        bdf_name(dev, bdf, sizeof(bdf));
        strlcpy(name, bdf, FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_DIR;
        return 0;
    }
    return -1;
}

static usize sysfs_gen_blk(struct blkdev *b, const char *attr, char *buf,
                           usize cap)
{
    int n;

    if (!strcmp(attr, "size"))
        n = snprintf(buf, cap, "%lu\n", (unsigned long)b->sectors);
    else if (!strcmp(attr, "dev"))
        n = snprintf(buf, cap, "%u\n", (unsigned)blk_index(b));
    else
        return 0;
    return n > 0 ? (usize)n : 0;
}

static usize sysfs_gen_net(struct netdev *nd, const char *attr, char *buf,
                           usize cap)
{
    int n;

    if (!strcmp(attr, "address"))
        n = snprintf(buf, cap, "%02x:%02x:%02x:%02x:%02x:%02x\n", nd->mac[0],
                     nd->mac[1], nd->mac[2], nd->mac[3], nd->mac[4], nd->mac[5]);
    else if (!strcmp(attr, "mtu"))
        n = snprintf(buf, cap, "%u\n", (unsigned)nd->mtu);
    else if (!strcmp(attr, "operstate"))
        n = snprintf(buf, cap, "%s\n", nd->up ? "up" : "down");
    else if (!strcmp(attr, "rx_packets"))
        n = snprintf(buf, cap, "%lu\n", (unsigned long)nd->rx_packets);
    else if (!strcmp(attr, "tx_packets"))
        n = snprintf(buf, cap, "%lu\n", (unsigned long)nd->tx_packets);
    else if (!strcmp(attr, "rx_dropped"))
        n = snprintf(buf, cap, "%lu\n", (unsigned long)nd->rx_dropped);
    else
        return 0;
    return n > 0 ? (usize)n : 0;
}

static usize sysfs_gen_pci(struct pci_dev *dev, const char *attr, char *buf,
                           usize cap)
{
    int n;

    if (!strcmp(attr, "vendor"))
        n = snprintf(buf, cap, "0x%04x\n", (unsigned)dev->vendor);
    else if (!strcmp(attr, "device"))
        n = snprintf(buf, cap, "0x%04x\n", (unsigned)dev->device);
    else if (!strcmp(attr, "class"))
        n = snprintf(buf, cap, "0x%06x\n",
                     ((unsigned)dev->class_code << 16) |
                     ((unsigned)dev->subclass << 8) | (unsigned)dev->prog_if);
    else if (!strcmp(attr, "irq"))
        n = snprintf(buf, cap, "%u\n", (unsigned)dev->irq);
    else
        return 0;
    return n > 0 ? (usize)n : 0;
}

static usize sysfs_generate(const char *path, char *buf, usize cap)
{
    const char *attr = strrchr(path, '/');
    char dir[FS_PATH_MAX];
    usize n;

    if (!attr || !attr[1])
        return 0;
    attr++;
    n = (usize)(attr - path - 1);
    if (n >= sizeof(dir))
        return 0;
    memcpy(dir, path, n);
    dir[n] = 0;

    if (!strcmp(dir, "/sys/dev/char/226:128/device")) {
        const char *val = NULL;
        char tmp[64];

        if (!strcmp(attr, "uevent")) {
            int r = snprintf(tmp, sizeof(tmp),
                             "PCI_SLOT_NAME=0000:00:01.0\nDRIVER=virtio_gpu\n");

            memcpy(buf, tmp, (usize)r);
            return (usize)r;
        }
        if (!strcmp(attr, "vendor") || !strcmp(attr, "subsystem_vendor"))
            val = "1af4\n";
        else if (!strcmp(attr, "device"))
            val = "1050\n";
        else if (!strcmp(attr, "subsystem_device"))
            val = "1100\n";
        else if (!strcmp(attr, "revision"))
            val = "01\n";
        if (!val)
            return 0;
        n = strlen(val);
        if (n > cap)
            n = cap;
        memcpy(buf, val, n);
        return n;
    }
    if (!strcmp(dir, "/sys/devices/system/cpu")) {
        u32 n = smp_cpus_online();
        int r = snprintf(buf, cap, "0-%u\n", n ? n - 1 : 0);

        return r > 0 ? (usize)r : 0;
    }
    if (!strncmp(dir, "/sys/block/", 11)) {
        struct blkdev *b = blk_by_name(dir + 11);

        return b ? sysfs_gen_blk(b, attr, buf, cap) : 0;
    }
    if (!strncmp(dir, "/sys/class/net/", 15)) {
        struct netdev *nd;
        char name[FS_NAME_MAX];
        const char *p = dir + 15;
        usize len = 0;

        while (p[len] && p[len] != '/' && len < sizeof(name) - 1) {
            name[len] = p[len];
            len++;
        }
        name[len] = 0;
        nd = net_by_name(name);
        return nd ? sysfs_gen_net(nd, attr, buf, cap) : 0;
    }
    if (!strncmp(dir, "/sys/devices/", 13) ||
        !strncmp(dir, "/sys/bus/pci/devices/", 21)) {
        const char *bdf = strrchr(dir, '/');
        struct pci_dev dev;

        if (!bdf || !bdf_parse(bdf + 1, &dev))
            return 0;
        return sysfs_gen_pci(&dev, attr, buf, cap);
    }
    return 0;
}

static int sysfs_read(const struct vfs_node *node, void *buf, usize len,
                      usize pos)
{
    char text[SYSFS_TEXT_MAX];
    usize n;

    if (!buf)
        return -EINVAL;
    n = sysfs_generate(node->path, text, sizeof(text));
    if (pos >= n)
        return 0;
    if (pos + len > n)
        len = n - pos;
    memcpy(buf, text + pos, len);
    return (int)len;
}

static int sysfs_write(const struct vfs_node *node, const void *buf, usize len,
                       usize pos)
{
    (void)node;
    (void)buf;
    (void)len;
    (void)pos;
    return -EROFS;
}

static int sysfs_create(const struct vfs_node *dir, const char *name, u32 mode,
                        struct vfs_node *out)
{
    (void)dir;
    (void)name;
    (void)mode;
    (void)out;
    return -EROFS;
}

static int sysfs_set_meta(const struct vfs_node *node, u32 mode, u32 uid,
                          u32 gid)
{
    (void)node;
    (void)mode;
    (void)uid;
    (void)gid;
    return -EROFS;
}

static int sysfs_readlink(const struct vfs_node *node, char *buf, usize cap)
{
    const char *target = NULL;

    if (!node || !buf || !cap)
        return -EINVAL;
    if (!strcmp(node->path, "/sys/dev/char/226:128/device/subsystem"))
        target = "../../../../bus/pci";
    if (!target)
        return -EINVAL;
    usize n = strlen(target);
    if (n >= cap)
        n = cap - 1;
    memcpy(buf, target, n);
    buf[n] = 0;
    return (int)n;
}

static const struct vfs_ops sysfs_ops = {
    .lookup = sysfs_lookup,
    .readdir = sysfs_readdir,
    .read = sysfs_read,
    .write = sysfs_write,
    .create = sysfs_create,
    .set_meta = sysfs_set_meta,
    .readlink = sysfs_readlink,
    .name = "sysfs",
};

void sysfs_init(void)
{
    if (vfs_mount_add("/sys", &sysfs_ops, &sysfs_root) == 0)
        pr_info("sysfs: mounted /sys\n");
}
