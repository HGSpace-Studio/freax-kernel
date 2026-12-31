#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/mm.h>
#include <freax/spinlock.h>

#define PCACHE_SLOTS 256

struct pcache_entry {
    u64 key;
    struct page *page;
    u64 tick;
    u32 used;
};

static struct pcache_entry cache[PCACHE_SLOTS];
static struct spinlock pcache_lock = SPINLOCK_INITIALIZER("pcache");
static u64 pcache_clock;
static u64 pcache_hits;
static u64 pcache_misses;

static struct pcache_entry *find_slot(u64 key)
{
    for (u32 i = 0; i < PCACHE_SLOTS; i++)
        if (cache[i].used && cache[i].key == key)
            return &cache[i];
    return NULL;
}

static struct pcache_entry *free_slot(void)
{
    struct pcache_entry *victim = NULL;

    for (u32 i = 0; i < PCACHE_SLOTS; i++) {
        if (!cache[i].used)
            return &cache[i];
        if (!victim || cache[i].tick < victim->tick)
            victim = &cache[i];
    }
    return victim;
}

struct page *page_cache_lookup(u64 key)
{
    struct pcache_entry *e;
    struct page *page;
    u64 flags = spin_lock_irqsave(&pcache_lock);

    e = find_slot(key);
    if (e) {
        e->tick = ++pcache_clock;
        pcache_hits++;
        page = e->page;
        get_page(page);
        spin_unlock_irqrestore(&pcache_lock, flags);
        return page;
    }
    pcache_misses++;
    spin_unlock_irqrestore(&pcache_lock, flags);
    return NULL;
}

void page_cache_insert(u64 key, struct page *page)
{
    struct pcache_entry *e;
    struct page *old = NULL;
    u64 flags;

    if (!page)
        return;
    flags = spin_lock_irqsave(&pcache_lock);
    e = find_slot(key);
    if (e) {
        e->tick = ++pcache_clock;
        spin_unlock_irqrestore(&pcache_lock, flags);
        return;
    }
    e = free_slot();
    if (!e) {
        spin_unlock_irqrestore(&pcache_lock, flags);
        return;
    }
    if (e->used)
        old = e->page;
    get_page(page);
    e->key = key;
    e->page = page;
    e->tick = ++pcache_clock;
    e->used = 1;
    spin_unlock_irqrestore(&pcache_lock, flags);
    if (old)
        put_page(old);
}

void page_cache_drop_id(u32 id)
{
    u64 base = 0xE200000000000000ull | ((u64)id << 32);
    u64 flags = spin_lock_irqsave(&pcache_lock);

    for (u32 i = 0; i < PCACHE_SLOTS; i++) {
        struct pcache_entry *e = &cache[i];

        if (!e->used || (e->key & 0xFFFF000000000000ull) != 0xE200000000000000ull)
            continue;
        if ((e->key & 0xFFFFFFFF00000000ull) != (base & 0xFFFFFFFF00000000ull))
            continue;
        e->used = 0;
        e->key = 0;
        e->page = NULL;
    }
    spin_unlock_irqrestore(&pcache_lock, flags);
}

void page_cache_invalidate(u64 key)
{
    struct pcache_entry *e;
    struct page *old = NULL;
    u64 flags = spin_lock_irqsave(&pcache_lock);

    e = find_slot(key);
    if (e) {
        old = e->page;
        e->used = 0;
        e->page = NULL;
    }
    spin_unlock_irqrestore(&pcache_lock, flags);
    if (old)
        put_page(old);
}

void page_cache_stats(u64 *hits, u64 *misses, u32 *entries)
{
    u32 n = 0;
    u64 flags = spin_lock_irqsave(&pcache_lock);

    for (u32 i = 0; i < PCACHE_SLOTS; i++)
        if (cache[i].used)
            n++;
    if (hits)
        *hits = pcache_hits;
    if (misses)
        *misses = pcache_misses;
    if (entries)
        *entries = n;
    spin_unlock_irqrestore(&pcache_lock, flags);
}


#define FCACHE_SLOTS 524288u
#define FCACHE_PROBE 4u
#define FCACHE_MASK  (FCACHE_SLOTS - 1u)

struct fcache_entry {
    u64 key;
    struct page *page;
    u64 tick;
};

static struct fcache_entry fcache[FCACHE_SLOTS];
static struct spinlock fcache_lock = SPINLOCK_INITIALIZER("fcache");
static u64 fcache_clock;

u64 file_page_cache_key(const char *path, u64 offset)
{
    u64 h = 1469598103934665603ull;
    const unsigned char *p = (const unsigned char *)path;

    while (p && *p) {
        h ^= (u64)*p++;
        h *= 1099511628211ull;
    }
    h ^= offset >> 12;
    h *= 1099511628211ull;
    h ^= h >> 29;
    return h;
}

static u32 fcache_base(u64 key)
{
    return (u32)((key ^ (key >> 32)) & FCACHE_MASK);
}

struct page *file_page_cache_lookup(u64 key)
{
    u32 base = fcache_base(key);
    struct page *page = NULL;
    u64 flags = spin_lock_irqsave(&fcache_lock);

    for (u32 p = 0; p < FCACHE_PROBE; p++) {
        struct fcache_entry *e = &fcache[(base + p) & FCACHE_MASK];

        if (!e->page)
            break;
        if (e->key == key) {
            e->tick = ++fcache_clock;
            page = e->page;
            get_page(page);
            break;
        }
    }
    spin_unlock_irqrestore(&fcache_lock, flags);
    return page;
}

void file_page_cache_insert(u64 key, struct page *page)
{
    u32 base = fcache_base(key);
    struct fcache_entry *victim = NULL;
    struct page *old = NULL;
    bool same = false;
    u64 flags;

    if (!page)
        return;
    get_page(page);
    flags = spin_lock_irqsave(&fcache_lock);
    for (u32 p = 0; p < FCACHE_PROBE; p++) {
        struct fcache_entry *e = &fcache[(base + p) & FCACHE_MASK];

        if (e->page && e->key == key) {
            e->tick = ++fcache_clock;
            same = true;
            break;
        }
        if (!e->page) {
            victim = e;
            break;
        }
        if (!victim || e->tick < victim->tick)
            victim = e;
    }
    if (!same && victim) {
        old = victim->page;
        victim->key = key;
        victim->page = page;
        victim->tick = ++fcache_clock;
    }
    spin_unlock_irqrestore(&fcache_lock, flags);
    if (same) {
        put_page(page);
        return;
    }
    if (!victim) {
        put_page(page);
        return;
    }
    if (old && old != page)
        put_page(old);
}
