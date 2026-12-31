#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/mm.h>
#include <freax/blkdev.h>
#include <freax/vfs.h>
#include <freax/errno.h>
#include <freax/spinlock.h>

#define FAT32_MAX_FS        4
#define FAT32_DIR_MAX_SCAN  200000u
#define FAT32_DIR_CLUSTERS  4096u
#define FAT32_CLUSTER_MAX   0x0FFFFFF7u
#define FAT32_EOC_MIN       0x0FFFFFF8u
#define FAT12_EOC_MIN       0x0FF8u
#define FAT16_EOC_MIN       0xFFF8u
#define FAT32_ATTR_LFN      0x0F
#define FAT32_ATTR_VOLUME   0x08
#define FAT32_ATTR_DIR      0x10
#define FAT32_ATTR_ARCHIVE  0x20
#define FAT32_NAME_MAX      255

struct fat32_fs {
    struct blkdev *dev;
    u32 bytes_per_sector;
    u32 sectors_per_cluster;
    u32 reserved_sectors;
    u32 num_fats;
    u32 fat_size;
    u32 total_sectors;
    u32 fat_bits;
    u32 root_entries;
    u32 root_dir_sector;
    u32 root_dir_sectors;
    u32 root_cluster;
    u32 first_data_sector;
    u32 cluster_count;
    u32 mount_id;
    char label[16];
    char mount[FS_PATH_MAX];
    bool used;
    struct vfs_ops ops;
    struct spinlock fat_lock;
    u64 base_lba;
    u32 cache_lba;
    u8 cache[512];
    bool cache_valid;
};

struct fat32_dirent {
    char name[FAT32_NAME_MAX + 1];
    char short_name[13];
    u32 cluster;
    u64 size;
    u8 attr;
};

static struct fat32_fs fat32_tab[FAT32_MAX_FS];
static u32 fat32_count;

static u16 le16(const u8 *p)
{
    return (u16)(p[0] | ((u16)p[1] << 8));
}

static u32 le32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) |
           ((u32)p[3] << 24);
}

static u64 le64(const u8 *p)
{
    return (u64)le32(p) | ((u64)le32(p + 4) << 32);
}

static int ci_equal(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = *a;
        char cb = *b;

        if (ca >= 'a' && ca <= 'z')
            ca = (char)(ca - 'a' + 'A');
        if (cb >= 'a' && cb <= 'z')
            cb = (char)(cb - 'a' + 'A');
        if (ca != cb)
            return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static u32 fat_sector_lba(struct fat32_fs *fs, u32 sector)
{
    return fs->reserved_sectors + sector;
}

static int fat_read_sector(struct fat32_fs *fs, u32 lba, void *buf)
{
    return blkdev_read(fs->dev, fs->base_lba + lba, 1, buf) == 0 ? 0 : -EIO;
}

static int fat_is_eoc(struct fat32_fs *fs, u32 cluster)
{
    if (fs->fat_bits == 12)
        return cluster >= FAT12_EOC_MIN;
    if (fs->fat_bits == 16)
        return cluster >= FAT16_EOC_MIN;
    return cluster >= FAT32_EOC_MIN;
}

static int fat_next_cluster(struct fat32_fs *fs, u32 cluster, u32 *next)
{
    u32 off;
    u32 sector;
    u32 within;
    u8 buf[512];
    u64 irq;

    if (cluster == 0) {
        *next = FAT32_EOC_MIN;
        return 0;
    }
    if (cluster < 2 || cluster >= fs->cluster_count + 2)
        return -EIO;
    if (fs->fat_bits == 12)
        off = cluster + cluster / 2;
    else if (fs->fat_bits == 16)
        off = cluster * 2;
    else
        off = cluster * 4;
    sector = off / 512;
    within = off % 512;
    irq = spin_lock_irqsave(&fs->fat_lock);
    if (!fs->cache_valid || fs->cache_lba != sector) {
        if (fat_read_sector(fs, fat_sector_lba(fs, sector), fs->cache) != 0) {
            fs->cache_valid = false;
            spin_unlock_irqrestore(&fs->fat_lock, irq);
            return -EIO;
        }
        fs->cache_lba = sector;
        fs->cache_valid = true;
    }
    memcpy(buf, fs->cache, sizeof(buf));
    spin_unlock_irqrestore(&fs->fat_lock, irq);
    if (fs->fat_bits == 12) {
        u16 v = le16(buf + within);

        v = (cluster & 1) ? (u16)(v >> 4) : (u16)(v & 0x0fff);
        *next = v;
    } else if (fs->fat_bits == 16) {
        *next = le16(buf + within);
    } else {
        *next = le32(buf + within) & 0x0FFFFFFFu;
    }
    return 0;
}

static int cluster_valid(struct fat32_fs *fs, u32 cluster)
{
    return cluster >= 2 && cluster < fs->cluster_count + 2;
}

static int read_cluster(struct fat32_fs *fs, u32 cluster, void *buf)
{
    u64 lba;
    u32 count;

    if (cluster == 0 && fs->fat_bits < 32) {
        lba = fs->root_dir_sector;
        count = fs->root_dir_sectors;
        if (!count || lba + count > fs->total_sectors)
            return -EIO;
        return blkdev_read(fs->dev, fs->base_lba + lba, count, buf) == 0 ? 0 : -EIO;
    }
    if (!cluster_valid(fs, cluster))
        return -EIO;
    lba = (u64)fs->first_data_sector +
          (u64)(cluster - 2) * fs->sectors_per_cluster;
    count = fs->sectors_per_cluster;
    if (lba + count > fs->total_sectors)
        return -EIO;
    return blkdev_read(fs->dev, fs->base_lba + lba, count, buf) == 0 ? 0 : -EIO;
}

static u8 lfn_checksum(const u8 *short_name)
{
    u8 sum = 0;

    for (u32 i = 0; i < 11; i++)
        sum = (u8)(((sum & 1) ? 0x80 : 0) + (sum >> 1) + short_name[i]);
    return sum;
}

static void short_name(const u8 *ent, char *out, usize cap)
{
    char base[9];
    char ext[4];
    u32 b = 0;
    u32 e = 0;

    for (u32 i = 0; i < 8; i++) {
        u8 c = ent[i];

        if (c == ' ')
            continue;
        if (i == 0 && c == 0x05)
            c = 0xE5;
        if (b + 1 < sizeof(base))
            base[b++] = (char)c;
    }
    base[b] = 0;
    for (u32 i = 8; i < 11; i++) {
        u8 c = ent[i];

        if (c == ' ')
            continue;
        if (e + 1 < sizeof(ext))
            ext[e++] = (char)c;
    }
    ext[e] = 0;
    if (ent[12] & 0x08) {
        for (u32 i = 0; base[i]; i++)
            if (base[i] >= 'A' && base[i] <= 'Z')
                base[i] = (char)(base[i] - 'A' + 'a');
    }
    if (ent[12] & 0x10) {
        for (u32 i = 0; ext[i]; i++)
            if (ext[i] >= 'A' && ext[i] <= 'Z')
                ext[i] = (char)(ext[i] - 'A' + 'a');
    }
    if (e)
        snprintf(out, cap, "%s.%s", base, ext);
    else
        snprintf(out, cap, "%s", base);
}

static int utf16_to_utf8(const u16 *in, u32 count, char *out, usize cap)
{
    usize o = 0;

    for (u32 i = 0; i < count; i++) {
        u32 cp = in[i];

        if (cp == 0 || cp == 0xFFFF)
            continue;
        if (cp >= 0xD800 && cp <= 0xDFFF)
            cp = '?';
        if (cp < 0x80) {
            if (o + 1 >= cap)
                return -ENAMETOOLONG;
            out[o++] = (char)cp;
        } else if (cp < 0x800) {
            if (o + 2 >= cap)
                return -ENAMETOOLONG;
            out[o++] = (char)(0xC0 | (cp >> 6));
            out[o++] = (char)(0x80 | (cp & 0x3F));
        } else {
            if (o + 3 >= cap)
                return -ENAMETOOLONG;
            out[o++] = (char)(0xE0 | (cp >> 12));
            out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[o++] = (char)(0x80 | (cp & 0x3F));
        }
    }
    out[o] = 0;
    return (int)o;
}

static void lfn_store(u16 *name16, const u8 *ent)
{
    u32 seq = ent[0] & 0x1F;
    u32 base;
    static const u8 off[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };

    if (seq == 0 || seq > 20)
        return;
    base = (seq - 1) * 13;
    for (u32 i = 0; i < 13; i++) {
        name16[base + i] = (u16)(ent[off[i]] | ((u16)ent[off[i] + 1] << 8));
    }
}

static int dir_entry_next(struct fat32_fs *fs, u32 dir_cluster, u32 *index,
                          struct fat32_dirent *out, int want_index)
{
    u32 cluster = dir_cluster;
    u32 seen = 0;
    u32 steps = 0;
    u8 *buf;
    u16 name16[260];
    bool lfn_pending = false;
    u8 lfn_sum = 0;
    u32 lfn_next = 0;
    int lfn_count = 0;
    int ret = -ENOENT;
    u32 index_limit = *index;

    {
        u32 dir_bytes = (cluster == 0 && fs->fat_bits < 32) ?
            fs->root_dir_sectors * 512 : fs->sectors_per_cluster * 512;

        buf = kmalloc(dir_bytes);
        if (!buf)
            return -ENOMEM;
    }
    while (cluster == 0 || cluster_valid(fs, cluster)) {
        u32 dir_bytes = (cluster == 0 && fs->fat_bits < 32) ?
            fs->root_dir_sectors * 512 : fs->sectors_per_cluster * 512;

        if (read_cluster(fs, cluster, buf) != 0) {
            ret = -EIO;
            break;
        }
        for (u32 off = 0; off + 32 <= dir_bytes; off += 32) {
            const u8 *ent = buf + off;
            u8 attr = ent[11];

            if (ent[0] == 0x00) {
                ret = -ENOENT;
                goto out;
            }
            if (ent[0] == 0xE5) {
                lfn_pending = false;
                lfn_count = 0;
                continue;
            }
            if ((attr & 0x3F) == FAT32_ATTR_LFN) {
                u32 seq = ent[0] & 0x1F;

                if (ent[0] & 0x40) {
                    u8 sum = ent[13];

                    if (seq == 0 || seq > 20) {
                        lfn_pending = false;
                        continue;
                    }
                    memset(name16, 0, sizeof(name16));
                    lfn_sum = sum;
                    lfn_next = seq - 1;
                    lfn_count = (int)seq;
                    lfn_store(name16, ent);
                    lfn_pending = true;
                } else if (lfn_pending && seq == lfn_next) {
                    lfn_store(name16, ent);
                    if (lfn_next > 0)
                        lfn_next--;
                } else {
                    lfn_pending = false;
                    lfn_count = 0;
                }
                continue;
            }
            if (attr & FAT32_ATTR_VOLUME) {
                lfn_pending = false;
                continue;
            }
            {
                char sname[13];
                char lname[FAT32_NAME_MAX + 1];
                bool have_lfn = false;

                short_name(ent, sname, sizeof(sname));
                lname[0] = 0;
                if (lfn_pending && lfn_count > 0 && lfn_sum == lfn_checksum(ent)) {
                    if (utf16_to_utf8(name16, (u32)lfn_count * 13, lname,
                                      sizeof(lname)) > 0)
                        have_lfn = true;
                }
                lfn_pending = false;
                lfn_count = 0;
                if (!strcmp(sname, ".") || !strcmp(sname, ".."))
                    continue;
                if (seen == index_limit) {
                    memset(out, 0, sizeof(*out));
                    if (have_lfn)
                        strlcpy(out->name, lname, sizeof(out->name));
                    else
                        strlcpy(out->name, sname, sizeof(out->name));
                    strlcpy(out->short_name, sname, sizeof(out->short_name));
                    out->attr = attr;
                    out->cluster = ((u32)le16(ent + 20) << 16) | le16(ent + 26);
                    out->size = le32(ent + 28);
                    *index = index_limit;
                    ret = 0;
                    goto out;
                }
                seen++;
            }
        }
        {
            u32 next;

            if (fat_next_cluster(fs, cluster, &next) != 0) {
                ret = -EIO;
                break;
            }
            if (fat_is_eoc(fs, next)) {
                ret = -ENOENT;
                break;
            }
            if (next == cluster || !cluster_valid(fs, next) ||
                ++steps > FAT32_DIR_CLUSTERS) {
                ret = -ELOOP;
                break;
            }
            cluster = next;
        }
    }
    if (!cluster_valid(fs, cluster))
        ret = -EIO;
out:
    kfree(buf);
    return ret;
}

static struct fat32_fs *fat32_of(const struct vfs_node *node)
{
    return node ? (struct fat32_fs *)node->priv : NULL;
}

static int fat32_lookup(const struct vfs_node *dir, const char *name,
                        struct vfs_node *out)
{
    struct fat32_fs *fs = fat32_of(dir);
    struct fat32_dirent ent;
    u32 index = 0;
    int ret;

    if (!fs || !name || !*name || !out)
        return -EINVAL;
    for (u32 attempt = 0; attempt <= FAT32_DIR_MAX_SCAN; attempt++) {
        ret = dir_entry_next(fs, dir->ino, &index, &ent, (int)index);
        if (ret == -ENOENT)
            return -ENOENT;
        if (ret != 0)
            return ret;
        if (ci_equal(ent.name, name) || ci_equal(ent.short_name, name))
            break;
        index++;
        if (index > FAT32_DIR_MAX_SCAN)
            return -ENAMETOOLONG;
    }
    memset(out, 0, sizeof(*out));
    out->priv = fs;
    out->ino = ent.cluster;
    out->type = (ent.attr & FAT32_ATTR_DIR) ? VFS_DIR : VFS_FILE;
    out->size = (ent.attr & FAT32_ATTR_DIR) ? 0 : ent.size;
    out->mode = (ent.attr & FAT32_ATTR_DIR) ? 0555 : 0444;
    out->uid = 0;
    out->gid = 0;
    if (strlen(dir->path) + 1 + strlen(name) >= FS_PATH_MAX)
        return -ENAMETOOLONG;
    snprintf(out->path, sizeof(out->path), "%s/%s",
             strcmp(dir->path, "/") == 0 ? "" : dir->path, name);
    return 0;
}

static int fat32_readdir(const struct vfs_node *dir, u32 index, char *name,
                         u32 *type, struct vfs_node *out)
{
    struct fat32_fs *fs = fat32_of(dir);
    struct fat32_dirent ent;
    u32 cursor = index;
    int ret;

    (void)out;
    if (!fs || !name)
        return -EINVAL;
    ret = dir_entry_next(fs, dir->ino, &cursor, &ent, (int)index);
    if (ret != 0)
        return ret;
    strlcpy(name, ent.name, FS_NAME_MAX);
    if (type)
        *type = (ent.attr & FAT32_ATTR_DIR) ? FS_TYPE_DIR : FS_TYPE_FILE;
    return 0;
}

static int fat32_read_file(struct fat32_fs *fs, u32 start, u64 size, void *buf,
                           usize len, usize pos)
{
    u32 cluster_bytes = fs->sectors_per_cluster * 512;
    u32 cluster = start;
    u32 skip;
    usize done = 0;
    u8 *cbuf;
    u32 steps = 0;
    u32 max_steps;
    u32 seen[64];
    u32 seen_n = 0;

    if (!fs || !buf)
        return -EINVAL;
    if (pos >= size)
        return 0;
    if (len > size - pos)
        len = (usize)(size - pos);
    if (!cluster_valid(fs, cluster))
        return -EIO;
    max_steps = (u32)((size + cluster_bytes - 1) / cluster_bytes) + 2;
    skip = (u32)(pos / cluster_bytes);
    if (skip > max_steps)
        return -EIO;
    for (u32 i = 0; i < skip; i++) {
        u32 next;

        if (fat_next_cluster(fs, cluster, &next) != 0)
            return -EIO;
        if (fat_is_eoc(fs, next))
            return -EIO;
        for (u32 k = 0; k < seen_n; k++)
            if (seen[k] == next)
                return -ELOOP;
        if (next == cluster || !cluster_valid(fs, next) || ++steps > max_steps)
            return -ELOOP;
        if (seen_n < ARRAY_SIZE(seen))
            seen[seen_n++] = cluster;
        cluster = next;
    }
    cbuf = kmalloc(cluster_bytes);
    if (!cbuf)
        return -ENOMEM;
    {
        usize off = pos % cluster_bytes;

        while (done < len) {
            usize n = cluster_bytes - off;

            if (n > len - done)
                n = len - done;
            if (read_cluster(fs, cluster, cbuf) != 0) {
                kfree(cbuf);
                return -EIO;
            }
            memcpy((u8 *)buf + done, cbuf + off, n);
            done += n;
            off = 0;
            if (done < len) {
                u32 next;

                if (fat_next_cluster(fs, cluster, &next) != 0) {
                    kfree(cbuf);
                    return -EIO;
                }
                if (fat_is_eoc(fs, next)) {
                    kfree(cbuf);
                    return -EIO;
                }
                for (u32 k = 0; k < seen_n; k++)
                    if (seen[k] == next) {
                        kfree(cbuf);
                        return -ELOOP;
                    }
                if (next == cluster || !cluster_valid(fs, next) ||
                    ++steps > max_steps) {
                    kfree(cbuf);
                    return -ELOOP;
                }
                if (seen_n < ARRAY_SIZE(seen))
                    seen[seen_n++] = cluster;
                cluster = next;
            }
        }
    }
    kfree(cbuf);
    return (int)done;
}

static int fat32_vfs_read(const struct vfs_node *node, void *buf, usize len,
                          usize pos)
{
    struct fat32_fs *fs = fat32_of(node);

    if (!fs)
        return -EINVAL;
    if (node->type == VFS_DIR)
        return -EISDIR;
    return fat32_read_file(fs, node->ino, node->size, buf, len, pos);
}

static int fat32_vfs_statfs(const struct vfs_node *node,
                           struct freax_statfs *out)
{
    struct fat32_fs *fs = fat32_of(node);
    u32 free_clusters = 0;

    if (!fs || !out)
        return -EINVAL;
    for (u32 c = 2; c < fs->cluster_count + 2; c++) {
        u32 next = 0;

        if (fat_next_cluster(fs, c, &next) == 0 && next == 0)
            free_clusters++;
    }
    memset(out, 0, sizeof(*out));
    out->type = 0x4d44u;
    out->bsize = 512;
    out->frsize = 512;
    out->blocks = fs->total_sectors;
    out->bfree = (u64)free_clusters * fs->sectors_per_cluster;
    out->bavail = out->bfree;
    out->namelen = 255;
    out->fsid = fs->mount_id;
    return 0;
}

static const struct vfs_ops fat32_vfs_ops;

static int parse_bpb(struct blkdev *dev, u64 base, struct fat32_fs *fs)
{
    u8 sec[512];
    const u8 *bpb = sec;
    u32 total16;
    u32 total32;
    u32 fat16;
    u32 fat32;
    u32 root_entries;

    memset(fs, 0, sizeof(*fs));
    fs->base_lba = base;
    if (blkdev_read(dev, base, 1, sec) != 0)
        return -EIO;
    if (sec[510] != 0x55 || sec[511] != 0xAA)
        return -EINVAL;
    fs->bytes_per_sector = le16(bpb + 11);
    fs->sectors_per_cluster = bpb[13];
    fs->reserved_sectors = le16(bpb + 14);
    fs->num_fats = bpb[16];
    root_entries = le16(bpb + 17);
    total16 = le16(bpb + 19);
    fat16 = le16(bpb + 22);
    total32 = le32(bpb + 32);
    fat32 = le32(bpb + 36);
    fs->total_sectors = total16 ? total16 : total32;
    fs->fat_size = fat16 ? fat16 : fat32;
    fs->root_entries = root_entries;
    if (fs->bytes_per_sector != 512)
        return -EINVAL;
    if (fs->sectors_per_cluster == 0 ||
        (fs->sectors_per_cluster & (fs->sectors_per_cluster - 1)) != 0 ||
        fs->sectors_per_cluster > 128)
        return -EINVAL;
    if (fs->reserved_sectors < 1 || fs->num_fats < 1 || fs->num_fats > 4)
        return -EINVAL;
    if (fs->fat_size == 0)
        return -EINVAL;
    if (fs->total_sectors <= fs->reserved_sectors + fs->num_fats * fs->fat_size)
        return -EINVAL;
    if ((u64)fs->total_sectors > (u64)dev->sectors)
        return -EINVAL;
    if (root_entries) {
        fs->root_dir_sector = fs->reserved_sectors + fs->num_fats * fs->fat_size;
        fs->root_dir_sectors = (root_entries * 32 + 511) / 512;
        fs->first_data_sector = fs->root_dir_sector + fs->root_dir_sectors;
    } else {
        fs->root_dir_sector = 0;
        fs->root_dir_sectors = 0;
        fs->first_data_sector = fs->reserved_sectors +
                                fs->num_fats * fs->fat_size;
        fs->root_cluster = le32(bpb + 44);
    }
    if (fs->first_data_sector >= fs->total_sectors)
        return -EINVAL;
    fs->cluster_count = (fs->total_sectors - fs->first_data_sector) /
                        fs->sectors_per_cluster;
    if (fs->cluster_count < 1)
        return -EINVAL;
    if (root_entries) {
        fs->fat_bits = fs->cluster_count < 4085 ? 12 : 16;
        if ((u64)fs->fat_size * 512 <
            (((u64)fs->cluster_count + 2) * fs->fat_bits + 7) / 8)
            return -EINVAL;
        fs->root_cluster = 0;
    } else {
        fs->fat_bits = 32;
        if ((u64)fs->fat_size * 512 < ((u64)fs->cluster_count + 2) * 4)
            return -EINVAL;
        if (!cluster_valid(fs, fs->root_cluster) ||
            fs->root_cluster >= fs->cluster_count + 2)
            return -EINVAL;
    }
    memcpy(fs->label, bpb + (fs->fat_bits == 32 ? 71 : 43), 11);
    fs->label[11] = 0;
    for (int i = 10; i >= 0 && fs->label[i] == ' '; i--)
        fs->label[i] = 0;
    fs->dev = dev;
    spin_init(&fs->fat_lock, "fat32-fat");
    return 0;
}

static int fat32_attach_at(struct blkdev *dev, u64 base, const char *mount)
{
    struct fat32_fs *fs = NULL;
    struct vfs_node root;
    u32 slot = FAT32_MAX_FS;

    if (!dev || !mount)
        return -EINVAL;
    for (u32 i = 0; i < FAT32_MAX_FS; i++) {
        if (!fat32_tab[i].used) {
            slot = i;
            break;
        }
    }
    if (slot == FAT32_MAX_FS)
        return -ENOSPC;
    fs = &fat32_tab[slot];
    if (parse_bpb(dev, base, fs) != 0)
        return -EINVAL;
    fs->ops = fat32_vfs_ops;
    fs->mount_id = slot;
    fs->used = true;
    strlcpy(fs->mount, mount, sizeof(fs->mount));
    memset(&root, 0, sizeof(root));
    root.type = VFS_DIR;
    root.ino = fs->root_cluster;
    root.mode = 0555;
    root.priv = fs;
    strlcpy(root.path, mount, sizeof(root.path));
    if (vfs_mount_add(mount, &fs->ops, &root) != 0) {
        fs->used = false;
        return -EBUSY;
    }
    if (slot >= fat32_count)
        fat32_count = slot + 1;
    pr_info("fat32: mounted %s at %s clusters=%u csize=%u label=%s\n",
            dev->name, mount, fs->cluster_count,
            fs->sectors_per_cluster * 512, fs->label[0] ? fs->label : "-");
    return 0;
}

static int fat32_attach(struct blkdev *dev, const char *mount)
{
    return fat32_attach_at(dev, 0, mount);
}

static struct blkdev *blkdev_name(const char *name);

int fat32_mount_dev(const char *name, const char *mount)
{
    struct blkdev *dev = blkdev_name(name);

    if (!name || !mount)
        return -EINVAL;
    if (!dev)
        return -ENODEV;
    return fat32_attach(dev, mount) == 0 ? 0 : -EINVAL;
}

int fat32_umount_dev(struct blkdev *dev)
{
    for (u32 i = 0; i < fat32_count; i++) {
        struct fat32_fs *fs = &fat32_tab[i];

        if (!fs->used || fs->dev != dev)
            continue;
        if (vfs_mount_remove(fs->mount) != 0)
            return -EBUSY;
        pr_info("fat32: unmounted %s %s\n", dev->name, fs->mount);
        fs->used = false;
        return 0;
    }
    return -ENOENT;
}

int fat32_umount(const char *mount)
{
    for (u32 i = 0; i < fat32_count; i++) {
        struct fat32_fs *fs = &fat32_tab[i];

        if (!fs->used || strcmp(fs->mount, mount))
            continue;
        if (vfs_mount_remove(mount) != 0)
            return -EBUSY;
        fs->used = false;
        return 0;
    }
    return -ENOENT;
}

static struct blkdev *blkdev_name(const char *name)
{
    for (struct blkdev *dev = blkdev_first(); dev; dev = blkdev_next(dev))
        if (!strcmp(dev->name, name))
            return dev;
    return NULL;
}

static u32 fat32_partition_bases(struct blkdev *dev, u64 *bases, u32 max)
{
    u8 sec[512];
    u32 found = 0;

    if (blkdev_read(dev, 0, 1, sec) == 0 && sec[510] == 0x55 && sec[511] == 0xAA) {
        for (u32 i = 0; i < 4 && found < max; i++) {
            const u8 *ent = sec + 446 + i * 16;
            u8 type = ent[4];
            u32 start = le32(ent + 8);

            if (!type || !start)
                continue;
            bases[found++] = start;
        }
    }
    if (blkdev_read(dev, 1, 1, sec) != 0 || memcmp(sec, "EFI PART", 8) != 0)
        return found;
    u64 table = le64(sec + 72);
    u32 entries = le32(sec + 80);
    u32 size = le32(sec + 84);

    if (!table || size < 128 || size > 512)
        return found;
    if (entries > 32)
        entries = 32;
    for (u32 i = 0; i < entries && found < max; i++) {
        u32 sector = (u32)(table + (i * size) / 512);
        u32 offset = (i * size) % 512;
        u64 first;

        if (blkdev_read(dev, sector, 1, sec) != 0)
            break;
        first = le64(sec + offset + 32);
        if (first)
            bases[found++] = first;
    }
    return found;
}

int fat32_mount_scan(void)
{
    u32 mounted = 0;
    char path[16];

    for (u32 i = 0; i < 8; i++) {
        char name[8];
        struct blkdev *dev;
        u64 bases[8];
        u32 nbases;
        int attached = 0;

        snprintf(name, sizeof(name), "ata%u", i);
        dev = blkdev_name(name);
        if (!dev)
            continue;
        nbases = fat32_partition_bases(dev, bases, 8);
        if (mounted == 0)
            strlcpy(path, "/fat", sizeof(path));
        else
            snprintf(path, sizeof(path), "/fat%u", mounted + 1);
        if (fat32_attach(dev, path) == 0) {
            attached = 1;
        } else {
            for (u32 b = 0; b < nbases; b++) {
                if (fat32_attach_at(dev, bases[b], path) == 0) {
                    attached = 1;
                    break;
                }
            }
        }
        if (attached)
            mounted++;
    }
    for (struct blkdev *dev = blkdev_first(); dev; dev = blkdev_next(dev)) {
        const char *name = dev->name;
        u64 bases[8];
        u32 nbases;
        int attached = 0;

        if (strncmp(name, "sd", 2) && strncmp(name, "usb", 3) &&
            strncmp(name, "nvme", 4))
            continue;
        nbases = fat32_partition_bases(dev, bases, 8);
        if (mounted == 0)
            strlcpy(path, "/fat", sizeof(path));
        else
            snprintf(path, sizeof(path), "/fat%u", mounted + 1);
        if (fat32_attach(dev, path) == 0) {
            attached = 1;
        } else {
            for (u32 b = 0; b < nbases; b++)
                if (fat32_attach_at(dev, bases[b], path) == 0) {
                    attached = 1;
                    break;
                }
        }
        if (attached)
            mounted++;
    }
    return mounted ? 0 : -1;
}
static const struct vfs_ops fat32_vfs_ops = {
    .lookup = fat32_lookup,
    .readdir = fat32_readdir,
    .read = fat32_vfs_read,
    .statfs = fat32_vfs_statfs,
    .name = "fat32",
};
