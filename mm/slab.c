#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/compiler.h>
#include <freax/mm.h>
#include <freax/panic.h>
#include <freax/spinlock.h>
#include <asm/pgtable.h>

#define SLAB_SIZES      12
#define SLAB_HDR_ALIGN  128
#define SLAB_ALLOC_WORDS 8
#define SLAB_FREE_END   0xFFFFFFFFu

struct slab_cache;

struct slab {
    struct slab_cache *cache;
    struct slab *next;
    struct slab *prev;
    u32 in_use;
    u32 total;
    u32 free_head;
    u32 order;
    u32 allocated[SLAB_ALLOC_WORDS];
    u8  pad[SLAB_HDR_ALIGN - 40 - SLAB_ALLOC_WORDS * sizeof(u32)];
};

_Static_assert(sizeof(struct slab) == SLAB_HDR_ALIGN, "slab header size");

struct slab_cache {
    const char *name;
    usize obj_size;
    u32 objects_per_slab;
    u32 order;
    struct slab *partial;
    struct slab *full;
    struct spinlock lock;
    u64 objects;
    u64 bytes;
    u64 alloc_count;
    u64 free_count;
};

struct large_alloc {
    u64 magic;
    u32 order;
};

/* 契约（锁）：每个 slab_cache 的 lock 保护该缓存的 partial/full 链表、
 * free_head 与 in_use 计数；申请新 slab 时会进入 buddy 的 mm_lock，
 * 因此锁顺序固定为 cache->lock -> mm_lock，反向路径（mm 内 kmalloc）不存在。
 * kfree 只接受本缓存步长对齐且索引小于 total 的指针，否则直接丢弃。
 */
static struct slab_cache caches[SLAB_SIZES];
static bool slab_ready;

static const usize cache_sizes[SLAB_SIZES] = {
    16, 32, 48, 64, 96, 128, 192, 256, 512, 1024, 2048, 4096
};

#define LARGE_MAGIC 0x4C41524745414C4Cull
#define ALIGNED_MAGIC 0x414C49474E45444Cull

struct aligned_alloc {
    u64 magic;
    void *raw;
};

static u8 *slab_data(struct slab *slab)
{
    return (u8 *)slab + SLAB_HDR_ALIGN;
}

static void slab_build_freelist(struct slab *slab)
{
    struct slab_cache *c = slab->cache;
    u8 *data = slab_data(slab);

    for (u32 i = 0; i < slab->total; i++) {
        u32 *link = (u32 *)(data + (usize)i * c->obj_size);

        *link = (i + 1 < slab->total) ? i + 1 : SLAB_FREE_END;
    }
    slab->free_head = 0;
    slab->in_use = 0;
    memset(slab->allocated, 0, sizeof(slab->allocated));
}

static void list_link(struct slab **list, struct slab *slab)
{
    slab->prev = NULL;
    slab->next = *list;
    if (*list)
        (*list)->prev = slab;
    *list = slab;
}

static void list_unlink(struct slab **list, struct slab *slab)
{
    if (slab->prev)
        slab->prev->next = slab->next;
    else
        *list = slab->next;
    if (slab->next)
        slab->next->prev = slab->prev;
    slab->next = NULL;
    slab->prev = NULL;
}

static struct slab *slab_grow(struct slab_cache *c)
{
    struct page *page = alloc_pages(c->order, MIGRATE_UNMOVABLE);
    struct slab *slab;

    if (!page)
        return NULL;
    slab = (struct slab *)page_address(page);
    slab->cache = c;
    slab->next = NULL;
    slab->prev = NULL;
    slab->order = c->order;
    slab->total = c->objects_per_slab;
    for (u32 i = 0; i < (1u << c->order); i++) {
        page[i].flags &= ~PAGE_FLAG_BUDDY;
        page[i].flags |= PAGE_FLAG_SLAB;
        page[i].private = slab;
    }
    slab_build_freelist(slab);
    c->objects += slab->total;
    c->bytes += (u64)slab->total * c->obj_size;
    return slab;
}

static void slab_init_cache(struct slab_cache *c, usize size)
{
    c->name = "slab";
    c->obj_size = ALIGN(size, 16);
    c->order = 0;
    for (;;) {
        u64 span = PAGE_SIZE << c->order;
        u32 per = (u32)((span - SLAB_HDR_ALIGN) / c->obj_size);

        if (per >= 1 && per <= SLAB_ALLOC_WORDS * 32 &&
            (u64)per * c->obj_size + SLAB_HDR_ALIGN <= span) {
            c->objects_per_slab = per;
            break;
        }
        c->order++;
        if (c->order > MAX_ORDER)
            panic("slab: object size %lu does not fit in max order", (u64)size);
    }
    c->partial = NULL;
    c->full = NULL;
    c->objects = 0;
    c->bytes = 0;
    c->alloc_count = 0;
    c->free_count = 0;
    spin_init(&c->lock, "slab");
}

void slab_init(void)
{
    for (u32 i = 0; i < SLAB_SIZES; i++)
        slab_init_cache(&caches[i], cache_sizes[i]);
    slab_ready = true;
}

static struct slab_cache *cache_for_size(usize size)
{
    for (u32 i = 0; i < SLAB_SIZES; i++) {
        if (size <= caches[i].obj_size)
            return &caches[i];
    }
    return NULL;
}

static void *large_alloc(usize size)
{
    u32 order = 0;
    struct page *page;
    struct large_alloc *hdr;
    u8 *payload;
    usize requested = size;

    if (size > (PAGE_SIZE << MAX_ORDER) - sizeof(struct large_alloc))
        return NULL;
    size += sizeof(struct large_alloc);
    while (order < MAX_ORDER && (PAGE_SIZE << order) < size)
        order++;
    page = alloc_pages(order, MIGRATE_UNMOVABLE);
    if (!page)
        return NULL;
    for (u32 i = 0; i < (1u << order); i++) {
        page[i].flags &= ~PAGE_FLAG_BUDDY;
        page[i].flags |= PAGE_FLAG_LARGE;
        page[i].private = page;
    }
    hdr = (struct large_alloc *)page_address(page);
    hdr->magic = LARGE_MAGIC;
    hdr->order = order;
    payload = (u8 *)hdr + sizeof(struct large_alloc);
    memset(payload, 0, requested);
    return payload;
}

void *kmalloc(usize size)
{
    struct slab_cache *c;
    struct slab *slab;
    void *obj;
    u64 flags;

    if (size == 0)
        size = 1;
    if (!slab_ready)
        slab_init();
    c = cache_for_size(size);
    if (!c)
        return large_alloc(size);

    flags = spin_lock_irqsave(&c->lock);
    slab = c->partial;
    if (!slab) {
        slab = slab_grow(c);
        if (!slab) {
            spin_unlock_irqrestore(&c->lock, flags);
            return NULL;
        }
        list_link(&c->partial, slab);
    }
    u32 idx = slab->free_head;
    u8 *data = slab_data(slab);

    if (idx >= slab->total || (slab->allocated[idx / 32] & (1u << (idx % 32))))
        panic("slab: corrupt free list");
    u32 *link = (u32 *)(data + (usize)idx * c->obj_size);

    slab->allocated[idx / 32] |= 1u << (idx % 32);
    slab->free_head = *link;
    slab->in_use++;
    obj = link;
    if (slab->in_use == slab->total) {
        list_unlink(&c->partial, slab);
        list_link(&c->full, slab);
    }
    c->alloc_count++;
    spin_unlock_irqrestore(&c->lock, flags);
    memset(obj, 0, c->obj_size);
    return obj;
}

void *kzalloc(usize size)
{
    void *p = kmalloc(size);

    if (p && size)
        memset(p, 0, size);
    return p;
}

void *kmalloc_aligned(usize size, usize align)
{
    usize total;
    void *raw;
    u64 addr, aligned;

    if (align <= 16)
        return kmalloc(size);
    if ((align & (align - 1)) || align > ~(usize)0 - sizeof(struct aligned_alloc) ||
        size > ~(usize)0 - align - sizeof(struct aligned_alloc))
        return NULL;
    total = size + align + sizeof(struct aligned_alloc);
    raw = kmalloc(total);
    if (!raw)
        return NULL;
    addr = (u64)(uintptr_t)raw;
    aligned = ALIGN(addr + sizeof(struct aligned_alloc), align);
    struct aligned_alloc *hdr = (struct aligned_alloc *)(aligned - sizeof(*hdr));

    hdr->magic = ALIGNED_MAGIC;
    hdr->raw = raw;
    return (void *)aligned;
}

static struct page *page_of(void *ptr)
{
    u64 phys = __pa(ptr);

    if (phys >= (1ull << 40))
        return NULL;
    return pfn_to_page(phys >> PAGE_SHIFT);
}

void kfree(void *ptr)
{
    struct page *page;
    struct slab *slab;
    struct slab_cache *c;
    u64 flags;
    struct aligned_alloc *aligned;
    struct page *header_page;
    void *raw;

    if (!ptr)
        return;
    page = page_of(ptr);
    if (!page || (page->flags & PAGE_FLAG_RESERVED))
        return;
    if (page->flags & PAGE_FLAG_LARGE) {
        struct page *head = page->private;

        if (head && ptr == (u8 *)page_address(head) + sizeof(struct large_alloc))
            goto free_direct;
    } else if (page->flags & PAGE_FLAG_SLAB) {
        struct slab *owner = page->private;

        if (owner && owner->cache && (uintptr_t)ptr >= (uintptr_t)slab_data(owner)) {
            usize offset = (uintptr_t)ptr - (uintptr_t)slab_data(owner);

            if (offset % owner->cache->obj_size == 0 &&
                offset / owner->cache->obj_size < owner->total)
                goto free_direct;
        }
    }
    header_page = (uintptr_t)ptr >= sizeof(struct aligned_alloc) ?
                  page_of((u8 *)ptr - sizeof(struct aligned_alloc)) : NULL;
    if (header_page && (header_page == page ||
        ((header_page->flags & page->flags & (PAGE_FLAG_SLAB | PAGE_FLAG_LARGE)) &&
         header_page->private == page->private))) {
        aligned = (struct aligned_alloc *)((u8 *)ptr - sizeof(*aligned));
        if (aligned->magic == ALIGNED_MAGIC && aligned->raw &&
            (uintptr_t)aligned->raw < (uintptr_t)ptr &&
            page_of(aligned->raw) &&
            page_of(aligned->raw)->private == page->private) {
            raw = aligned->raw;
            aligned->magic = 0;
            kfree(raw);
            return;
        }
    }
free_direct:
    if (page->flags & PAGE_FLAG_LARGE) {
        struct page *head = (struct page *)page->private;
        struct large_alloc *hdr;
        u32 order;

        if (!head)
            return;
        hdr = (struct large_alloc *)page_address(head);
        if (hdr->magic != LARGE_MAGIC || hdr->order > MAX_ORDER ||
            ptr != (void *)((u8 *)hdr + sizeof(*hdr)))
            return;
        order = hdr->order;
        for (u32 i = 0; i < (1u << order); i++) {
            head[i].flags &= ~PAGE_FLAG_LARGE;
            head[i].private = NULL;
        }
        free_pages(head, order);
        return;
    }
    if (!(page->flags & PAGE_FLAG_SLAB))
        return;
    slab = (struct slab *)page->private;
    if (!slab || !slab->cache)
        return;
    c = slab->cache;
    u64 off = (u64)(uintptr_t)ptr - (u64)(uintptr_t)slab_data(slab);
    if (off % c->obj_size != 0)
        return;
    u32 idx = (u32)(off / c->obj_size);
    if (idx >= slab->total)
        return;

    flags = spin_lock_irqsave(&c->lock);
    u8 *data = slab_data(slab);
    u32 *link = (u32 *)(data + (usize)idx * c->obj_size);

    if (!(slab->allocated[idx / 32] & (1u << (idx % 32))))
        panic("slab: double free");
    slab->allocated[idx / 32] &= ~(1u << (idx % 32));
    memset(link, 0xA5, c->obj_size);
    *link = slab->free_head;
    slab->free_head = idx;
    slab->in_use--;
    if (slab->in_use + 1 == slab->total) {
        list_unlink(&c->full, slab);
        list_link(&c->partial, slab);
    }
    c->free_count++;
    spin_unlock_irqrestore(&c->lock, flags);
}

usize ksize(void *ptr)
{
    struct page *page;
    struct slab *slab;

    if (!ptr)
        return 0;
    page = page_of(ptr);
    if (!page || (page->flags & (PAGE_FLAG_RESERVED | PAGE_FLAG_BUDDY)))
        return 0;
    if (page->flags & PAGE_FLAG_LARGE) {
        struct page *head = page->private;
        struct large_alloc *hdr;

        if (!head)
            return 0;
        hdr = (struct large_alloc *)page_address(head);
        if (hdr->magic != LARGE_MAGIC || hdr->order > MAX_ORDER ||
            ptr != (void *)((u8 *)hdr + sizeof(*hdr)))
            return 0;
        return (PAGE_SIZE << hdr->order) - sizeof(*hdr);
    }
    if (!(page->flags & PAGE_FLAG_SLAB))
        return 0;
    slab = page->private;
    if (!slab || !slab->cache)
        return 0;
    return slab->cache->obj_size;
}

void slab_get_stats(u64 *objects, u64 *bytes)
{
    u64 o = 0, b = 0;

    for (u32 i = 0; i < SLAB_SIZES; i++) {
        o += caches[i].objects;
        b += caches[i].bytes;
    }
    if (objects)
        *objects = o;
    if (bytes)
        *bytes = b;
}

bool slab_test_live_allocations(usize size, u64 *count)
{
    struct slab_cache *c = cache_for_size(size);
    u64 flags;

    if (!c || !count)
        return false;
    flags = spin_lock_irqsave(&c->lock);
    *count = c->alloc_count - c->free_count;
    spin_unlock_irqrestore(&c->lock, flags);
    return true;
}

void *vmalloc(usize size)
{
    u32 order = 0;
    struct page *page;

    if (!size || size > (PAGE_SIZE << MAX_ORDER))
        return NULL;
    while ((PAGE_SIZE << order) < size)
        order++;
    page = alloc_pages(order, MIGRATE_UNMOVABLE);
    if (!page)
        return NULL;
    return page_address(page);
}

void vfree(void *addr)
{
    if (!addr)
        return;
    struct page *page = page_of(addr);

    if (page)
        free_pages(page, page->order);
}
