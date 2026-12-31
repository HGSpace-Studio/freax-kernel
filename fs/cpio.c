#include <freax/types.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/fs.h>

#define CPIO_HEADER_SIZE 110
#define CPIO_MAGIC       "070701"
#define CPIO_TRAILER     "TRAILER!!!"
#define CPIO_CHUNK       4096

#define CPIO_S_IFMT  0170000
#define CPIO_S_IFREG 0100000
#define CPIO_S_IFDIR 0040000
#define CPIO_S_IFLNK 0120000

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static int parse_hex(const char *p, usize len, u32 *out)
{
    u32 value = 0;

    for (usize i = 0; i < len; i++) {
        int digit = hex_digit(p[i]);

        if (digit < 0)
            return -EINVAL;
        value = (value << 4) | (u32)digit;
    }
    *out = value;
    return 0;
}

static int sanitize_name(const char *name, char *out, usize out_len, bool is_dir)
{
    const char *p = name;
    usize n;

    while (p[0] == '.' && p[1] == '/')
        p += 2;
    n = strlen(p);
    while (is_dir && n > 1 && p[n - 1] == '/')
        n--;
    if (n == 0 || (n == 1 && p[0] == '.'))
        return -EINVAL;
    if (n >= out_len)
        return -EINVAL;
    memcpy(out, p, n);
    out[n] = 0;
    return 0;
}

static int ensure_parent(const char *path)
{
    char tmp[FS_PATH_MAX];

    if (strlcpy(tmp, path, sizeof(tmp)) >= sizeof(tmp))
        return -EINVAL;
    for (usize i = 1; tmp[i]; i++) {
        if (tmp[i] != '/')
            continue;
        tmp[i] = 0;
        int ret = fs_mkdir(tmp);

        tmp[i] = '/';
        if (ret < 0 && ret != -EEXIST)
            return ret;
    }
    return 0;
}

static int unpack_file(const char *path, const u8 *data, usize size)
{
    int fd;
    usize done = 0;
    int ret = 0;

    ret = fs_create(path);
    if (ret < 0 && ret != -EEXIST)
        return ret;
    fd = fs_open(path, FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd < 0)
        return fd;
    while (done < size) {
        usize chunk = MIN(size - done, CPIO_CHUNK);
        int written = fs_write(fd, (void *)(data + done), chunk);

        if (written < 0) {
            ret = written;
            break;
        }
        if (written == 0) {
            ret = -EIO;
            break;
        }
        done += (usize)written;
    }
    fs_close(fd);
    return ret;
}

static int unpack_entry(const char *path, u32 mode, const u8 *data, usize size)
{
    u32 fmt = mode & CPIO_S_IFMT;
    int ret;

    if (fmt != CPIO_S_IFREG && fmt != CPIO_S_IFDIR && fmt != CPIO_S_IFLNK)
        return 1;
    if (!path[0])
        return 1;
    ret = ensure_parent(path);
    if (ret < 0)
        return ret;
    if (fmt == CPIO_S_IFDIR) {
        ret = fs_mkdir(path);
        if (ret == 0 || ret == -EEXIST)
            fs_chmod(path, mode & 0777);
        return (ret == 0 || ret == -EEXIST) ? 0 : ret;
    }
    if (fmt == CPIO_S_IFLNK) {
        char target[FS_PATH_MAX];

        if (size == 0 || size >= sizeof(target))
            return -EINVAL;
        memcpy(target, data, size);
        target[size] = 0;
        return fs_symlink(target, path);
    }
    ret = unpack_file(path, data, size);
    if (ret == 0)
        fs_chmod(path, mode & 0777);
    return ret;
}

int cpio_unpack(const void *data, usize len)
{
    const u8 *base = data;
    usize pos = 0;
    int count = 0;

    if (!data)
        return -EINVAL;
    while (pos + CPIO_HEADER_SIZE <= len) {
        const char *hdr = (const char *)(base + pos);
        char path[FS_PATH_MAX];
        const char *name;
        usize name_off;
        usize data_off;
        usize next;
        u32 mode;
        u32 filesize;
        u32 namesize;
        int ret;

        if (memcmp(hdr, CPIO_MAGIC, 6) != 0)
            return -EINVAL;
        if (parse_hex(hdr + 14, 8, &mode) < 0)
            return -EINVAL;
        if (parse_hex(hdr + 54, 8, &filesize) < 0)
            return -EINVAL;
        if (parse_hex(hdr + 94, 8, &namesize) < 0)
            return -EINVAL;
        if (namesize == 0 || namesize >= FS_PATH_MAX)
            return -EINVAL;
        name_off = pos + CPIO_HEADER_SIZE;
        if (name_off + namesize > len)
            return -EINVAL;
        name = (const char *)(base + name_off);
        if (name[namesize - 1] != 0)
            return -EINVAL;
        data_off = ALIGN(name_off + namesize, 4);
        if (data_off > len || filesize > len - data_off)
            return -EINVAL;
        next = ALIGN(data_off + filesize, 4);
        if (next > len)
            return -EINVAL;
        pos = next;
        if (strcmp(name, CPIO_TRAILER) == 0)
            break;
        ret = sanitize_name(name, path, sizeof(path), (mode & CPIO_S_IFMT) == CPIO_S_IFDIR);
        if (ret < 0)
            continue;
        ret = unpack_entry(path, mode, base + data_off, filesize);
        if (ret < 0)
            continue;
        if (ret == 0)
            count++;
    }
    return count;
}