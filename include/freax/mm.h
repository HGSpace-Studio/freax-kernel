#ifndef FREAX_MM_H
#define FREAX_MM_H

#include <freax/types.h>
#include <freax/list.h>

#define PAGE_SHIFT 12
#define PAGE_SIZE  4096ull
#define PAGE_MASK  0xFFFFFFFFFFFFF000ull

#define MAX_ORDER 10

enum zone_type {
    ZONE_DMA = 0,
    ZONE_DMA32 = 1,
    ZONE_NORMAL = 2,
    ZONE_COUNT = 3
};

enum migratetype {
    MIGRATE_UNMOVABLE = 0,
    MIGRATE_RECLAIMABLE = 1,
    MIGRATE_MOVABLE = 2,
    MIGRATE_TYPES = 3
};

struct page {
    struct list_head lru;
    u64 flags;
    u32 refcount;
    u32 order;
    u32 zone;
    u32 migratetype;
    void *private;
    u64 index;
};

#define PAGE_FLAG_BUDDY    (1ull << 0)
#define PAGE_FLAG_SLAB     (1ull << 1)
#define PAGE_FLAG_RESERVED (1ull << 2)
#define PAGE_FLAG_HEAD     (1ull << 3)
#define PAGE_FLAG_LARGE    (1ull << 4)

struct free_area {
    struct list_head free_list[MIGRATE_TYPES];
    u64 nr_free;
};

struct zone {
    const char *name;
    u64 start_pfn;
    u64 end_pfn;
    u64 spanned_pages;
    u64 present_pages;
    u64 managed_pages;
    u64 free_pages;
    struct free_area free_area[MAX_ORDER + 1];
};

struct meminfo {
    u64 total_bytes;
    u64 usable_bytes;
    u64 free_bytes;
    u64 reserved_bytes;
    u64 boot_bytes;
};

void mm_init(void);
struct page *pfn_to_page(u64 pfn);
u64 page_to_pfn(struct page *page);
void *page_address(struct page *page);
struct page *alloc_pages(u32 order, u32 migratetype);
void free_pages(struct page *page, u32 order);
struct page *alloc_page(u32 migratetype);
void free_page(struct page *page);
struct page *alloc_zeroed_page(u32 migratetype);
void *alloc_pages_va(u32 order);
void free_pages_va(void *addr, u32 order);
void mm_get_info(struct meminfo *info);
void mm_dump_zones(void);
void buddy_validate(const char *where);
bool page_is_buddy_free(struct page *page);
u64 mm_total_pages(void);
struct zone *mm_zone(enum zone_type type);
void mm_memblock_add(u64 base, u64 size, u32 type);
void mm_memblock_build(void);

struct memblock_region {
    u64 base;
    u64 size;
    u32 type;
};

u32 mm_memblock_count(void);
const struct memblock_region *mm_memblock_region(u32 idx);
bool mm_range_reserved(u64 base, u64 size);
bool mm_range_available(u64 base, u64 size);
void mm_memblock_dump(void);
u64 mm_boot_memory_limit(void);

void *kmalloc(usize size);
void *kzalloc(usize size);
void *kmalloc_aligned(usize size, usize align);
void kfree(void *ptr);
usize ksize(void *ptr);
void slab_init(void);
void slab_get_stats(u64 *objects, u64 *bytes);
bool slab_test_live_allocations(usize size, u64 *count);

struct page *phys_to_page(u64 pa);
void get_page(struct page *page);
void put_page(struct page *page);

int copy_to_user(void *uaddr, const void *kaddr, usize len);
int copy_from_user(void *kaddr, const void *uaddr, usize len);

struct page *page_cache_lookup(u64 key);
void page_cache_insert(u64 key, struct page *page);
void page_cache_invalidate(u64 key);
void page_cache_drop_id(u32 id);
void page_cache_stats(u64 *hits, u64 *misses, u32 *entries);

/* Shared cache of read-only file-backed user pages (executables/libraries). */
struct page *file_page_cache_lookup(u64 key);
void file_page_cache_insert(u64 key, struct page *page);
u64 file_page_cache_key(const char *path, u64 offset);

void *vmalloc(usize size);
void vfree(void *addr);

#endif
