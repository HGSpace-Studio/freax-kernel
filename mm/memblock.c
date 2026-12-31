#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/compiler.h>
#include <freax/mm.h>
#include <freax/panic.h>
#include <asm/pgtable.h>
#include <asm/boot.h>
#include <boot.h>
#include <freax/panic.h>

#define MAX_MMAP_ENTRIES 256
#define MEMBLOCK_MAX 256

struct memblock {
    struct memblock_region regions[MEMBLOCK_MAX];
    u32 count;
};

static struct memblock memblk;

void mm_memblock_add(u64 base, u64 size, u32 type)
{
    if (size == 0)
        return;
    if (memblk.count >= MEMBLOCK_MAX)
        panic("memblock: region table full (%u entries)", MEMBLOCK_MAX);
    memblk.regions[memblk.count].base = base;
    memblk.regions[memblk.count].size = size;
    memblk.regions[memblk.count].type = type;
    memblk.count++;
}

void mm_memblock_build(void)
{
    const struct freax_tag_mmap *mmap = boot_find_tag(FREAX_TAG_MEMORY_MAP);

    memblk.count = 0;
    if (!mmap)
        return;
    u32 entries = mmap->entry_count;
    if (entries > MAX_MMAP_ENTRIES)
        entries = MAX_MMAP_ENTRIES;
    for (u32 i = 0; i < entries; i++) {
        const struct freax_mmap_entry *e = &mmap->entries[i];

        if (e->length == 0)
            continue;
        if (e->base + e->length < e->base)
            continue;
        mm_memblock_add(e->base, e->length, e->type);
    }
}

static bool range_overlaps(u64 base, u64 size, u64 rbase, u64 rsize)
{
    return base < rbase + rsize && rbase < base + size;
}

bool mm_range_reserved(u64 base, u64 size)
{
    for (u32 i = 0; i < memblk.count; i++) {
        const struct memblock_region *r = &memblk.regions[i];

        if (r->type == FREAX_MMAP_AVAILABLE)
            continue;
        if (range_overlaps(base, size, r->base, r->size))
            return true;
    }
    return false;
}

bool mm_range_available(u64 base, u64 size)
{
    for (u32 i = 0; i < memblk.count; i++) {
        const struct memblock_region *r = &memblk.regions[i];

        if (r->type != FREAX_MMAP_AVAILABLE)
            continue;
        if (base >= r->base && base + size <= r->base + r->size)
            return true;
    }
    return false;
}

u32 mm_memblock_count(void)
{
    return memblk.count;
}

const struct memblock_region *mm_memblock_region(u32 idx)
{
    if (idx >= memblk.count)
        return NULL;
    return &memblk.regions[idx];
}

u64 mm_boot_memory_limit(void)
{
    u64 limit = 0;

    for (u32 i = 0; i < memblk.count; i++) {
        const struct memblock_region *r = &memblk.regions[i];

        if (r->type != FREAX_MMAP_AVAILABLE)
            continue;
        u64 end = r->base + r->size;
        if (end > limit && end <= (1ull << 46))
            limit = end;
    }
    return limit;
}

void mm_memblock_dump(void)
{
    pr_info("memory map: %u regions\n", memblk.count);
    for (u32 i = 0; i < memblk.count; i++) {
        const struct memblock_region *r = &memblk.regions[i];

        pr_debug("  [%016lx-%016lx] type %u\n", r->base, r->base + r->size, r->type);
    }
}
