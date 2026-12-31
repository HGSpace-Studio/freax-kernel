#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/compiler.h>
#include <freax/mm.h>
#include <freax/panic.h>
#include <freax/spinlock.h>
#include <asm/pgtable.h>
#include <asm/boot.h>
#include <boot.h>

#define MAX_PHYS_MEM  (1ull << 40)
#define MAX_PAGES     (MAX_PHYS_MEM >> PAGE_SHIFT)
#define ZONE_DMA_END   0x1000000ull
#define ZONE_DMA32_END 0x100000000ull
#define PAGE_STRUCT_SIZE 64ull

extern char _kernel_start[];
extern char _kernel_end[];

static struct page *page_array;
static u64 page_array_start_pfn;
static u64 page_array_end_pfn;
static u64 page_array_pages;
static u64 max_pfn;
static struct zone zones[ZONE_COUNT];
static struct spinlock mm_lock = SPINLOCK_INITIALIZER("mm");
static struct meminfo info;
static bool mm_ready;
/* 契约（锁）：mm_lock 保护三个 zone 的 free_area 链表、zone 计数与 info.free_bytes；
 * 嵌套顺序为 slab cache 锁（外层）-> mm_lock（内层），mm 代码内部不得回头取 slab 锁。
 * 分配/释放期间关闭本地中断，因为 IRQ 路径可能同样申请页。
 */
static struct meminfo meminfo_snapshot;

void mm_get_info(struct meminfo *info)
{
    *info = meminfo_snapshot;
}


u64 mm_total_pages(void)
{
    return max_pfn;
}

struct page *pfn_to_page(u64 pfn)
{
    if (pfn >= max_pfn)
        return NULL;
    return &page_array[pfn];
}

u64 page_to_pfn(struct page *page)
{
    return (u64)(page - page_array);
}

void *page_address(struct page *page)
{
    if (!page)
        return NULL;
    return __va(page_to_pfn(page) << PAGE_SHIFT);
}

struct zone *mm_zone(enum zone_type type)
{
    if (type >= ZONE_COUNT)
        return NULL;
    return &zones[type];
}

static void zone_init(enum zone_type type, const char *name, u64 start, u64 end)
{
    struct zone *z = &zones[type];

    z->name = name;
    z->start_pfn = start >> PAGE_SHIFT;
    z->end_pfn = end >> PAGE_SHIFT;
    z->spanned_pages = z->end_pfn - z->start_pfn;
    z->present_pages = 0;
    z->managed_pages = 0;
    z->free_pages = 0;
    for (u32 o = 0; o <= MAX_ORDER; o++) {
        for (u32 m = 0; m < MIGRATE_TYPES; m++)
            list_init(&z->free_area[o].free_list[m]);
        z->free_area[o].nr_free = 0;
    }
}

static enum zone_type pfn_zone(u64 pfn)
{
    u64 addr = pfn << PAGE_SHIFT;

    if (addr < ZONE_DMA_END)
        return ZONE_DMA;
    if (addr < ZONE_DMA32_END)
        return ZONE_DMA32;
    return ZONE_NORMAL;
}

static void page_allocator_reserve_boot(void)
{
    u64 start = (u64)(uintptr_t)_kernel_start;
    u64 end = (u64)(uintptr_t)_kernel_end;

    start &= PAGE_MASK;
    end = ALIGN(end, PAGE_SIZE);
    if (start < DIRECT_MAP_BASE || end <= start)
        return;
    u64 phys_start = start - KERNEL_BASE;
    u64 phys_end = end - KERNEL_BASE;

    for (u64 pfn = phys_start >> PAGE_SHIFT; pfn < (phys_end >> PAGE_SHIFT); pfn++) {
        if (pfn < max_pfn)
            page_array[pfn].flags |= PAGE_FLAG_RESERVED;
    }
    info.reserved_bytes += phys_end - phys_start;
    info.boot_bytes += phys_end - phys_start;
}

static void reserve_bootloader_ranges(void)
{
    for (u32 i = 0; i < mm_memblock_count(); i++) {
        const struct memblock_region *r = mm_memblock_region(i);

        if (r->type != FREAX_MMAP_BOOTLOADER)
            continue;
        u64 start_pfn = r->base >> PAGE_SHIFT;
        u64 end_pfn = DIV_ROUND_UP(r->base + r->size, PAGE_SIZE);

        for (u64 pfn = start_pfn; pfn < end_pfn && pfn < max_pfn; pfn++)
            page_array[pfn].flags |= PAGE_FLAG_RESERVED;
        info.reserved_bytes += r->size;
    }
}

static void free_region(u64 base, u64 size)
{
    u64 start_pfn = DIV_ROUND_UP(base, PAGE_SIZE);
    u64 end_pfn = (base + size) / PAGE_SIZE;

    while (start_pfn < end_pfn) {
        u32 order = 0;

        if (page_array[start_pfn].flags & PAGE_FLAG_RESERVED) {
            start_pfn++;
            continue;
        }
        while (order + 1 <= MAX_ORDER) {
            u64 block = 1ull << (order + 1);

            if ((start_pfn & (block - 1)) != 0)
                break;
            if (start_pfn + block > end_pfn)
                break;
            bool ok = true;
            for (u64 i = 0; i < block; i++) {
                if (page_array[start_pfn + i].flags & PAGE_FLAG_RESERVED) {
                    ok = false;
                    break;
                }
            }
            if (!ok)
                break;
            order++;
        }
        struct page *page = &page_array[start_pfn];
        struct zone *z = &zones[pfn_zone(start_pfn)];

        page->order = order;
        page->flags = PAGE_FLAG_BUDDY | PAGE_FLAG_HEAD;
        page->refcount = 0;
        page->migratetype = MIGRATE_UNMOVABLE;
        page->zone = (u32)pfn_zone(start_pfn);
        list_add_tail(&page->lru, &z->free_area[order].free_list[MIGRATE_UNMOVABLE]);
        z->free_area[order].nr_free++;
        z->free_pages += 1ull << order;
        start_pfn += 1ull << order;
    }
}

static void buddy_build(void)
{
    for (u32 i = 0; i < mm_memblock_count(); i++) {
        const struct memblock_region *r = mm_memblock_region(i);

        if (r->type != FREAX_MMAP_AVAILABLE)
            continue;
        free_region(r->base, r->size);
    }
}

static struct page *zone_alloc(u32 order, u32 migratetype, u32 zone_idx)
{
    struct zone *z = &zones[zone_idx];

    for (u32 o = order; o <= MAX_ORDER; o++) {
        for (u32 m = 0; m < MIGRATE_TYPES; m++) {
            u32 mt = (m + migratetype) % MIGRATE_TYPES;

            if (list_empty(&z->free_area[o].free_list[mt]))
                continue;
            struct page *page = list_first_entry(&z->free_area[o].free_list[mt],
                                                 struct page, lru);
            if (page_to_pfn(page) >= page_array_start_pfn &&
                page_to_pfn(page) < page_array_end_pfn)
                panic("buddy: handed out page-array page pfn=%lu", page_to_pfn(page));
            if (!page->lru.prev || !page->lru.next)
                panic("buddy: corrupted free list order=%u pfn=%lu", o,
                      page_to_pfn(page));
            list_del_init(&page->lru);
            z->free_area[o].nr_free--;
            z->free_pages -= 1ull << o;
            page->flags &= ~PAGE_FLAG_BUDDY;

            while (o > order) {
                o--;
                struct page *buddy = page + (1ull << o);

                buddy->order = o;
                buddy->flags = PAGE_FLAG_BUDDY | PAGE_FLAG_HEAD;
                buddy->refcount = 0;
                buddy->migratetype = (u32)mt;
                buddy->zone = zone_idx;
                list_add(&buddy->lru, &z->free_area[o].free_list[mt]);
                z->free_area[o].nr_free++;
                z->free_pages += 1ull << o;
            }
            page->order = order;
            page->refcount = 1;
            page->migratetype = mt;
            page->zone = zone_idx;
            info.free_bytes -= 1ull << (order + PAGE_SHIFT);
            return page;
        }
    }
    return NULL;
}

static void zone_free_merge(struct page *page, u32 order)
{
    struct zone *z = &zones[page->zone];

    if (page->flags & PAGE_FLAG_BUDDY)
        panic("buddy: double free pfn=%lu order=%u", page_to_pfn(page), order);
    if (page->zone >= ZONE_COUNT)
        panic("buddy: free page with invalid zone=%u pfn=%lu", page->zone, page_to_pfn(page));
    u32 mt = page->migratetype;
    u64 pfn = page_to_pfn(page);

    page->order = order;
    page->refcount = 0;
    page->flags = PAGE_FLAG_BUDDY | PAGE_FLAG_HEAD;
    z->free_pages += 1ull << order;
    info.free_bytes += 1ull << (order + PAGE_SHIFT);

    while (order < MAX_ORDER) {
        u64 buddy_pfn = pfn ^ (1ull << order);
        struct page *buddy;

        if (buddy_pfn >= max_pfn || buddy_pfn < z->start_pfn || buddy_pfn >= z->end_pfn)
            break;
        buddy = &page_array[buddy_pfn];
        if (!(buddy->flags & PAGE_FLAG_BUDDY) || buddy->order != order)
            break;
        if (buddy->migratetype != mt)
            break;
        list_del_init(&buddy->lru);
        z->free_area[order].nr_free--;
        z->free_pages -= 1ull << order;
        info.free_bytes -= 1ull << (order + PAGE_SHIFT);
        if (buddy_pfn < pfn) {
            page = buddy;
            pfn = buddy_pfn;
        }
        order++;
        page->order = order;
    }
    list_add_tail(&page->lru, &z->free_area[order].free_list[mt]);
    z->free_area[order].nr_free++;
}

struct page *alloc_pages(u32 order, u32 migratetype)
{
    struct page *page = NULL;
    u64 flags;

    if (order > MAX_ORDER)
        return NULL;
    if (!mm_ready) {
        for (u32 z = 0; z < ZONE_COUNT && !page; z++)
            page = zone_alloc(order, migratetype, z);
        return page;
    }
    flags = spin_lock_irqsave(&mm_lock);
    for (u32 z = 0; z < ZONE_COUNT; z++) {
        page = zone_alloc(order, migratetype, z);
        if (page)
            break;
    }
    spin_unlock_irqrestore(&mm_lock, flags);
    return page;
}

void free_pages(struct page *page, u32 order)
{
    u64 flags;

    if (!page || order > MAX_ORDER)
        return;
    if (!mm_ready) {
        zone_free_merge(page, order);
        return;
    }
    flags = spin_lock_irqsave(&mm_lock);
    zone_free_merge(page, order);
    spin_unlock_irqrestore(&mm_lock, flags);
}

struct page *alloc_page(u32 migratetype)
{
    return alloc_pages(0, migratetype);
}

void free_page(struct page *page)
{
    free_pages(page, 0);
}

struct page *phys_to_page(u64 pa)
{
    return pfn_to_page(pa >> PAGE_SHIFT);
}

void get_page(struct page *page)
{
    if (page)
        __atomic_add_fetch(&page->refcount, 1, __ATOMIC_ACQ_REL);
}

void put_page(struct page *page)
{
    if (!page)
        return;
    if (__atomic_sub_fetch(&page->refcount, 1, __ATOMIC_ACQ_REL) == 0)
        free_page(page);
}

struct page *alloc_zeroed_page(u32 migratetype)
{
    struct page *page = alloc_page(migratetype);

    if (page)
        memset(page_address(page), 0, PAGE_SIZE);
    return page;
}

void *alloc_pages_va(u32 order)
{
    struct page *page = alloc_pages(order, MIGRATE_UNMOVABLE);

    if (!page)
        return NULL;
    return page_address(page);
}

void free_pages_va(void *addr, u32 order)
{
    u64 phys = __pa(addr);
    struct page *page = pfn_to_page(phys >> PAGE_SHIFT);

    free_pages(page, order);
}

static u64 page_array_reserve(void)
{
    u64 need_bytes = DIV_ROUND_UP(max_pfn * PAGE_STRUCT_SIZE, PAGE_SIZE) << PAGE_SHIFT;

    for (u32 i = 0; i < mm_memblock_count(); i++) {
        const struct memblock_region *r = mm_memblock_region(i);
        u64 base;
        u64 end;

        if (r->type != FREAX_MMAP_AVAILABLE)
            continue;
        base = ALIGN(r->base, HUGE_PAGE_SIZE);
        end = r->base + r->size;
        while (base + need_bytes <= end) {
            u64 kstart = __pa_kernel(_kernel_start);
            u64 kend = __pa_kernel(_kernel_end);
            bool kernel_overlap = base < kend && kstart < base + need_bytes;

            if (!mm_range_reserved(base, need_bytes) && !kernel_overlap &&
                base >= 0x100000) {
                page_array = __va(base);
                page_array_pages = need_bytes >> PAGE_SHIFT;
                page_array_start_pfn = base >> PAGE_SHIFT;
                page_array_end_pfn = (base + need_bytes) >> PAGE_SHIFT;
                memset(page_array, 0, need_bytes);
                mm_memblock_add(base, need_bytes, FREAX_MMAP_BOOTLOADER);
                return base;
            }
            base += HUGE_PAGE_SIZE;
        }
    }
    return 0;
}

void buddy_validate(const char *where)
{
    for (u32 zi = 0; zi < ZONE_COUNT; zi++) {
        struct zone *z = &zones[zi];

        for (u32 o = 0; o <= MAX_ORDER; o++) {
            for (u32 mt = 0; mt < MIGRATE_TYPES; mt++) {
                struct list_head *head = &z->free_area[o].free_list[mt];
                struct list_head *pos = head->next;
                u32 guard = 0;

                while (pos != head) {
                    if (!pos || guard++ > 100000)
                        panic("buddy: %s broken list zone=%u order=%u mt=%u",
                              where, zi, o, mt);
                    struct page *p = container_of(pos, struct page, lru);

                    if (page_to_pfn(p) >= max_pfn)
                        panic("buddy: %s out-of-range node zone=%u order=%u pfn=%lu",
                              where, zi, o, page_to_pfn(p));
                    if (!p->lru.next || !p->lru.prev)
                        panic("buddy: %s null link zone=%u order=%u pfn=%lu",
                              where, zi, o, page_to_pfn(p));
                    pos = pos->next;
                }
            }
        }
    }
}

bool page_is_buddy_free(struct page *page)
{
    struct zone *z;
    bool found = false;
    u64 flags;

    if (!page || page->zone >= ZONE_COUNT)
        return false;
    flags = spin_lock_irqsave(&mm_lock);
    z = &zones[page->zone];
    for (u32 order = 0; order <= MAX_ORDER && !found; order++) {
        for (u32 mt = 0; mt < MIGRATE_TYPES && !found; mt++) {
            struct page *head;

            list_for_each_entry(head, &z->free_area[order].free_list[mt], lru) {
                u64 pfn = page_to_pfn(page);
                u64 start = page_to_pfn(head);

                if (pfn >= start && pfn < start + (1ull << order)) {
                    found = true;
                    break;
                }
            }
        }
    }
    spin_unlock_irqrestore(&mm_lock, flags);
    return found;
}

void mm_dump_zones(void)
{
    for (u32 i = 0; i < ZONE_COUNT; i++) {
        struct zone *z = &zones[i];

        pr_info("zone %-6s pfn %lx-%lx present %lu free %lu\n", z->name,
                z->start_pfn, z->end_pfn, z->present_pages, z->free_pages);
    }
}

void mm_init(void)
{
    u64 limit;

    mm_memblock_build();
    limit = mm_boot_memory_limit();
    if (limit > MAX_PHYS_MEM)
        limit = MAX_PHYS_MEM;
    max_pfn = limit >> PAGE_SHIFT;
    if (max_pfn == 0)
        panic("no usable memory reported by bootloader");
    pr_debug("mm: regions=%u limit=%lx pfn=%lu\n", mm_memblock_count(), limit, max_pfn);

    zone_init(ZONE_DMA, "DMA", 0, ZONE_DMA_END);
    zone_init(ZONE_DMA32, "DMA32", ZONE_DMA_END, ZONE_DMA32_END);
    zone_init(ZONE_NORMAL, "Normal", ZONE_DMA32_END, limit);

    if (page_array_reserve() == 0) {
        mm_memblock_dump();
        panic("cannot reserve page array (%lu pages)", max_pfn);
    }

    for (u32 i = 0; i < ZONE_COUNT; i++) {
        struct zone *z = &zones[i];

        z->present_pages = z->spanned_pages;
        z->managed_pages = z->spanned_pages;
    }

    page_allocator_reserve_boot();
    reserve_bootloader_ranges();
    buddy_build();
    mm_ready = true;

    info.total_bytes = limit;
    info.usable_bytes = 0;
    info.free_bytes = 0;
    for (u32 i = 0; i < ZONE_COUNT; i++)
        info.free_bytes += zones[i].free_pages << PAGE_SHIFT;
    for (u32 i = 0; i < mm_memblock_count(); i++) {
        const struct memblock_region *r = mm_memblock_region(i);

        if (r->type == FREAX_MMAP_AVAILABLE)
            info.usable_bytes += r->size;
    }
    meminfo_snapshot = info;
    buddy_validate("boot");
    pr_info("memory: %lu MiB total, %lu MiB usable, %lu MiB free\n",
            info.total_bytes >> 20, info.usable_bytes >> 20, info.free_bytes >> 20);
}
