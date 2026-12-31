#include <freax/types.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/spinlock.h>
#include <freax/list.h>
#include <freax/mm.h>
#include <freax/fs.h>
#include <freax/time.h>
#include <freax/vfs.h>

struct ramfs_inode {
    char name[FS_NAME_MAX];
    u32 type;
    u32 mode;
    u32 uid;
    u32 gid;
    u32 refs;
    u64 atime;
    u64 mtime;
    u64 ctime;
    struct ramfs_inode *parent;
    struct list_head children;
    struct list_head sibling;
    u8 *data;
    usize size;
    usize capacity;
    /* Shared page cache for MAP_SHARED mappings: pages[idx] holds a
     * refcounted physical page, kept at refcount >= 1 for the inode. */
    struct page **shm_pages;
    usize shm_cap;
    /* 契约（锁）：本 inode 自带的 lock 只保护 data/size/capacity 三项；
     * name/type/parent/children/refs 属于命名空间，由 ramfs 的 ns_lock 保护。
     */
    struct spinlock lock;
};

/* 契约（锁）：ns_lock 保护 inode 树的 parent/children/sibling 链表、name/type/refs
 * 以及 inode 的生命周期；释放 inode 必须在持锁状态下完成。获取顺序固定为
 * ns_lock -> inode->lock -> slab cache 锁，反向路径不存在，持锁期间关闭本地中断。
 */
static struct spinlock ns_lock = SPINLOCK_INITIALIZER("ramfs-ns");

static struct ramfs_inode root_inode;
static bool ramfs_ready;

static int path_normalize(const char *path, char *out, usize out_len)
{
    usize o = 1;
    const char *p = path;

    if (!path || !out || out_len < 2)
        return -EINVAL;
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
                return -EINVAL;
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
        if (o + n + 2 > out_len)
            return -EINVAL;
        if (o > 1)
            out[o++] = '/';
        memcpy(out + o, comp, n);
        o += n;
        out[o] = 0;
    }
    return 0;
}

static int path_split(const char *canon, char *parent, usize parent_len, char *name,
                      usize name_len)
{
    const char *slash = strrchr(canon, '/');

    if (!slash || !slash[1])
        return -EINVAL;
    if (slash == canon) {
        if (parent_len < 2)
            return -EINVAL;
        parent[0] = '/';
        parent[1] = 0;
    } else {
        usize n = (usize)(slash - canon);

        if (n + 1 > parent_len)
            return -EINVAL;
        memcpy(parent, canon, n);
        parent[n] = 0;
    }
    if (strlcpy(name, slash + 1, name_len) >= name_len)
        return -EINVAL;
    return 0;
}

static struct ramfs_inode *child_lookup(struct ramfs_inode *dir, const char *name)
{
    struct ramfs_inode *child;

    list_for_each_entry(child, &dir->children, sibling) {
        if (strcmp(child->name, name) == 0)
            return child;
    }
    return NULL;
}

static void inode_destroy(struct ramfs_inode *inode)
{
    if (inode == &root_inode)
        return;
    if (inode->shm_pages) {
        for (usize i = 0; i < inode->shm_cap; i++) {
            if (inode->shm_pages[i])
                put_page(inode->shm_pages[i]);
        }
        kfree(inode->shm_pages);
    }
    kfree(inode->data);
    kfree(inode);
}

static u32 inode_type(struct ramfs_inode *inode)
{
    u64 flags = spin_lock_irqsave(&ns_lock);
    u32 type = inode->type;

    spin_unlock_irqrestore(&ns_lock, flags);
    return type;
}

u32 ramfs_type(struct ramfs_inode *inode)
{
    return inode ? inode_type(inode) : FS_TYPE_FILE;
}

void ramfs_init(void)
{
    if (ramfs_ready)
        return;
    memset(&root_inode, 0, sizeof(root_inode));
    strlcpy(root_inode.name, "/", sizeof(root_inode.name));
    root_inode.type = FS_TYPE_DIR;
    root_inode.refs = 1;
    root_inode.atime = root_inode.mtime = root_inode.ctime = time_wall_unix();
    list_init(&root_inode.children);
    list_init(&root_inode.sibling);
    spin_init(&root_inode.lock, "ramfs-root");
    ramfs_ready = true;
}

void ramfs_get(struct ramfs_inode *inode)
{
    u64 flags;

    if (!inode)
        return;
    flags = spin_lock_irqsave(&ns_lock);
    inode->refs++;
    spin_unlock_irqrestore(&ns_lock, flags);
}

void ramfs_put(struct ramfs_inode *inode)
{
    u64 flags;

    if (!inode)
        return;
    flags = spin_lock_irqsave(&ns_lock);
    if (inode->refs)
        inode->refs--;
    if (inode->refs == 0 && inode != &root_inode && !inode->parent)
        inode_destroy(inode);
    spin_unlock_irqrestore(&ns_lock, flags);
}

struct ramfs_inode *ramfs_resolve(const char *path)
{
    char canon[FS_PATH_MAX];
    struct ramfs_inode *cur;
    const char *p;
    u64 flags;

    if (path_normalize(path, canon, sizeof(canon)) < 0)
        return NULL;
    flags = spin_lock_irqsave(&ns_lock);
    cur = &root_inode;
    cur->refs++;
    spin_unlock_irqrestore(&ns_lock, flags);

    p = canon;
    while (*p) {
        char comp[FS_NAME_MAX];
        usize n = 0;
        struct ramfs_inode *child;

        while (*p == '/')
            p++;
        if (!*p)
            break;
        while (*p && *p != '/' && n + 1 < sizeof(comp))
            comp[n++] = *p++;
        comp[n] = 0;
        if (*p && *p != '/') {
            ramfs_put(cur);
            return NULL;
        }
        flags = spin_lock_irqsave(&ns_lock);
        if (cur->type != FS_TYPE_DIR) {
            spin_unlock_irqrestore(&ns_lock, flags);
            ramfs_put(cur);
            return NULL;
        }
        child = child_lookup(cur, comp);
        if (child)
            child->refs++;
        spin_unlock_irqrestore(&ns_lock, flags);
        ramfs_put(cur);
        if (!child)
            return NULL;
        cur = child;
    }
    return cur;
}

int ramfs_create(const char *path, u32 type)
{
    char canon[FS_PATH_MAX];
    char parent_path[FS_PATH_MAX];
    char name[FS_NAME_MAX];
    struct ramfs_inode *parent;
    struct ramfs_inode *inode;
    u64 flags;
    int ret;

    if (type != FS_TYPE_FILE && type != FS_TYPE_DIR && type != FS_TYPE_SYMLINK)
        return -EINVAL;
    ret = path_normalize(path, canon, sizeof(canon));
    if (ret < 0)
        return ret;
    ret = path_split(canon, parent_path, sizeof(parent_path), name, sizeof(name));
    if (ret < 0)
        return ret;
    parent = ramfs_resolve(parent_path);
    if (!parent)
        return -ENOENT;

    flags = spin_lock_irqsave(&ns_lock);
    if (parent->type != FS_TYPE_DIR) {
        spin_unlock_irqrestore(&ns_lock, flags);
        ramfs_put(parent);
        return -ENOTDIR;
    }
    if (child_lookup(parent, name)) {
        spin_unlock_irqrestore(&ns_lock, flags);
        ramfs_put(parent);
        return -EEXIST;
    }
    inode = kzalloc(sizeof(*inode));
    if (!inode) {
        spin_unlock_irqrestore(&ns_lock, flags);
        ramfs_put(parent);
        return -ENOMEM;
    }
    strlcpy(inode->name, name, sizeof(inode->name));
    inode->type = type;
    inode->mode = (type == FS_TYPE_DIR) ? 0755 : 0644;
    inode->uid = 0;
    inode->gid = 0;
    inode->refs = 1;
    inode->atime = inode->mtime = inode->ctime = time_wall_unix();
    inode->parent = parent;
    list_init(&inode->children);
    list_init(&inode->sibling);
    spin_init(&inode->lock, "ramfs-inode");
    list_add_tail(&inode->sibling, &parent->children);
    spin_unlock_irqrestore(&ns_lock, flags);
    ramfs_put(parent);
    return 0;
}

int ramfs_unlink(const char *path)
{
    char canon[FS_PATH_MAX];
    char parent_path[FS_PATH_MAX];
    char name[FS_NAME_MAX];
    struct ramfs_inode *parent;
    struct ramfs_inode *victim;
    u64 flags;
    int ret;

    ret = path_normalize(path, canon, sizeof(canon));
    if (ret < 0)
        return ret;
    if (strcmp(canon, "/") == 0)
        return -EISDIR;
    ret = path_split(canon, parent_path, sizeof(parent_path), name, sizeof(name));
    if (ret < 0)
        return ret;
    parent = ramfs_resolve(parent_path);
    if (!parent)
        return -ENOENT;

    flags = spin_lock_irqsave(&ns_lock);
    victim = child_lookup(parent, name);
    if (!victim) {
        spin_unlock_irqrestore(&ns_lock, flags);
        ramfs_put(parent);
        return -ENOENT;
    }
    if (victim->type == FS_TYPE_DIR) {
        spin_unlock_irqrestore(&ns_lock, flags);
        ramfs_put(parent);
        return -EISDIR;
    }
    list_del(&victim->sibling);
    victim->parent = NULL;
    if (victim->refs)
        victim->refs--;
    if (victim->refs == 0)
        inode_destroy(victim);
    spin_unlock_irqrestore(&ns_lock, flags);
    ramfs_put(parent);
    return 0;
}

int ramfs_rmdir(const char *path)
{
    char canon[FS_PATH_MAX], parent_path[FS_PATH_MAX], name[FS_NAME_MAX];
    struct ramfs_inode *parent, *victim;
    u64 flags;

    if (path_normalize(path, canon, sizeof(canon)) < 0 ||
        path_split(canon, parent_path, sizeof(parent_path), name, sizeof(name)) < 0)
        return -EINVAL;
    parent = ramfs_resolve(parent_path);
    if (!parent)
        return -ENOENT;
    flags = spin_lock_irqsave(&ns_lock);
    victim = child_lookup(parent, name);
    if (!victim) {
        spin_unlock_irqrestore(&ns_lock, flags);
        ramfs_put(parent);
        return -ENOENT;
    }
    if (victim->type != FS_TYPE_DIR) {
        spin_unlock_irqrestore(&ns_lock, flags);
        ramfs_put(parent);
        return -ENOTDIR;
    }
    if (!list_empty(&victim->children)) {
        spin_unlock_irqrestore(&ns_lock, flags);
        ramfs_put(parent);
        return -ENOTEMPTY;
    }
    list_del(&victim->sibling);
    victim->parent = NULL;
    if (victim->refs)
        victim->refs--;
    if (victim->refs == 0)
        inode_destroy(victim);
    spin_unlock_irqrestore(&ns_lock, flags);
    ramfs_put(parent);
    return 0;
}

int ramfs_rename(const char *oldpath, const char *newpath)
{
    char oldc[FS_PATH_MAX], newc[FS_PATH_MAX];
    char opath[FS_PATH_MAX], npath[FS_PATH_MAX];
    char oname[FS_NAME_MAX], nname[FS_NAME_MAX];
    struct ramfs_inode *op, *np, *victim, *target;
    u64 flags;

    if (path_normalize(oldpath, oldc, sizeof(oldc)) < 0 ||
        path_normalize(newpath, newc, sizeof(newc)) < 0)
        return -EINVAL;
    if (!strcmp(oldc, "/") || !strcmp(newc, "/"))
        return -EINVAL;
    if (path_split(oldc, opath, sizeof(opath), oname, sizeof(oname)) < 0 ||
        path_split(newc, npath, sizeof(npath), nname, sizeof(nname)) < 0)
        return -EINVAL;
    op = ramfs_resolve(opath);
    np = ramfs_resolve(npath);
    if (!op || !np) {
        if (op) ramfs_put(op);
        if (np) ramfs_put(np);
        return -ENOENT;
    }
    flags = spin_lock_irqsave(&ns_lock);
    victim = child_lookup(op, oname);
    target = child_lookup(np, nname);
    if (!victim) {
        spin_unlock_irqrestore(&ns_lock, flags);
        ramfs_put(op); ramfs_put(np);
        return -ENOENT;
    }
    if (victim->type == FS_TYPE_DIR) {
        struct ramfs_inode *p = np;

        while (p) {
            if (p == victim) {
                spin_unlock_irqrestore(&ns_lock, flags);
                ramfs_put(op); ramfs_put(np);
                return -EINVAL;
            }
            p = p->parent;
        }
    }
    if (np->type != FS_TYPE_DIR) {
        spin_unlock_irqrestore(&ns_lock, flags);
        ramfs_put(op); ramfs_put(np);
        return -ENOTDIR;
    }
    if (target && target != victim) {
        if (target->type == FS_TYPE_DIR) {
            spin_unlock_irqrestore(&ns_lock, flags);
            ramfs_put(op); ramfs_put(np);
            return -EISDIR;
        }
        list_del(&target->sibling);
        if (target->refs)
            target->refs--;
        if (target->refs == 0)
            inode_destroy(target);
    }
    list_del(&victim->sibling);
    strlcpy(victim->name, nname, sizeof(victim->name));
    victim->parent = np;
    list_add_tail(&victim->sibling, &np->children);
    spin_unlock_irqrestore(&ns_lock, flags);
    ramfs_put(op);
    ramfs_put(np);
    return 0;
}

int ramfs_readdir(const char *path, u32 index, char *name, usize name_len, u32 *type)
{
    struct ramfs_inode *dir;
    struct ramfs_inode *child;
    u64 flags;
    u32 seen = 0;
    int ret = -ENOENT;

    if (!name || name_len == 0)
        return -EINVAL;
    dir = ramfs_resolve(path);
    if (!dir)
        return -ENOENT;
    if (inode_type(dir) != FS_TYPE_DIR) {
        ramfs_put(dir);
        return -ENOTDIR;
    }
    flags = spin_lock_irqsave(&ns_lock);
    list_for_each_entry(child, &dir->children, sibling) {
        if (seen == index) {
            strlcpy(name, child->name, name_len);
            if (type)
                *type = child->type;
            ret = 0;
            break;
        }
        seen++;
    }
    spin_unlock_irqrestore(&ns_lock, flags);
    ramfs_put(dir);
    return ret;
}

int ramfs_chmod(const char *path, u32 mode)
{
    struct ramfs_inode *inode = ramfs_resolve(path);
    u64 flags;

    if (!inode)
        return -ENOENT;
    flags = spin_lock_irqsave(&inode->lock);
    inode->mode = mode & 0777;
    spin_unlock_irqrestore(&inode->lock, flags);
    ramfs_put(inode);
    return 0;
}

int ramfs_mode(const char *path, u32 *mode)
{
    struct ramfs_inode *inode = ramfs_resolve(path);
    u64 flags;

    if (!inode)
        return -ENOENT;
    if (mode) {
        flags = spin_lock_irqsave(&inode->lock);
        *mode = inode->mode;
        spin_unlock_irqrestore(&inode->lock, flags);
    }
    ramfs_put(inode);
    return 0;
}

static usize ramfs_size_of(const char *path)
{
    struct ramfs_inode *inode = ramfs_resolve(path);
    usize size = 0;
    u64 flags;

    if (!inode)
        return 0;
    flags = spin_lock_irqsave(&inode->lock);
    size = inode->size;
    spin_unlock_irqrestore(&inode->lock, flags);
    ramfs_put(inode);
    return size;
}

int ramfs_chown(const char *path, u32 uid, u32 gid)
{
    struct ramfs_inode *inode = ramfs_resolve(path);
    u64 flags;

    if (!inode)
        return -ENOENT;
    flags = spin_lock_irqsave(&inode->lock);
    inode->uid = uid;
    inode->gid = gid;
    spin_unlock_irqrestore(&inode->lock, flags);
    ramfs_put(inode);
    return 0;
}

int ramfs_meta(const char *path, u32 *mode, u32 *uid, u32 *gid, u32 *type)
{
    struct ramfs_inode *inode = ramfs_resolve(path);
    u64 flags;

    if (!inode)
        return -ENOENT;
    flags = spin_lock_irqsave(&inode->lock);
    if (mode)
        *mode = inode->mode;
    if (uid)
        *uid = inode->uid;
    if (gid)
        *gid = inode->gid;
    spin_unlock_irqrestore(&inode->lock, flags);
    if (type)
        *type = inode_type(inode);
    ramfs_put(inode);
    return 0;
}

int ramfs_stat(const char *path, usize *size, u32 *type)
{
    struct ramfs_inode *inode = ramfs_resolve(path);
    u64 flags;

    if (!inode)
        return -ENOENT;
    if (type)
        *type = inode_type(inode);
    if (size) {
        flags = spin_lock_irqsave(&inode->lock);
        *size = inode->size;
        spin_unlock_irqrestore(&inode->lock, flags);
    }
    ramfs_put(inode);
    return 0;
}

static int inode_reserve(struct ramfs_inode *inode, usize need)
{
    usize cap;
    u8 *data;

    if (need <= inode->capacity)
        return 0;
    if (need > FS_FILE_MAX)
        return -EFBIG;
    cap = inode->capacity ? inode->capacity : 64;
    while (cap < need) {
        usize next = cap << 1;
        usize max_large = (PAGE_SIZE << MAX_ORDER) - 64u;

        if (cap > FS_FILE_MAX / 2) {
            cap = FS_FILE_MAX;
            break;
        }
        /* kmalloc() uses one contiguous allocation; a power-of-two bump to
         * exactly 4 MiB (or above the buddy max) fails at the large_alloc
         * header boundary.  Fall back to the exact needed size instead. */
        if (next > max_large) {
            cap = need;
            break;
        }
        cap = next;
    }
    data = kmalloc(cap);
    if (!data)
        return -ENOMEM;
    if (inode->data) {
        memcpy(data, inode->data, inode->size);
        kfree(inode->data);
    }
    inode->data = data;
    inode->capacity = cap;
    return 0;
}


#define RAMFS_INLINE_MAX (1u << 20)

static void inode_zero_cached(struct ramfs_inode *inode, usize start,
                              usize end);

static struct page *shm_page_locked(struct ramfs_inode *inode, usize index)
{
    struct page *pg;

    if (!inode)
        return NULL;
    if (index >= inode->shm_cap) {
        usize ncap = inode->shm_cap ? inode->shm_cap : 16;
        struct page **arr;

        while (ncap <= index) {
            if (ncap > (usize)1 << 30)
                return NULL;
            ncap <<= 1;
        }
        arr = kmalloc(ncap * sizeof(*arr));
        if (!arr)
            return NULL;
        memset(arr, 0, ncap * sizeof(*arr));
        if (inode->shm_pages) {
            memcpy(arr, inode->shm_pages, inode->shm_cap * sizeof(*arr));
            kfree(inode->shm_pages);
        }
        inode->shm_pages = arr;
        inode->shm_cap = ncap;
    }
    pg = inode->shm_pages[index];
    if (!pg) {
        usize pos = index << PAGE_SHIFT;

        pg = alloc_zeroed_page(MIGRATE_UNMOVABLE);
        if (!pg)
            return NULL;
        if (inode->data && pos < inode->size && pos < inode->capacity) {
            usize n = MIN((usize)PAGE_SIZE, inode->size - pos);
            usize avail = MIN((usize)PAGE_SIZE, inode->capacity - pos);

            if (n > avail)
                n = avail;
            if (n)
                memcpy(page_address(pg), inode->data + pos, n);
        }
        inode->shm_pages[index] = pg;
    }
    get_page(pg);
    return pg;
}

static bool inode_is_paged(const struct ramfs_inode *inode)
{
    return !inode->data &&
           (inode->shm_pages != NULL || inode->size > RAMFS_INLINE_MAX);
}

static int inode_to_paged_locked(struct ramfs_inode *inode)
{
    usize np, i;

    if (!inode->data)
        return 0;
    np = (inode->size + PAGE_SIZE - 1) >> PAGE_SHIFT;
    for (i = 0; i < np; i++) {
        struct page *pg = shm_page_locked(inode, i);

        if (!pg)
            return -ENOMEM;
        put_page(pg);
    }
    kfree(inode->data);
    inode->data = NULL;
    inode->capacity = 0;
    return 0;
}

static int inode_truncate(struct ramfs_inode *inode, usize size)
{
    int ret;
    usize old = inode->size;

    if (size > FS_FILE_MAX)
        return -EFBIG;
    if (inode_is_paged(inode) || size > RAMFS_INLINE_MAX) {
        if (inode->data) {
            ret = inode_to_paged_locked(inode);
            if (ret < 0)
                return ret;
        }
        inode_zero_cached(inode, old < size ? old : size,
                          old > size ? old : size);
        inode->size = size;
        return 0;
    }
    ret = inode_reserve(inode, size);
    if (ret < 0) {
        ret = inode_to_paged_locked(inode);
        if (ret < 0)
            return ret;
        inode_zero_cached(inode, old < size ? old : size,
                          old > size ? old : size);
        inode->size = size;
        return 0;
    }
    if (size > old && inode->data)
        memset(inode->data + old, 0, size - old);
    if (size < old && inode->data)
        memset(inode->data + size, 0, old - size);
    if (inode->shm_pages) {
        usize lo = old < size ? old : size;
        usize hi = old > size ? old : size;

        while (lo < hi) {
            usize idx = lo >> PAGE_SHIFT;
            usize off = lo & (PAGE_SIZE - 1);
            usize n = MIN(hi - lo, PAGE_SIZE - off);

            if (idx < inode->shm_cap && inode->shm_pages[idx])
                memset((u8 *)page_address(inode->shm_pages[idx]) + off, 0, n);
            lo += n;
        }
    }
    inode->size = size;
    return 0;
}

int ramfs_truncate_inode(struct ramfs_inode *inode, usize size)
{
    u64 flags;
    int ret;

    if (!inode)
        return -EBADF;
    flags = spin_lock_irqsave(&inode->lock);
    ret = inode_truncate(inode, size);
    spin_unlock_irqrestore(&inode->lock, flags);
    return ret;
}

int ramfs_truncate(const char *path, usize size)
{
    struct ramfs_inode *inode = ramfs_resolve(path);
    int ret;

    if (!inode)
        return -ENOENT;
    if (inode_type(inode) != FS_TYPE_FILE) {
        ramfs_put(inode);
        return -EISDIR;
    }
    ret = ramfs_truncate_inode(inode, size);
    ramfs_put(inode);
    return ret;
}

usize ramfs_inode_size(struct ramfs_inode *inode)
{
    u64 flags;
    usize sz;

    if (!inode)
        return 0;
    flags = spin_lock_irqsave(&inode->lock);
    sz = inode->size;
    spin_unlock_irqrestore(&inode->lock, flags);
    return sz;
}

static void inode_zero_cached(struct ramfs_inode *inode, usize start, usize end)
{
    if (!inode->shm_pages)
        return;
    while (start < end) {
        usize idx = start >> PAGE_SHIFT;
        usize off = start & (PAGE_SIZE - 1);
        usize n = MIN(end - start, PAGE_SIZE - off);

        if (idx < inode->shm_cap && inode->shm_pages[idx])
            memset((u8 *)page_address(inode->shm_pages[idx]) + off, 0, n);
        start += n;
    }
}

int ramfs_read_at(struct ramfs_inode *inode, void *buf, usize len, usize pos)
{
    u64 flags;
    usize n, done = 0;

    if (!inode)
        return -EBADF;
    if (!buf && len)
        return -EFAULT;
    flags = spin_lock_irqsave(&inode->lock);
    if (pos >= inode->size) {
        n = 0;
    } else {
        n = MIN(len, inode->size - pos);
        while (done < n) {
            usize at = pos + done;
            usize idx = at >> PAGE_SHIFT;
            usize off = at & (PAGE_SIZE - 1);
            usize chunk = MIN(n - done, PAGE_SIZE - off);
            struct page *pg = (inode->shm_pages && idx < inode->shm_cap) ?
                              inode->shm_pages[idx] : NULL;

            if (pg)
                memcpy((u8 *)buf + done,
                       (u8 *)page_address(pg) + off, chunk);
            else if (inode->data)
                memcpy((u8 *)buf + done, inode->data + at, chunk);
            else
                memset((u8 *)buf + done, 0, chunk);
            done += chunk;
        }
    }
    spin_unlock_irqrestore(&inode->lock, flags);
    return (int)n;
}

int ramfs_write_at(struct ramfs_inode *inode, const void *buf, usize len, usize pos)
{
    u64 flags;
    int ret;
    bool paged;

    if (!inode)
        return -EBADF;
    if (!buf && len)
        return -EFAULT;
    if (len == 0)
        return 0;
    if (pos > FS_FILE_MAX || len > FS_FILE_MAX - pos)
        return -EFBIG;
    flags = spin_lock_irqsave(&inode->lock);
    paged = inode_is_paged(inode) || pos + len > RAMFS_INLINE_MAX;
    if (paged && inode->data) {
        ret = inode_to_paged_locked(inode);
        if (ret < 0) {
            spin_unlock_irqrestore(&inode->lock, flags);
            return ret;
        }
    }
    if (paged) {
        usize done = 0;

        if (pos > inode->size)
            inode_zero_cached(inode, inode->size, pos);
        while (done < len) {
            usize at = pos + done;
            usize idx = at >> PAGE_SHIFT;
            usize off = at & (PAGE_SIZE - 1);
            usize chunk = MIN(len - done, PAGE_SIZE - off);
            struct page *pg = shm_page_locked(inode, idx);

            if (!pg) {
                spin_unlock_irqrestore(&inode->lock, flags);
                return done ? (int)done : -ENOMEM;
            }
            memcpy((u8 *)page_address(pg) + off, (const u8 *)buf + done,
                   chunk);
            put_page(pg);
            done += chunk;
        }
        if (pos + len > inode->size)
            inode->size = pos + len;
        spin_unlock_irqrestore(&inode->lock, flags);
        return (int)len;
    }
    ret = inode_reserve(inode, pos + len);
    if (ret < 0) {
        spin_unlock_irqrestore(&inode->lock, flags);
        return ret;
    }
    if (pos > inode->size)
        memset(inode->data + inode->size, 0, pos - inode->size);
    memcpy(inode->data + pos, buf, len);
    if (inode->shm_pages) {
        usize done = 0;

        while (done < len) {
            usize at = pos + done;
            usize idx = at >> PAGE_SHIFT;
            usize off = at & (PAGE_SIZE - 1);
            usize chunk = MIN(len - done, PAGE_SIZE - off);

            if (idx < inode->shm_cap && inode->shm_pages[idx])
                memcpy((u8 *)page_address(inode->shm_pages[idx]) + off,
                       (const u8 *)buf + done, chunk);
            done += chunk;
        }
        if (pos > inode->size)
            inode_zero_cached(inode, inode->size, pos);
    }
    if (pos + len > inode->size)
        inode->size = pos + len;
    spin_unlock_irqrestore(&inode->lock, flags);
    return (int)len;
}

struct page *ramfs_inode_shm_page(struct ramfs_inode *inode, usize index)
{
    u64 flags;
    struct page *pg;

    if (!inode)
        return NULL;
    flags = spin_lock_irqsave(&inode->lock);
    pg = shm_page_locked(inode, index);
    spin_unlock_irqrestore(&inode->lock, flags);
    return pg;
}
static int ramfs_vfs_lookup(const struct vfs_node *dir, const char *name,
                            struct vfs_node *out)
{
    char full[FS_PATH_MAX];
    usize dl = strlen(dir->path);
    usize nl = strlen(name);
    u32 type = 0;

    if (!dir || !name || !out)
        return -1;
    if (dl + 1 + nl + 1 >= FS_PATH_MAX)
        return -1;
    if (dl == 0) {
        memcpy(full, name, nl);
        full[nl] = 0;
    } else {
        memcpy(full, dir->path, dl);
        full[dl] = '/';
        memcpy(full + dl + 1, name, nl);
        full[dl + 1 + nl] = 0;
    }
    memset(out, 0, sizeof(*out));
    if (ramfs_meta(full, &out->mode, &out->uid, &out->gid, &type) != 0)
        return -1;
    if (type == FS_TYPE_DIR)
        out->type = VFS_DIR;
    else if (type == FS_TYPE_SYMLINK)
        out->type = VFS_SYMLINK;
    else
        out->type = VFS_FILE;
    out->size = ramfs_size_of(full);
    memcpy(out->path, full, strlen(full) + 1);
    return 0;
}

static int ramfs_vfs_readdir(const struct vfs_node *dir, u32 index, char *name,
                             u32 *type, struct vfs_node *out)
{
    int ret;

    (void)out;
    ret = ramfs_readdir(dir->path[0] ? dir->path : "/", index, name,
                        FS_NAME_MAX, type);
    if (ret == 0 && type) {
        if (*type == FS_TYPE_DIR)
            *type = VFS_DIR;
        else if (*type == FS_TYPE_SYMLINK)
            *type = VFS_SYMLINK;
        else
            *type = VFS_FILE;
    }
    return ret;
}

static int ramfs_vfs_read(const struct vfs_node *node, void *buf, usize len,
                          usize pos)
{
    struct ramfs_inode *inode;
    int ret;

    inode = ramfs_resolve(node->path);
    if (!inode)
        return -1;
    if (ramfs_type(inode) != FS_TYPE_FILE) {
        ramfs_put(inode);
        return -1;
    }
    ret = ramfs_read_at(inode, buf, len, pos);
    ramfs_put(inode);
    return ret;
}

static int ramfs_vfs_write(const struct vfs_node *node, const void *buf,
                           usize len, usize pos)
{
    struct ramfs_inode *inode;
    int ret;

    if (!node)
        return -1;
    inode = ramfs_resolve(node->path);
    if (!inode)
        return -1;
    if (ramfs_type(inode) != FS_TYPE_FILE) {
        ramfs_put(inode);
        return -1;
    }
    ret = ramfs_write_at(inode, buf, len, pos);
    ramfs_put(inode);
    return ret;
}

static int ramfs_vfs_set_meta(const struct vfs_node *node, u32 mode, u32 uid,
                              u32 gid)
{
    struct ramfs_inode *inode;
    u64 flags;

    if (!node)
        return -1;
    inode = ramfs_resolve(node->path);
    if (!inode)
        return -1;
    flags = spin_lock_irqsave(&inode->lock);
    inode->mode = mode & 07777;
    inode->uid = uid;
    inode->gid = gid;
    spin_unlock_irqrestore(&inode->lock, flags);
    ramfs_put(inode);
    return 0;
}

static int ramfs_symlink_path(const char *path, const char *target)
{
    struct ramfs_inode *inode;
    int ret;

    if (!target || !*target)
        return -EINVAL;
    ret = ramfs_create(path, FS_TYPE_SYMLINK);
    if (ret < 0)
        return ret;
    inode = ramfs_resolve(path);
    if (!inode)
        return -ENOENT;
    ret = ramfs_write_at(inode, target, strlen(target), 0);
    ramfs_put(inode);
    return ret < 0 ? ret : 0;
}

int ramfs_symlink(const char *path, const char *target)
{
    return ramfs_symlink_path(path, target);
}

static int ramfs_readlink_path(const struct vfs_node *node, char *buf,
                               usize cap)
{
    struct ramfs_inode *inode;
    usize n;
    u64 flags;

    if (!node || !buf || !cap)
        return -EINVAL;
    inode = ramfs_resolve(node->path);
    if (!inode)
        return -ENOENT;
    if (inode_type(inode) != FS_TYPE_SYMLINK) {
        ramfs_put(inode);
        return -EINVAL;
    }
    flags = spin_lock_irqsave(&inode->lock);
    n = MIN(inode->size, cap - 1);
    if (n)
        memcpy(buf, inode->data, n);
    spin_unlock_irqrestore(&inode->lock, flags);
    buf[n] = 0;
    ramfs_put(inode);
    return (int)n;
}

static int ramfs_vfs_get_time(const struct vfs_node *node, u64 *atime,
                              u64 *mtime, u64 *ctime)
{
    struct ramfs_inode *inode;
    u64 flags;

    if (!node)
        return -EINVAL;
    inode = ramfs_resolve(node->path);
    if (!inode)
        return -ENOENT;
    flags = spin_lock_irqsave(&inode->lock);
    if (atime)
        *atime = inode->atime;
    if (mtime)
        *mtime = inode->mtime;
    if (ctime)
        *ctime = inode->ctime;
    spin_unlock_irqrestore(&inode->lock, flags);
    ramfs_put(inode);
    return 0;
}

static int ramfs_vfs_set_time(const struct vfs_node *node, u64 atime, u64 mtime)
{
    struct ramfs_inode *inode;
    u64 flags;

    if (!node)
        return -EINVAL;
    inode = ramfs_resolve(node->path);
    if (!inode)
        return -ENOENT;
    flags = spin_lock_irqsave(&inode->lock);
    inode->atime = atime;
    inode->mtime = mtime;
    inode->ctime = time_wall_unix();
    spin_unlock_irqrestore(&inode->lock, flags);
    ramfs_put(inode);
    return 0;
}

static int ramfs_vfs_symlink(const struct vfs_node *dir, const char *name,
                             const char *target, struct vfs_node *out)
{
    char path[FS_PATH_MAX];

    (void)out;
    if (!dir || !name || !target)
        return -EINVAL;
    if (strlen(dir->path) + 1 + strlen(name) >= sizeof(path))
        return -ENAMETOOLONG;
    snprintf(path, sizeof(path), "%s/%s", dir->path, name);
    return ramfs_symlink_path(path, target);
}

static int ramfs_vfs_statfs(const struct vfs_node *node,
                            struct freax_statfs *out)
{
    struct meminfo mi;

    (void)node;
    if (!out)
        return -EINVAL;
    memset(out, 0, sizeof(*out));
    mm_get_info(&mi);
    out->type = 0x01021994u;
    out->bsize = 1024;
    out->frsize = 1024;
    out->blocks = mi.total_bytes / 1024;
    out->bfree = mi.free_bytes / 1024;
    out->bavail = out->bfree;
    out->namelen = 255;
    return 0;
}

static int ramfs_vfs_fsync(const struct vfs_node *node)
{
    (void)node;
    return 0;
}

static int ramfs_vfs_truncate(const struct vfs_node *node, usize size)
{
    struct ramfs_inode *inode;
    int ret;

    if (!node)
        return -EINVAL;
    inode = ramfs_resolve(node->path);
    if (!inode)
        return -ENOENT;
    if (ramfs_type(inode) != FS_TYPE_FILE) {
        ramfs_put(inode);
        return -EISDIR;
    }
    ret = ramfs_truncate_inode(inode, size);
    ramfs_put(inode);
    return ret;
}

static const struct vfs_ops ramfs_vfs_ops = {
    .lookup = ramfs_vfs_lookup,
    .readdir = ramfs_vfs_readdir,
    .read = ramfs_vfs_read,
    .write = ramfs_vfs_write,
    .truncate = ramfs_vfs_truncate,
    .fsync = ramfs_vfs_fsync,
    .set_meta = ramfs_vfs_set_meta,
    .statfs = ramfs_vfs_statfs,
    .symlink = ramfs_vfs_symlink,
    .readlink = ramfs_readlink_path,
    .get_time = ramfs_vfs_get_time,
    .set_time = ramfs_vfs_set_time,
    .name = "ramfs",
};

bool ramfs_is_ramfs_path(const char *path)
{
    return vfs_path_ops(path) == &ramfs_vfs_ops;
}

int ramfs_register_vfs(void)
{
    struct vfs_node root;

    memset(&root, 0, sizeof(root));
    root.type = VFS_DIR;
    root.mode = 0755;
    root.path[0] = 0;
    return vfs_mount_add("", &ramfs_vfs_ops, &root);
}

int ramfs_mount_at(const char *path, u32 mode)
{
    struct vfs_node root;

    if (!path || !*path)
        return -EINVAL;
    memset(&root, 0, sizeof(root));
    root.type = VFS_DIR;
    root.mode = mode & 07777;
    strlcpy(root.path, path, sizeof(root.path));
    return vfs_mount_add(path, &ramfs_vfs_ops, &root);
}
