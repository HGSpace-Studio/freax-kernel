#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/mm.h>
#include <freax/blkdev.h>
#include <freax/vfs.h>
#include <freax/errno.h>
#include <freax/fs.h>

#define EXFAT_MAX_FS 4
#define EXFAT_NAME_MAX 255
#define EXFAT_DIR_MAX_SCAN 16384

#define EXFAT_EOC_MIN 0xFFFFFFF8u
#define EXFAT_BAD    0xFFFFFFF7u

struct exfat_super {
    u8 jump[3];
    char oem[8];
    u8 must_be_zero[53];
    u64 partition_offset;
    u64 volume_length;
    u32 fat_offset;
    u32 fat_length;
    u32 cluster_heap_offset;
    u32 cluster_count;
    u32 root_cluster;
    u32 volume_serial;
    u16 revision;
    u16 flags;
    u8 bytes_per_sector_shift;
    u8 sectors_per_cluster_shift;
    u8 num_fats;
    u8 drive_select;
    u8 percent_in_use;
    u8 reserved[7];
    u8 boot_code[390];
    u16 signature;
} __packed;

_Static_assert(sizeof(struct exfat_super) == 512, "exfat superblock must be 512 bytes");

struct exfat_fs {
    struct exfat_super sb;
    u32 bps;
    u32 spc_bytes;
    u32 id;
    struct blkdev *dev;
    u64 base_lba;
    bool used;
    u32 bitmap_cluster;
    u64 bitmap_size;
    u8 *bitmap;
    char mount[FS_PATH_MAX];
    struct vfs_ops ops;
};

struct exfat_file {
    char name[EXFAT_NAME_MAX + 1];
    u32 cluster;
    u64 size;
    bool is_dir;
    bool no_fat;
};

static struct exfat_fs exfat_tab[EXFAT_MAX_FS];
static u32 exfat_count;

static struct exfat_fs *exfat_of(const struct vfs_node *node)
{
    return node ? (struct exfat_fs *)node->priv : NULL;
}

static u16 le16p(const u8 *p)
{
    return (u16)(p[0] | ((u16)p[1] << 8));
}

static u32 le32p(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) |
           ((u32)p[3] << 24);
}

static u64 le64p(const u8 *p)
{
    return (u64)le32p(p) | ((u64)le32p(p + 4) << 32);
}

static bool cluster_ok(struct exfat_fs *fs, u32 cluster)
{
    return cluster >= 2 && cluster < fs->sb.cluster_count + 2;
}

static u64 cluster_lba(struct exfat_fs *fs, u32 cluster)
{
    return fs->sb.cluster_heap_offset +
           (u64)(cluster - 2) * (fs->spc_bytes / fs->bps);
}

static int read_cluster(struct exfat_fs *fs, u32 cluster, void *buf)
{
    u32 sectors = fs->spc_bytes / fs->bps;

    if (!cluster_ok(fs, cluster))
        return -EIO;
    if (blkdev_read(fs->dev, fs->base_lba + cluster_lba(fs, cluster),
                    sectors, buf) != 0)
        return -EIO;
    return 0;
}

static int fat_next(struct exfat_fs *fs, u32 cluster, u32 *next)
{
    u8 sec[512];
    u32 sector;
    u32 off;

    if (!cluster_ok(fs, cluster))
        return -EIO;
    sector = fs->sb.fat_offset + (cluster * 4) / fs->bps;
    off = (cluster * 4) % fs->bps;
    if (blkdev_read(fs->dev, fs->base_lba + sector, 1, sec) != 0)
        return -EIO;
    *next = le32p(sec + off);
    return 0;
}

static bool chain_end(u32 v)
{
    return v >= EXFAT_EOC_MIN;
}

static int dir_entry_at(struct exfat_fs *fs, u32 start, bool no_fat,
                        u32 index, u8 *entry)
{
    u32 per = fs->spc_bytes / 32;
    u32 cluster = start;
    u32 steps = 0;
    u8 *buf;

    if (!cluster_ok(fs, start))
        return -EIO;
    while (index >= per) {
        u32 next;

        if (no_fat) {
            next = cluster + 1;
        } else if (fat_next(fs, cluster, &next) != 0) {
            return -ENOENT;
        }
        if (chain_end(next) || !cluster_ok(fs, next) ||
            ++steps > fs->sb.cluster_count)
            return -ENOENT;
        cluster = next;
        index -= per;
    }
    buf = kmalloc(fs->spc_bytes);
    if (!buf)
        return -ENOMEM;
    if (read_cluster(fs, cluster, buf) != 0) {
        kfree(buf);
        return -EIO;
    }
    memcpy(entry, buf + index * 32, 32);
    kfree(buf);
    return 0;
}

static int utf16_to_utf8(const u8 *src, u32 chars, char *out, usize cap)
{
    usize used = 0;

    for (u32 i = 0; i < chars; i++) {
        u32 cp = le16p(src + i * 2);
        u8 tmp[4];
        usize n = 0;

        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < chars) {
            u32 lo = le16p(src + (i + 1) * 2);

            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                i++;
            }
        }
        if (cp < 0x80) {
            tmp[n++] = (u8)cp;
        } else if (cp < 0x800) {
            tmp[n++] = (u8)(0xC0 | (cp >> 6));
            tmp[n++] = (u8)(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            tmp[n++] = (u8)(0xE0 | (cp >> 12));
            tmp[n++] = (u8)(0x80 | ((cp >> 6) & 0x3F));
            tmp[n++] = (u8)(0x80 | (cp & 0x3F));
        } else {
            tmp[n++] = (u8)(0xF0 | (cp >> 18));
            tmp[n++] = (u8)(0x80 | ((cp >> 12) & 0x3F));
            tmp[n++] = (u8)(0x80 | ((cp >> 6) & 0x3F));
            tmp[n++] = (u8)(0x80 | (cp & 0x3F));
        }
        if (used + n >= cap)
            break;
        memcpy(out + used, tmp, n);
        used += n;
    }
    out[used] = 0;
    return (int)used;
}

static int parse_file(struct exfat_fs *fs, u32 dir, bool dir_no_fat, u32 index,
                      const u8 *primary, struct exfat_file *out)
{
    u8 second[32];
    u32 seconds = primary[1];
    u32 nlen;
    u32 name_entries;
    u8 namebuf[EXFAT_NAME_MAX * 2 + 2];
    usize name_used = 0;

    if (seconds < 2 || seconds > 18)
        return -EINVAL;
    if (dir_entry_at(fs, dir, dir_no_fat, index + 1, second) != 0 ||
        (second[0] & 0x7F) != 0x40)
        return -EINVAL;
    nlen = second[3];
    if (nlen > EXFAT_NAME_MAX)
        return -ENAMETOOLONG;
    name_entries = (nlen + 14) / 15;
    if (name_entries > seconds - 1)
        return -EINVAL;
    for (u32 i = 0; i < name_entries; i++) {
        u8 ne[32];
        u32 chars = nlen - i * 15;
        u32 bytes;

        if (dir_entry_at(fs, dir, dir_no_fat, index + 2 + i, ne) != 0 ||
            (ne[0] & 0x7F) != 0x41)
            return -EINVAL;
        if (chars > 15)
            chars = 15;
        bytes = chars * 2;
        if (name_used + bytes > sizeof(namebuf))
            bytes = sizeof(namebuf) - name_used;
        memcpy(namebuf + name_used, ne + 2, bytes);
        name_used += bytes;
    }
    utf16_to_utf8(namebuf, nlen, out->name, sizeof(out->name));
    out->cluster = le32p(second + 20);
    out->size = le64p(second + 24);
    out->is_dir = (le16p(primary + 4) & 0x10) != 0;
    out->no_fat = (second[1] & 0x02) != 0;
    return 0;
}

static int scan_dir(struct exfat_fs *fs, u32 dir, bool no_fat, u32 index,
                    struct exfat_file *out)
{
    u32 cursor = 0;
    u32 seen = 0;

    while (cursor < EXFAT_DIR_MAX_SCAN) {
        u8 entry[32];
        u8 type;

        if (dir_entry_at(fs, dir, no_fat, cursor, entry) != 0)
            return -ENOENT;
        type = entry[0];
        if (type == 0)
            return -ENOENT;
        if (type == 0x85) {
            struct exfat_file f;

            if (parse_file(fs, dir, no_fat, cursor, entry, &f) == 0) {
                if (seen == index) {
                    *out = f;
                    return 0;
                }
                seen++;
            }
            cursor += entry[1] + 1;
            continue;
        }
        cursor++;
    }
    return -ENOENT;
}

static int ci_eq(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = *a++;
        char cb = *b++;

        if (ca >= 'A' && ca <= 'Z')
            ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z')
            cb = (char)(cb - 'A' + 'a');
        if (ca != cb)
            return 0;
    }
    return *a == 0 && *b == 0;
}

static int exfat_lookup(const struct vfs_node *dir, const char *name,
                        struct vfs_node *out)
{
    struct exfat_fs *fs = exfat_of(dir);
    struct exfat_file f;
    u32 index = 0;

    if (!fs || !name || !*name || !out)
        return -EINVAL;
    while (scan_dir(fs, dir->ino, (dir->flags & VFS_NODE_NOFAT) != 0,
                    index, &f) == 0) {
        if (ci_eq(f.name, name)) {
            memset(out, 0, sizeof(*out));
            out->priv = fs;
            out->ino = f.cluster;
            out->type = f.is_dir ? VFS_DIR : VFS_FILE;
            out->size = f.is_dir ? 0 : f.size;
            out->mode = f.is_dir ? 0755 : 0644;
            out->flags = f.no_fat ? VFS_NODE_NOFAT : 0;
            if (strlen(dir->path) + 1 + strlen(name) >= FS_PATH_MAX)
                return -ENAMETOOLONG;
            snprintf(out->path, sizeof(out->path), "%s/%s",
                     strcmp(dir->path, "/") == 0 ? "" : dir->path, name);
            return 0;
        }
        index++;
    }
    return -ENOENT;
}

static int exfat_readdir(const struct vfs_node *dir, u32 index, char *name,
                         u32 *type, struct vfs_node *out)
{
    struct exfat_fs *fs = exfat_of(dir);
    struct exfat_file f;

    (void)out;
    if (!fs || !name)
        return -EINVAL;
    if (scan_dir(fs, dir->ino, (dir->flags & VFS_NODE_NOFAT) != 0,
                 index, &f) != 0)
        return -ENOENT;
    strlcpy(name, f.name, FS_NAME_MAX);
    if (type)
        *type = f.is_dir ? FS_TYPE_DIR : FS_TYPE_FILE;
    return 0;
}

static int exfat_read_file(struct exfat_fs *fs, u32 start, bool no_fat, u64 size,
                           void *buf, usize len, usize pos)
{
    u32 cluster = start;
    u32 skip;
    u32 steps = 0;
    usize done = 0;
    u8 *tmp;

    if (!fs || !buf)
        return -EINVAL;
    if (pos >= size)
        return 0;
    if (len > size - pos)
        len = (usize)(size - pos);
    if (!cluster_ok(fs, cluster))
        return -EIO;
    skip = (u32)(pos / fs->spc_bytes);
    for (u32 i = 0; i < skip; i++) {
        u32 next;

        if (no_fat) {
            next = cluster + 1;
        } else if (fat_next(fs, cluster, &next) != 0) {
            return -EIO;
        }
        if (chain_end(next) || !cluster_ok(fs, next) ||
            ++steps > fs->sb.cluster_count)
            return -EIO;
        cluster = next;
    }
    tmp = kmalloc(fs->spc_bytes);
    if (!tmp)
        return -ENOMEM;
    {
        usize off = pos % fs->spc_bytes;

        while (done < len) {
            usize n = fs->spc_bytes - off;

            if (n > len - done)
                n = len - done;
            if (read_cluster(fs, cluster, tmp) != 0) {
                kfree(tmp);
                return -EIO;
            }
            memcpy((u8 *)buf + done, tmp + off, n);
            done += n;
            off = 0;
            if (done < len) {
                u32 next;

                if (no_fat) {
                    next = cluster + 1;
                } else if (fat_next(fs, cluster, &next) != 0) {
                    kfree(tmp);
                    return -EIO;
                }
                if (chain_end(next) || !cluster_ok(fs, next) ||
                    ++steps > fs->sb.cluster_count) {
                    kfree(tmp);
                    return -EIO;
                }
                cluster = next;
            }
        }
    }
    kfree(tmp);
    return (int)done;
}

static int exfat_vfs_read(const struct vfs_node *node, void *buf, usize len,
                          usize pos)
{
    struct exfat_fs *fs = exfat_of(node);

    if (!fs)
        return -EINVAL;
    if (node->type == VFS_DIR)
        return -EISDIR;
    return exfat_read_file(fs, node->ino,
                           (node->flags & VFS_NODE_NOFAT) != 0,
                           node->size, buf, len, pos);
}

static int write_cluster(struct exfat_fs *fs, u32 cluster, const void *buf)
{
    u32 sectors = fs->spc_bytes / fs->bps;

    if (!cluster_ok(fs, cluster))
        return -EIO;
    if (blkdev_write(fs->dev, fs->base_lba + cluster_lba(fs, cluster),
                     sectors, buf) != 0)
        return -EIO;
    return 0;
}

static int fat_set(struct exfat_fs *fs, u32 cluster, u32 value)
{
    u8 sec[512];
    u32 sector;
    u32 off;

    if (!cluster_ok(fs, cluster))
        return -EIO;
    sector = fs->sb.fat_offset + (cluster * 4) / fs->bps;
    off = (cluster * 4) % fs->bps;
    if (off + 4 > sizeof(sec))
        return -EIO;
    if (blkdev_read(fs->dev, fs->base_lba + sector, 1, sec) != 0)
        return -EIO;
    sec[off] = (u8)value;
    sec[off + 1] = (u8)(value >> 8);
    sec[off + 2] = (u8)(value >> 16);
    sec[off + 3] = (u8)(value >> 24);
    if (blkdev_write(fs->dev, fs->base_lba + sector, 1, sec) != 0)
        return -EIO;
    return 0;
}

static int bitmap_load(struct exfat_fs *fs)
{
    u32 cursor = 0;

    if (fs->bitmap)
        return 0;
    while (cursor < 128) {
        u8 entry[32];
        u8 type;

        if (dir_entry_at(fs, fs->sb.root_cluster, false, cursor, entry) != 0)
            return -EIO;
        type = entry[0];
        if (type == 0)
            break;
        if (type == 0x81) {
            fs->bitmap_cluster = le32p(entry + 20);
            fs->bitmap_size = le64p(entry + 24);
            if (!fs->bitmap_cluster || !fs->bitmap_size)
                return -EIO;
            {
                u64 bytes = (fs->bitmap_size + fs->spc_bytes - 1) /
                            fs->spc_bytes * fs->spc_bytes;

                fs->bitmap = kmalloc((usize)bytes);
                if (!fs->bitmap)
                    return -ENOMEM;
                for (u64 off = 0; off < bytes; off += fs->spc_bytes) {
                    if (read_cluster(fs,
                                     fs->bitmap_cluster +
                                         (u32)(off / fs->spc_bytes),
                                     fs->bitmap + off) != 0)
                        return -EIO;
                }
            }
            return 0;
        }
        cursor += type == 0x85 ? entry[1] + 1 : 1;
    }
    return -ENOENT;
}

static bool bitmap_get(struct exfat_fs *fs, u32 cluster)
{
    u32 idx = cluster - 2;
    u32 byte = idx / 8;

    if (bitmap_load(fs) != 0)
        return true;
    if (byte >= fs->bitmap_size)
        return true;
    return (fs->bitmap[byte] & (1u << (idx % 8))) != 0;
}

static int bitmap_set(struct exfat_fs *fs, u32 cluster, bool used)
{
    u32 idx = cluster - 2;
    u32 byte = idx / 8;
    u32 c;
    u32 off;

    if (bitmap_load(fs) != 0)
        return -EROFS;
    if (byte >= fs->bitmap_size)
        return -EIO;
    if (used)
        fs->bitmap[byte] |= (u8)(1u << (idx % 8));
    else
        fs->bitmap[byte] &= (u8)~(1u << (idx % 8));
    c = fs->bitmap_cluster + byte / fs->spc_bytes;
    off = (byte / fs->spc_bytes) * fs->spc_bytes;
    return write_cluster(fs, c, fs->bitmap + off);
}

static int alloc_cluster(struct exfat_fs *fs, u32 *out)
{
    u8 *zero;

    if (bitmap_load(fs) != 0)
        return -EROFS;
    for (u32 c = 2; c < fs->sb.cluster_count + 2; c++) {
        if (bitmap_get(fs, c))
            continue;
        if (bitmap_set(fs, c, true) != 0)
            return -EIO;
        if (fat_set(fs, c, 0xFFFFFFFFu) != 0)
            return -EIO;
        zero = kmalloc(fs->spc_bytes);
        if (!zero)
            return -ENOMEM;
        memset(zero, 0, fs->spc_bytes);
        if (write_cluster(fs, c, zero) != 0) {
            kfree(zero);
            return -EIO;
        }
        kfree(zero);
        *out = c;
        return 0;
    }
    return -ENOSPC;
}

static void free_chain(struct exfat_fs *fs, u32 first, bool no_fat, u64 size)
{
    u32 cluster = first;
    u32 count = (u32)((size + fs->spc_bytes - 1) / fs->spc_bytes);
    u32 steps = 0;

    while (cluster_ok(fs, cluster) && steps++ < fs->sb.cluster_count) {
        u32 next = 0;

        if (no_fat) {
            next = cluster + 1;
        } else if (fat_next(fs, cluster, &next) != 0) {
            next = 0xFFFFFFFFu;
        }
        bitmap_set(fs, cluster, false);
        fat_set(fs, cluster, 0);
        if (no_fat && --count == 0)
            break;
        if (chain_end(next) || !cluster_ok(fs, next))
            break;
        cluster = next;
    }
}

static int dir_slot_location(struct exfat_fs *fs, u32 start, bool no_fat,
                             u32 index, u32 *cluster_out, u32 *off_out)
{
    u32 per = fs->spc_bytes / 32;
    u32 cluster = start;
    u32 steps = 0;

    while (index >= per) {
        u32 next;

        if (no_fat)
            next = cluster + 1;
        else if (fat_next(fs, cluster, &next) != 0)
            return -ENOENT;
        if (chain_end(next) || !cluster_ok(fs, next) ||
            ++steps > fs->sb.cluster_count)
            return -ENOENT;
        cluster = next;
        index -= per;
    }
    *cluster_out = cluster;
    *off_out = index * 32;
    return 0;
}

static int write_dir_entry(struct exfat_fs *fs, u32 dir, bool no_fat,
                           u32 index, const u8 *entry)
{
    u32 cluster;
    u32 off;
    u8 *buf;
    int ret;

    if (dir_slot_location(fs, dir, no_fat, index, &cluster, &off) != 0)
        return -EIO;
    buf = kmalloc(fs->spc_bytes);
    if (!buf)
        return -ENOMEM;
    ret = read_cluster(fs, cluster, buf);
    if (ret == 0) {
        memcpy(buf + off, entry, 32);
        ret = write_cluster(fs, cluster, buf);
    }
    kfree(buf);
    return ret;
}

static int find_entry(struct exfat_fs *fs, u32 dir, bool no_fat,
                      const char *name, struct exfat_file *out, u32 *index_out,
                      u8 *primary_out)
{
    u32 cursor = 0;
    u32 steps = 0;

    while (cursor < EXFAT_DIR_MAX_SCAN) {
        u8 entry[32];
        u8 type;

        if (dir_entry_at(fs, dir, no_fat, cursor, entry) != 0)
            return -ENOENT;
        type = entry[0];
        if (type == 0)
            return -ENOENT;
        if (type == 0x85) {
            struct exfat_file f;

            if (parse_file(fs, dir, no_fat, cursor, entry, &f) == 0 &&
                ci_eq(f.name, name)) {
                *out = f;
                *index_out = cursor;
                if (primary_out)
                    memcpy(primary_out, entry, 32);
                return 0;
            }
            cursor += entry[1] + 1;
            continue;
        }
        cursor++;
        if (++steps > EXFAT_DIR_MAX_SCAN)
            break;
    }
    return -ENOENT;
}

static int update_stream(struct exfat_fs *fs, u32 dir, bool no_fat, u32 index,
                         u32 first, u64 size)
{
    u8 entry[32];

    if (dir_entry_at(fs, dir, no_fat, index + 1, entry) != 0)
        return -EIO;
    if (no_fat)
        entry[1] |= 0x02;
    else
        entry[1] &= (u8)~0x02;
    entry[8] = (u8)size;
    entry[9] = (u8)(size >> 8);
    entry[10] = (u8)(size >> 16);
    entry[11] = (u8)(size >> 24);
    entry[12] = (u8)(size >> 32);
    entry[13] = (u8)(size >> 40);
    entry[14] = (u8)(size >> 48);
    entry[15] = (u8)(size >> 56);
    entry[20] = (u8)first;
    entry[21] = (u8)(first >> 8);
    entry[22] = (u8)(first >> 16);
    entry[23] = (u8)(first >> 24);
    entry[24] = (u8)size;
    entry[25] = (u8)(size >> 8);
    entry[26] = (u8)(size >> 16);
    entry[27] = (u8)(size >> 24);
    entry[28] = (u8)(size >> 32);
    entry[29] = (u8)(size >> 40);
    entry[30] = (u8)(size >> 48);
    entry[31] = (u8)(size >> 56);
    if (write_dir_entry(fs, dir, no_fat, index + 1, entry) != 0)
        return -EIO;
    {
        u8 primary[32];
        u16 sum = 0;
        u32 seconds;

        if (dir_entry_at(fs, dir, no_fat, index, primary) != 0)
            return -EIO;
        seconds = primary[1];
        for (u32 e = 0; e <= seconds; e++) {
            u8 ent[32];

            if (dir_entry_at(fs, dir, no_fat, index + e, ent) != 0)
                return -EIO;
            for (u32 i = 0; i < 32; i++) {
                if (e == 0 && (i == 2 || i == 3))
                    continue;
                sum = (u16)(((sum << 15) | (sum >> 1)) + ent[i]);
            }
        }
        primary[2] = (u8)sum;
        primary[3] = (u8)(sum >> 8);
        return write_dir_entry(fs, dir, no_fat, index, primary);
    }
}

static int chain_last(struct exfat_fs *fs, u32 first, u32 count, u32 *last)
{
    u32 cluster = first;

    for (u32 i = 1; i < count; i++) {
        u32 next;

        if (fat_next(fs, cluster, &next) != 0)
            return -EIO;
        if (chain_end(next) || !cluster_ok(fs, next))
            return -EIO;
        cluster = next;
    }
    *last = cluster;
    return 0;
}

static int ensure_chain(struct exfat_fs *fs, u32 *first, bool *no_fat,
                        u64 *size, u64 needed)
{
    u32 count = (u32)((*size + fs->spc_bytes - 1) / fs->spc_bytes);
    u32 want = (u32)((needed + fs->spc_bytes - 1) / fs->spc_bytes);
    u32 cluster;
    u32 add;

    if (*first && count == 0)
        count = 1;
    if (want <= count)
        return 0;
    if (!*first) {
        if (alloc_cluster(fs, first) != 0)
            return -ENOSPC;
        *no_fat = false;
        count = 1;
    } else if (*no_fat) {
        /* Convert the contiguous no-FAT chain to explicit FAT links. */
        for (u32 i = 0; i < count; i++) {
            u32 v = (i + 1 < count) ? *first + i + 1 : 0xFFFFFFFFu;

            if (fat_set(fs, *first + i, v) != 0)
                return -EIO;
        }
        *no_fat = false;
    }
    if (chain_last(fs, *first, count, &cluster) != 0)
        return -EIO;
    add = want - count;
    while (add--) {
        u32 fresh;

        if (alloc_cluster(fs, &fresh) != 0)
            return -ENOSPC;
        if (fat_set(fs, cluster, fresh) != 0)
            return -EIO;
        cluster = fresh;
    }
    return 0;
}

static int utf8_to_utf16(const char *name, u16 *out, u32 cap)
{
    u32 used = 0;

    while (*name) {
        u32 cp;
        u8 b = (u8)*name++;

        if (b < 0x80) {
            cp = b;
        } else if ((b & 0xE0) == 0xC0 && *name) {
            cp = ((b & 0x1F) << 6) | ((u8)*name++ & 0x3F);
        } else if ((b & 0xF0) == 0xE0 && name[0] && name[1]) {
            cp = ((b & 0x0F) << 12) | (((u8)name[0] & 0x3F) << 6) |
                 ((u8)name[1] & 0x3F);
            name += 2;
        } else if ((b & 0xF8) == 0xF0 && name[0] && name[1] && name[2]) {
            cp = ((b & 0x07) << 18) | (((u8)name[0] & 0x3F) << 12) |
                 (((u8)name[1] & 0x3F) << 6) | ((u8)name[2] & 0x3F);
            name += 3;
        } else {
            cp = '?';
        }
        if (cp >= 0x10000) {
            if (used + 2 > cap)
                break;
            cp -= 0x10000;
            out[used++] = (u16)(0xD800 + (cp >> 10));
            out[used++] = (u16)(0xDC00 + (cp & 0x3FF));
        } else {
            if (used + 1 > cap)
                break;
            out[used++] = (u16)cp;
        }
    }
    return (int)used;
}

static u16 checksum_add(u16 sum, u8 byte)
{
    return (u16)(((sum << 15) | (sum >> 1)) + byte);
}

static void entry_set_checksum(u8 *primary, const u8 *stream,
                               const u16 *name, u32 chars, u32 name_entries)
{
    u16 sum = 0;

    for (u32 i = 0; i < 32; i++) {
        if (i == 2 || i == 3)
            continue;
        sum = checksum_add(sum, primary[i]);
    }
    for (u32 i = 0; i < 32; i++)
        sum = checksum_add(sum, stream[i]);
    for (u32 e = 0; e < name_entries; e++) {
        u32 n = chars - e * 15;

        if (n > 15)
            n = 15;
        sum = checksum_add(sum, 0xC1);
        sum = checksum_add(sum, 0);
        for (u32 j = 0; j < 30; j++) {
            u8 b = 0;

            if (j < n * 2)
                b = (u8)((j & 1) ? (name[e * 15 + j / 2] >> 8) :
                                   name[e * 15 + j / 2]);
            sum = checksum_add(sum, b);
        }
    }
    primary[2] = (u8)sum;
    primary[3] = (u8)(sum >> 8);
}

static u16 exfat_name_hash(const u16 *name, u32 chars)
{
    u16 hash = 0;

    for (u32 i = 0; i < chars; i++) {
        u16 c = name[i];

        if (c >= 'a' && c <= 'z')
            c = (u16)(c - 'a' + 'A');
        hash = (u16)(((hash << 15) | (hash >> 1)) + (c & 0xff));
        hash = (u16)(((hash << 15) | (hash >> 1)) + (c >> 8));
    }
    return hash;
}

static int create_entry_set(struct exfat_fs *fs, u32 dir, bool no_fat,
                            const char *name, u16 attr, u32 first, u64 size,
                            struct exfat_file *out)
{
    u16 namebuf[EXFAT_NAME_MAX];
    u32 chars = (u32)utf8_to_utf16(name, namebuf, EXFAT_NAME_MAX);
    u32 name_entries = (chars + 14) / 15;
    u32 need = 2 + name_entries;
    u32 cursor = 0;
    u32 per = fs->spc_bytes / 32;
    u32 slot = 0;
    u8 primary[32];
    u8 stream[32];
    u8 ne[32];

    if (!chars || name_entries > 17)
        return -ENAMETOOLONG;
    /* Find the first free run at the end of the directory. */
    for (;;) {
        u8 entry[32];

        if (dir_entry_at(fs, dir, no_fat, cursor, entry) != 0)
            return -ENOSPC;
        if (entry[0] == 0) {
            slot = cursor;
            break;
        }
        cursor += entry[0] == 0x85 ? entry[1] + 1 : 1;
    }
    if ((slot % per) + need > per) {
        u32 cluster = 0;
        u32 last;

        if (alloc_cluster(fs, &cluster) != 0)
            return -ENOSPC;
        if (chain_last(fs, dir, slot / per + 1, &last) != 0)
            return -EIO;
        if (fat_set(fs, last, cluster) != 0)
            return -EIO;
        slot = (slot / per + 1) * per;
    }
    memset(primary, 0, sizeof(primary));
    primary[0] = 0x85;
    primary[1] = (u8)(1 + name_entries);
    primary[4] = (u8)attr;
    primary[5] = (u8)(attr >> 8);
    memset(stream, 0, sizeof(stream));
    stream[0] = 0xC0;
    stream[1] = 0;          /* FAT chain */
    stream[3] = (u8)chars;
    {
        u16 hash = exfat_name_hash(namebuf, chars);

        stream[4] = (u8)hash;
        stream[5] = (u8)(hash >> 8);
    }
    stream[20] = (u8)first;
    stream[21] = (u8)(first >> 8);
    stream[22] = (u8)(first >> 16);
    stream[23] = (u8)(first >> 24);
    stream[24] = (u8)size;
    stream[25] = (u8)(size >> 8);
    stream[26] = (u8)(size >> 16);
    stream[27] = (u8)(size >> 24);
    stream[28] = (u8)(size >> 32);
    stream[29] = (u8)(size >> 40);
    stream[30] = (u8)(size >> 48);
    stream[31] = (u8)(size >> 56);
    entry_set_checksum(primary, stream, namebuf, chars, name_entries);
    if (write_dir_entry(fs, dir, no_fat, slot, primary) != 0 ||
        write_dir_entry(fs, dir, no_fat, slot + 1, stream) != 0)
        return -EIO;
    for (u32 i = 0; i < name_entries; i++) {
        u32 n = chars - i * 15;

        if (n > 15)
            n = 15;
        memset(ne, 0, sizeof(ne));
        ne[0] = 0xC1;
        for (u32 j = 0; j < n; j++) {
            ne[2 + j * 2] = (u8)namebuf[i * 15 + j];
            ne[3 + j * 2] = (u8)(namebuf[i * 15 + j] >> 8);
        }
        if (write_dir_entry(fs, dir, no_fat, slot + 2 + i, ne) != 0)
            return -EIO;
    }
    if (out) {
        memset(out, 0, sizeof(*out));
        strlcpy(out->name, name, sizeof(out->name));
        out->cluster = first;
        out->size = 0;
        out->is_dir = (attr & 0x10) != 0;
        out->no_fat = false;
    }
    return 0;
}

static int resolve_entry(struct exfat_fs *fs, const char *path,
                         u32 *dir_out, bool *no_fat_out, u32 *index_out,
                         struct exfat_file *file_out, u8 *primary_out)
{
    const char *rel = path;
    char name[EXFAT_NAME_MAX + 1];
    u32 dir = fs->sb.root_cluster;
    bool no_fat = false;

    if (strncmp(rel, fs->mount, strlen(fs->mount)) != 0)
        return -EINVAL;
    rel += strlen(fs->mount);
    while (*rel == '/')
        rel++;
    if (!*rel)
        return -EISDIR;
    for (;;) {
        usize n = 0;

        while (rel[n] && rel[n] != '/')
            n++;
        if (!n || n >= sizeof(name))
            return -ENOENT;
        memcpy(name, rel, n);
        name[n] = 0;
        if (find_entry(fs, dir, no_fat, name, file_out, index_out,
                       primary_out) != 0)
            return -ENOENT;
        rel += n;
        if (!*rel || *rel != '/') {
            *dir_out = dir;
            *no_fat_out = no_fat;
            return 0;
        }
        while (*rel == '/')
            rel++;
        if (!file_out->is_dir)
            return -ENOTDIR;
        dir = file_out->cluster;
        no_fat = file_out->no_fat;
    }
}

static int exfat_write_file(struct exfat_fs *fs, const struct vfs_node *node,
                            const void *buf, usize len, usize pos)
{
    u32 dir = 0;
    u32 index = 0;
    bool no_fat = false;
    struct exfat_file f;
    u8 primary[32];
    u32 first;
    u64 size;
    u64 total;
    u32 cluster;
    usize done = 0;
    u8 *tmp;
    u32 steps = 0;

    if (!len)
        return 0;
    if (resolve_entry(fs, node->path, &dir, &no_fat, &index, &f,
                      primary) != 0)
        return -ENOENT;
    if (f.is_dir)
        return -EISDIR;
    first = f.cluster;
    size = f.size;
    total = pos + len;
    if (total > size)
        size = total;
    if (ensure_chain(fs, &first, &no_fat, &f.size, size) != 0)
        return -ENOSPC;
    if (no_fat)
        cluster = first + (u32)(pos / fs->spc_bytes);
    else if (chain_last(fs, first, (u32)(pos / fs->spc_bytes) + 1,
                        &cluster) != 0)
        return -EIO;
    tmp = kmalloc(fs->spc_bytes);
    if (!tmp)
        return -ENOMEM;
    {
        usize off = pos % fs->spc_bytes;

        while (done < len) {
            usize n = fs->spc_bytes - off;

            if (n > len - done)
                n = len - done;
            if (off == 0 && n == fs->spc_bytes) {
                memcpy(tmp, (const u8 *)buf + done, n);
            } else {
                if (read_cluster(fs, cluster, tmp) != 0) {
                    kfree(tmp);
                    return -EIO;
                }
                memcpy(tmp + off, (const u8 *)buf + done, n);
            }
            if (write_cluster(fs, cluster, tmp) != 0) {
                kfree(tmp);
                return -EIO;
            }
            done += n;
            off = 0;
            if (done < len) {
                u32 next;

                if (no_fat) {
                    next = cluster + 1;
                } else if (fat_next(fs, cluster, &next) != 0) {
                    kfree(tmp);
                    return -EIO;
                }
                if (!no_fat &&
                    (chain_end(next) || !cluster_ok(fs, next) ||
                     ++steps > fs->sb.cluster_count)) {
                    kfree(tmp);
                    return -EIO;
                }
                cluster = next;
            }
        }
    }
    kfree(tmp);
    if (update_stream(fs, dir, no_fat, index, first, size) != 0)
        return -EIO;
    return (int)len;
}

static int exfat_vfs_write(const struct vfs_node *node, const void *buf,
                           usize len, usize pos)
{
    struct exfat_fs *fs = exfat_of(node);

    if (!fs)
        return -EINVAL;
    return exfat_write_file(fs, node, buf, len, pos);
}

static int exfat_vfs_truncate(const struct vfs_node *node, usize size)
{
    struct exfat_fs *fs = exfat_of(node);
    u32 dir = 0;
    u32 index = 0;
    bool no_fat = false;
    struct exfat_file f;
    u8 primary[32];
    u32 first;
    u64 old;

    if (!fs)
        return -EINVAL;
    if (resolve_entry(fs, node->path, &dir, &no_fat, &index, &f,
                      primary) != 0)
        return -ENOENT;
    if (f.is_dir)
        return -EISDIR;
    first = f.cluster;
    old = f.size;
    if (size > old) {
        if (ensure_chain(fs, &first, &no_fat, &f.size, size) != 0)
            return -ENOSPC;
    }
    if (size < old) {
        u32 keep = (u32)((size + fs->spc_bytes - 1) / fs->spc_bytes);
        u32 tail = 0;

        if (keep == 0) {
            free_chain(fs, first, f.no_fat, old);
            first = 0;
        } else if (f.no_fat) {
            free_chain(fs, first + keep, true,
                       old - (u64)keep * fs->spc_bytes);
        } else if (chain_last(fs, first, keep, &tail) == 0) {
            u32 next = 0;

            if (fat_next(fs, tail, &next) == 0 && !chain_end(next))
                free_chain(fs, next, false,
                           (u64)((old - (u64)keep * fs->spc_bytes)));
            fat_set(fs, tail, 0xFFFFFFFFu);
        }
    }
    if (update_stream(fs, dir, no_fat, index, first, size) != 0)
        return -EIO;
    return 0;
}

static int exfat_vfs_create(const struct vfs_node *dir, const char *name,
                            u32 mode, struct vfs_node *out)
{
    struct exfat_fs *fs = exfat_of(dir);
    struct exfat_file f;
    u32 index = 0;
    u32 first = 0;
    u8 primary[32];

    (void)mode;
    if (!fs || !name || !out)
        return -EINVAL;
    if (find_entry(fs, dir->ino, (dir->flags & VFS_NODE_NOFAT) != 0,
                   name, &f, &index, primary) == 0)
        return -EEXIST;
    if (alloc_cluster(fs, &first) != 0)
        return -ENOSPC;
    if (create_entry_set(fs, dir->ino,
                         (dir->flags & VFS_NODE_NOFAT) != 0,
                         name, 0x20, first, 0, &f) != 0)
        return -EIO;
    memset(out, 0, sizeof(*out));
    out->priv = fs;
    out->ino = first;
    out->type = VFS_FILE;
    out->size = 0;
    out->mode = 0644;
    snprintf(out->path, sizeof(out->path), "%s/%s",
             strcmp(dir->path, "/") == 0 ? "" : dir->path, name);
    return 0;
}

static int exfat_vfs_mkdir(const struct vfs_node *dir, const char *name,
                           u32 mode, struct vfs_node *out)
{
    struct exfat_fs *fs = exfat_of(dir);
    struct exfat_file f;
    u32 index = 0;
    u32 first = 0;
    u8 primary[32];

    (void)mode;
    if (!fs || !name || !out)
        return -EINVAL;
    if (find_entry(fs, dir->ino, (dir->flags & VFS_NODE_NOFAT) != 0,
                   name, &f, &index, primary) == 0)
        return -EEXIST;
    if (alloc_cluster(fs, &first) != 0)
        return -ENOSPC;
    if (create_entry_set(fs, dir->ino,
                         (dir->flags & VFS_NODE_NOFAT) != 0,
                         name, 0x10, first, fs->spc_bytes, &f) != 0)
        return -EIO;
    memset(out, 0, sizeof(*out));
    out->priv = fs;
    out->ino = first;
    out->type = VFS_DIR;
    out->size = 0;
    out->mode = 0755;
    snprintf(out->path, sizeof(out->path), "%s/%s",
             strcmp(dir->path, "/") == 0 ? "" : dir->path, name);
    return 0;
}

static int exfat_vfs_unlink(const struct vfs_node *dir, const char *name)
{
    struct exfat_fs *fs = exfat_of(dir);
    struct exfat_file f;
    u32 index = 0;
    u8 primary[32];

    if (!fs)
        return -EINVAL;
    if (find_entry(fs, dir->ino, (dir->flags & VFS_NODE_NOFAT) != 0,
                   name, &f, &index, primary) != 0)
        return -ENOENT;
    if (f.is_dir)
        return -EISDIR;
    free_chain(fs, f.cluster, f.no_fat, f.size);
    for (u32 e = 0; e <= primary[1]; e++) {
        u8 entry[32];

        if (dir_entry_at(fs, dir->ino,
                         (dir->flags & VFS_NODE_NOFAT) != 0,
                         index + e, entry) != 0)
            break;
        entry[0] = 0xE5;
        if (write_dir_entry(fs, dir->ino,
                            (dir->flags & VFS_NODE_NOFAT) != 0,
                            index + e, entry) != 0)
            return -EIO;
    }
    return 0;
}

static int exfat_vfs_statfs(const struct vfs_node *node,
                           struct freax_statfs *out)
{
    struct exfat_fs *fs = exfat_of(node);
    u32 free_clusters = 0;
    u8 sec[512];

    if (!fs || !out)
        return -EINVAL;
    for (u32 s = 0; s < fs->sb.fat_length; s++) {
        if (blkdev_read(fs->dev, fs->base_lba + fs->sb.fat_offset + s,
                        1, sec) != 0)
            return -EIO;
        for (u32 off = 0; off + 4 <= sizeof(sec); off += 4) {
            u32 idx = s * (sizeof(sec) / 4) + off / 4;

            if (idx >= 2 && idx < fs->sb.cluster_count + 2 &&
                le32p(sec + off) == 0)
                free_clusters++;
        }
    }
    memset(out, 0, sizeof(*out));
    out->type = 0x2011u;
    out->bsize = fs->spc_bytes;
    out->frsize = fs->spc_bytes;
    out->blocks = fs->sb.cluster_count;
    out->bfree = free_clusters;
    out->bavail = free_clusters;
    out->namelen = 255;
    out->fsid = fs->id;
    return 0;
}

static const struct vfs_ops exfat_vfs_ops = {
    .lookup = exfat_lookup,
    .readdir = exfat_readdir,
    .read = exfat_vfs_read,
    .write = exfat_vfs_write,
    .create = exfat_vfs_create,
    .mkdir = exfat_vfs_mkdir,
    .unlink = exfat_vfs_unlink,
    .truncate = exfat_vfs_truncate,
    .statfs = exfat_vfs_statfs,
    .name = "exfat",
};

static int parse_super(struct exfat_fs *fs, struct blkdev *dev, u64 base)
{
    u8 sec[512];
    struct exfat_super *sb = &fs->sb;
    u32 spc;

    if (blkdev_read(dev, base, 1, sec) != 0)
        return -EIO;
    memcpy(sb, sec, sizeof(*sb));
    if (memcmp(sb->oem, "EXFAT   ", 8) != 0 || sb->signature != 0xAA55)
        return -EINVAL;
    if (sb->bytes_per_sector_shift < 9 || sb->bytes_per_sector_shift > 12)
        return -EINVAL;
    if (sb->sectors_per_cluster_shift > 25)
        return -EINVAL;
    fs->bps = 1u << sb->bytes_per_sector_shift;
    if (fs->bps != 512)
        return -EINVAL;
    spc = 1u << sb->sectors_per_cluster_shift;
    if (spc > (16u << 20) / fs->bps)
        return -EINVAL;
    fs->spc_bytes = fs->bps * spc;
    if (!fs->spc_bytes)
        return -EINVAL;
    if (sb->num_fats != 1 || !sb->fat_length || !sb->cluster_count)
        return -EINVAL;
    if ((u64)sb->fat_offset + sb->fat_length > sb->cluster_heap_offset)
        return -EINVAL;
    if (sb->cluster_heap_offset >= sb->volume_length)
        return -EINVAL;
    if ((u64)sb->cluster_count >
        (u64)sb->volume_length - sb->cluster_heap_offset)
        return -EINVAL;
    if ((u64)sb->fat_length * fs->bps <
        ((u64)sb->cluster_count + 2) * 4)
        return -EINVAL;
    if (sb->volume_length > dev->sectors)
        return -EINVAL;
    if (!cluster_ok(fs, sb->root_cluster))
        return -EINVAL;
    fs->dev = dev;
    fs->base_lba = base;
    return 0;
}

static int exfat_attach(struct blkdev *dev, u64 base, const char *mount)
{
    struct exfat_fs *fs;
    struct vfs_node root;

    if (exfat_count >= EXFAT_MAX_FS || !dev || !mount)
        return -ENOSPC;
    fs = &exfat_tab[exfat_count];
    memset(fs, 0, sizeof(*fs));
    if (parse_super(fs, dev, base) != 0)
        return -EINVAL;
    fs->ops = exfat_vfs_ops;
    fs->id = exfat_count;
    fs->used = true;
    strlcpy(fs->mount, mount, sizeof(fs->mount));
    memset(&root, 0, sizeof(root));
    root.type = VFS_DIR;
    root.ino = fs->sb.root_cluster;
    root.mode = 0755;
    root.priv = fs;
    strlcpy(root.path, mount, sizeof(root.path));
    if (vfs_mount_add(mount, &fs->ops, &root) != 0) {
        fs->used = false;
        return -EBUSY;
    }
    exfat_count++;
    pr_info("exfat: mounted %s at %s clusters=%u csize=%u\n",
            dev->name, mount, fs->sb.cluster_count, fs->spc_bytes);
    return 0;
}

static struct blkdev *blkdev_name(const char *name)
{
    for (struct blkdev *dev = blkdev_first(); dev; dev = blkdev_next(dev))
        if (!strcmp(dev->name, name))
            return dev;
    return NULL;
}

int exfat_mount_scan(void)
{
    u32 mounted = 0;
    char path[16];

    for (u32 i = 1; i < 8; i++) {
        char name[8];
        struct blkdev *dev;

        snprintf(name, sizeof(name), "ata%u", i);
        dev = blkdev_name(name);
        if (!dev)
            continue;
        if (mounted == 0)
            strlcpy(path, "/exfat", sizeof(path));
        else
            snprintf(path, sizeof(path), "/exfat%u", mounted + 1);
        if (exfat_attach(dev, 0, path) == 0)
            mounted++;
    }
    for (struct blkdev *dev = blkdev_first(); dev; dev = blkdev_next(dev)) {
        const char *name = dev->name;

        if (strncmp(name, "sd", 2) && strncmp(name, "usb", 3) &&
            strncmp(name, "nvme", 4))
            continue;
        if (mounted == 0)
            strlcpy(path, "/exfat", sizeof(path));
        else
            snprintf(path, sizeof(path), "/exfat%u", mounted + 1);
        if (exfat_attach(dev, 0, path) == 0)
            mounted++;
    }
    return mounted ? 0 : -1;
}

int exfat_mount_dev(const char *name, const char *mount)
{
    struct blkdev *dev;

    if (!name || !mount)
        return -EINVAL;
    dev = blkdev_name(name);
    if (!dev)
        return -ENODEV;
    return exfat_attach(dev, 0, mount) == 0 ? 0 : -EINVAL;
}

int exfat_umount(const char *mount)
{
    for (u32 i = 0; i < exfat_count; i++) {
        struct exfat_fs *fs = &exfat_tab[i];

        if (!fs->used || strcmp(fs->mount, mount))
            continue;
        if (vfs_mount_remove(mount) != 0)
            return -EBUSY;
        fs->used = false;
        return 0;
    }
    return -ENOENT;
}
