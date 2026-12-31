#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/compiler.h>
#include <freax/mm.h>
#include <freax/printk.h>
#include <freax/panic.h>
#include <asm/pgtable.h>
#include <asm/boot.h>
#include <asm/cpu.h>
#include <asm/setup.h>
#include <asm/smp.h>
#include <freax/panic.h>
#include <boot.h>
#include <asm/smp.h>
#include <freax/module.h>

#define EARLY_POOL_PAGES 512

static u8 early_pool[EARLY_POOL_PAGES * PAGE_SIZE] __aligned(PAGE_SIZE);
static u64 early_pool_next;
static bool paging_ready;
static u64 kernel_cr3;
static u64 phys_limit;
static bool nx_enabled;
static u32 module_tables_ready;
static u32 module_split_alloc_fail_after;

extern char _text_start[];
extern char _text_end[];
extern char _rodata_start[];
extern char _rodata_end[];
extern char _data_start[];
extern char _data_end[];
extern char _bss_start[];
extern char _bss_end[];
extern char _kernel_start[];
extern char _kernel_end[];

static u64 alloc_table(void)
{
    u64 addr;

    if (early_pool_next >= sizeof(early_pool))
        panic("early page table pool exhausted");
    addr = (u64)(uintptr_t)&early_pool[early_pool_next];
    early_pool_next += PAGE_SIZE;
    memset((void *)(uintptr_t)addr, 0, PAGE_SIZE);
    return __pa_kernel((void *)(uintptr_t)addr);
}

/* 契约（页表与 TLB）：
 * 1. 写 PDE 前必须保证上级 PML4/PDPT 表项已置 PRESENT|WRITABLE，且表页已清零；
 * 2. alloc_table 返回物理地址，表内容通过直接映射访问（此时直接映射必须已存在）；
 * 3. 本文件建立的是全新地址空间，切换 CR3 即完成全表失效，选择整表 flush 而非
 *    逐条 invlpg，因为旧映射全部废弃；后续单页修改必须用 invlpg(addr)；
 * 4. 恒等映射在切换后不再保留，任何依赖低地址的代码必须在此之前完成。
 */
#define HUGE_PAGE_MASK_2M 0x000FFFFFFFE00000ull

static void map_huge(u64 pml4_phys, u64 va, u64 pa, u64 flags)
{
    u64 *pml4 = __va(pml4_phys);
    u64 *pdpt;
    u64 *pd;

    if (!(pml4[pml4_index(va)] & PTE_PRESENT)) {
        u64 t = alloc_table();

        pml4[pml4_index(va)] = t | PTE_PRESENT | PTE_WRITABLE;
    }
    pdpt = __va(pml4[pml4_index(va)] & PTE_ADDR_MASK);
    if (!(pdpt[pdpt_index(va)] & PTE_PRESENT)) {
        u64 t = alloc_table();

        pdpt[pdpt_index(va)] = t | PTE_PRESENT | PTE_WRITABLE;
    }
    pd = __va(pdpt[pdpt_index(va)] & PTE_ADDR_MASK);
    pd[pd_index(va)] = (pa & HUGE_PAGE_MASK_2M) | flags | PTE_PRESENT | PTE_HUGE;
}

static void map_small(u64 pml4_phys, u64 va, u64 pa, u64 flags)
{
    u64 *pml4 = __va(pml4_phys);

    if (!(pml4[pml4_index(va)] & PTE_PRESENT))
        pml4[pml4_index(va)] = alloc_table() | PTE_PRESENT | PTE_WRITABLE;
    u64 *pdpt = __va(pml4[pml4_index(va)] & PTE_ADDR_MASK);

    if (!(pdpt[pdpt_index(va)] & PTE_PRESENT))
        pdpt[pdpt_index(va)] = alloc_table() | PTE_PRESENT | PTE_WRITABLE;
    u64 *pd = __va(pdpt[pdpt_index(va)] & PTE_ADDR_MASK);

    if (!(pd[pd_index(va)] & PTE_PRESENT))
        pd[pd_index(va)] = alloc_table() | PTE_PRESENT | PTE_WRITABLE;
    if (pd[pd_index(va)] & PTE_HUGE)
        panic("paging: small mapping overlaps huge mapping");
    u64 *pt = __va(pd[pd_index(va)] & PTE_ADDR_MASK);

    pt[pt_index(va)] = (pa & PTE_ADDR_MASK) | flags | PTE_PRESENT;
}

static void map_direct(u64 pml4_phys, u64 limit)
{
    u64 end = ALIGN(limit, HUGE_PAGE_SIZE);
    u64 kernel_begin = __pa_kernel(_kernel_start);
    u64 kernel_end = __pa_kernel(_kernel_end);

    for (u64 pa = 0; pa < end; pa += HUGE_PAGE_SIZE) {
        if (pa < kernel_end && pa + HUGE_PAGE_SIZE > kernel_begin) {
            for (u64 p = pa; p < pa + HUGE_PAGE_SIZE; p += PAGE_SIZE) {
                u64 flags = PTE_WRITABLE | PTE_GLOBAL;
                u64 kva = KERNEL_BASE + p;

                if (p >= kernel_begin && p < kernel_end &&
                    kva < (u64)(uintptr_t)_data_start) {
                    flags &= ~PTE_WRITABLE;
                    if (nx_enabled)
                        flags |= PTE_NX;
                }
                map_small(pml4_phys, DIRECT_MAP_BASE + p, p, flags);
            }
        } else {
            map_huge(pml4_phys, DIRECT_MAP_BASE + pa, pa,
                     PTE_WRITABLE | PTE_GLOBAL);
        }
    }
}

static void map_kernel(u64 pml4_phys)
{
    const struct freax_tag_range *tag = boot_find_tag(FREAX_TAG_KERNEL_IMAGE);
    u64 start = (u64)(uintptr_t)_kernel_start;
    u64 end = (u64)(uintptr_t)_kernel_end;
    u64 link_phys = start - KERNEL_BASE;
    u64 phys_base = tag && tag->addr ? tag->addr : link_phys;

    if (phys_base != link_phys)
        panic("paging: kernel loaded at %lx, link base is %lx", phys_base, link_phys);
    start = ALIGN_DOWN(start, PAGE_SIZE);
    end = ALIGN(end, PAGE_SIZE);
    u64 phys = phys_base - ((u64)(uintptr_t)_kernel_start - start);

    for (u64 va = start; va < end; va += PAGE_SIZE, phys += PAGE_SIZE) {
        u64 flags = PTE_GLOBAL;

        if (va >= (u64)(uintptr_t)_data_start)
            flags |= PTE_WRITABLE;
        if (nx_enabled && va >= (u64)(uintptr_t)_text_end)
            flags |= PTE_NX;
        map_small(pml4_phys, va, phys, flags);
    }
}

void paging_init(void)
{
    u64 cr3 = alloc_table();
    u64 limit = 0;

    nx_enabled = arch_cpu_has_nx();
    if (!nx_enabled)
        panic("paging: NX required for kernel isolation");

    for (u32 i = 0; i < mm_memblock_count(); i++) {
        const struct memblock_region *r = mm_memblock_region(i);

        if (r->type != FREAX_MMAP_AVAILABLE)
            continue;
        u64 end = r->base + r->size;

        if (end > limit && end <= (1ull << 46))
            limit = end;
    }
    if (limit == 0)
        panic("paging: bootloader memory map is empty");
    if (limit < (1ull << 32))
        limit = 1ull << 32;
    phys_limit = limit;
    map_direct(cr3, limit);
    map_kernel(cr3);
    kernel_cr3 = cr3;
    write_cr3(cr3);
    pr_debug("paging: switched to %lx\n", cr3);
    paging_ready = true;
}

void paging_map_mmio(u64 phys, u64 len)
{
    u64 start, end;

    if (!paging_ready)
        panic("paging: mmio map before paging ready");
    if (!len)
        return;
    if (len > ~(u64)0 - phys)
        panic("paging: MMIO range overflow");
    start = ALIGN_DOWN(phys, HUGE_PAGE_SIZE);
    end = ALIGN(phys + len, HUGE_PAGE_SIZE);
    if (end == 0 || end <= start || (start < __pa_kernel(_kernel_end) &&
        end > __pa_kernel(_kernel_start)))
        panic("paging: MMIO overlaps protected kernel image");
    for (u64 pa = start; pa < end; pa += HUGE_PAGE_SIZE) {
        u64 entry = paging_leaf_flags(DIRECT_MAP_BASE + pa);

        if ((entry & PTE_PRESENT) && !(entry & PTE_HUGE))
            panic("paging: MMIO overlaps split direct mapping at %lx", pa);
    }
    for (u64 pa = start; pa < end; pa += HUGE_PAGE_SIZE) {
        u64 va = DIRECT_MAP_BASE + pa;

        map_huge(kernel_cr3, DIRECT_MAP_BASE + pa, pa,
                 PTE_WRITABLE | PTE_GLOBAL | PTE_PCD | PTE_PWT);
        if (smp_cpus_online() > 1 && irqs_enabled())
            smp_tlb_flush(va, pa, HUGE_PAGE_SIZE / PAGE_SIZE);
        else
            invlpg(va);
    }
}

/* Map a 2 MiB-aligned PCI memory BAR as write-combining via PAT entry 4.
 * PAT entry 4 is programmed to WC by cpu_pat_enable_wc() on every CPU. */
void paging_map_mmio_wc(u64 phys, u64 len)
{
    u64 start, end;

    if (!paging_ready)
        panic("paging: wc mmio map before paging ready");
    if (!len)
        return;
    if (len > ~(u64)0 - phys)
        panic("paging: WC MMIO range overflow");
    start = ALIGN_DOWN(phys, HUGE_PAGE_SIZE);
    end = ALIGN(phys + len, HUGE_PAGE_SIZE);
    if (end == 0 || end <= start || (start < __pa_kernel(_kernel_end) &&
        end > __pa_kernel(_kernel_start)))
        panic("paging: WC MMIO overlaps protected kernel image");
    for (u64 pa = start; pa < end; pa += HUGE_PAGE_SIZE) {
        u64 entry = paging_leaf_flags(DIRECT_MAP_BASE + pa);

        if ((entry & PTE_PRESENT) && !(entry & PTE_HUGE))
            panic("paging: WC MMIO overlaps split direct mapping at %lx", pa);
    }
    for (u64 pa = start; pa < end; pa += HUGE_PAGE_SIZE) {
        u64 va = DIRECT_MAP_BASE + pa;

        /* 2 MiB PDE bit 12 is PAT; PAT[4] is write-combining. */
        map_huge(kernel_cr3, va, pa,
                 PTE_WRITABLE | PTE_GLOBAL | (1ull << 12));
        if (smp_cpus_online() > 1 && irqs_enabled())
            smp_tlb_flush(va, pa, HUGE_PAGE_SIZE / PAGE_SIZE);
        else
            invlpg(va);
    }
}

u64 paging_kernel_cr3(void)
{
    return kernel_cr3;
}
u64 paging_phys_limit(void)
{
    return phys_limit;
}

bool paging_is_ready(void)
{
    return paging_ready;
}

u64 paging_leaf_flags(u64 va)
{
    u64 *pml4 = __va(read_cr3() & PTE_ADDR_MASK);
    u64 entry = pml4[pml4_index(va)];

    if (!(entry & PTE_PRESENT))
        return 0;
    u64 *pdpt = __va(entry & PTE_ADDR_MASK);
    entry = pdpt[pdpt_index(va)];
    if (!(entry & PTE_PRESENT))
        return 0;
    if (entry & PTE_HUGE)
        return entry;
    u64 *pd = __va(entry & PTE_ADDR_MASK);
    entry = pd[pd_index(va)];
    if (!(entry & PTE_PRESENT))
        return 0;
    if (entry & PTE_HUGE)
        return entry;
    u64 *pt = __va(entry & PTE_ADDR_MASK);
    return pt[pt_index(va)];
}

static u64 module_table_page(void)
{
    if (module_split_alloc_fail_after && --module_split_alloc_fail_after == 0)
        return 0;
    struct page *page = alloc_zeroed_page(MIGRATE_UNMOVABLE);

    return page ? __pa(page_address(page)) : 0;
}

void paging_module_test_fail_split_allocation(u32 number)
{
    module_split_alloc_fail_after = number;
}

static u64 *module_pt(u64 va)
{
    u64 *pml4 = __va(kernel_cr3);
    u64 *pdpt = __va(pml4[pml4_index(va)] & PTE_ADDR_MASK);
    u64 *pd = __va(pdpt[pdpt_index(va)] & PTE_ADDR_MASK);

    return __va(pd[pd_index(va)] & PTE_ADDR_MASK);
}

static bool module_prepare_tables(void)
{
    u64 *pml4 = __va(kernel_cr3);
    u64 *pdpt = __va(pml4[pml4_index(MODULE_VA_BASE)] & PTE_ADDR_MASK);
    u64 *pd;

    if (!(pdpt[pdpt_index(MODULE_VA_BASE)] & PTE_PRESENT)) {
        u64 phys = module_table_page();

        if (!phys)
            return false;
        pdpt[pdpt_index(MODULE_VA_BASE)] = phys | PTE_PRESENT | PTE_WRITABLE;
    }
    pd = __va(pdpt[pdpt_index(MODULE_VA_BASE)] & PTE_ADDR_MASK);
    while (module_tables_ready < MODULE_MAX * MODULE_VA_SLOT_SIZE / HUGE_PAGE_SIZE) {
        u64 phys = module_table_page();
        u64 addr = MODULE_VA_BASE + (u64)module_tables_ready * HUGE_PAGE_SIZE;

        if (!phys)
            return false;
        pd[pd_index(addr)] = phys | PTE_PRESENT | PTE_WRITABLE;
        module_tables_ready++;
    }
    return true;
}

struct module_split_table {
    u64 pa;
    u64 table_phys;
};

#define MODULE_SPLIT_MAX_TABLES (MODULE_VA_SLOT_SIZE / HUGE_PAGE_SIZE + 1)

static u64 *module_direct_pde(u64 pa)
{
    u64 va = DIRECT_MAP_BASE + pa;
    u64 *pml4 = __va(kernel_cr3);
    u64 *pdpt = __va(pml4[pml4_index(va)] & PTE_ADDR_MASK);
    u64 *pd = __va(pdpt[pdpt_index(va)] & PTE_ADDR_MASK);

    return &pd[pd_index(va)];
}

static void module_split_direct(u64 pa, u64 table_phys)
{
    u64 *entry = module_direct_pde(pa);
    u64 old = *entry;
    u64 *pt = __va(table_phys);

    for (u32 i = 0; i < PTRS_PER_PT; i++)
        pt[i] = ((pa & ~(HUGE_PAGE_SIZE - 1)) + (u64)i * PAGE_SIZE) |
                ((old & ~HUGE_PAGE_MASK_2M) & ~PTE_HUGE);
    pt[pt_index(DIRECT_MAP_BASE + pa)] |= PTE_NX;
    *entry = table_phys | PTE_PRESENT | PTE_WRITABLE;
}

static u64 *module_direct_pte(u64 pa)
{
    u64 va = DIRECT_MAP_BASE + pa;
    u64 *pml4 = __va(kernel_cr3);
    u64 *pdpt = __va(pml4[pml4_index(va)] & PTE_ADDR_MASK);
    u64 *pd = __va(pdpt[pdpt_index(va)] & PTE_ADDR_MASK);
    u64 *pt = __va(pd[pd_index(va)] & PTE_ADDR_MASK);

    return &pt[pt_index(va)];
}

bool paging_module_map(u64 va, struct page *page, u32 pages)
{
    u64 pa;
    struct module_split_table tables[MODULE_SPLIT_MAX_TABLES];
    u32 table_count = 0;

    if (!page || !pages || pages > MODULE_VA_SLOT_SIZE / PAGE_SIZE ||
        va < MODULE_VA_BASE ||
        va + (u64)pages * PAGE_SIZE > MODULE_VA_BASE + MODULE_MAX * MODULE_VA_SLOT_SIZE ||
        (va - MODULE_VA_BASE) % MODULE_VA_SLOT_SIZE)
        return false;
    pa = page_to_pfn(page) << PAGE_SHIFT;
    if (pa >= phys_limit || (u64)pages * PAGE_SIZE > phys_limit - pa ||
        !module_prepare_tables())
        return false;
    u64 end = pa + (u64)pages * PAGE_SIZE;

    for (u64 chunk = ALIGN_DOWN(pa, HUGE_PAGE_SIZE); chunk < end; chunk += HUGE_PAGE_SIZE) {
        u64 entry = *module_direct_pde(chunk);

        if (!(entry & PTE_PRESENT))
            goto fail_tables;
        if (entry & PTE_HUGE) {
            u64 phys;

            if (table_count >= MODULE_SPLIT_MAX_TABLES)
                goto fail_tables;
            phys = module_table_page();
            if (!phys)
                goto fail_tables;
            tables[table_count].pa = pa > chunk ? pa : chunk;
            tables[table_count].table_phys = phys;
            table_count++;
        }
    }
    for (u32 i = 0; i < table_count; i++)
        module_split_direct(tables[i].pa, tables[i].table_phys);
    for (u32 i = 0; i < pages; i++)
        *module_direct_pte(pa + (u64)i * PAGE_SIZE) |= PTE_NX;
    smp_tlb_flush(va, pa, pages);
    for (u32 i = 0; i < pages; i++) {
        u64 addr = va + (u64)i * PAGE_SIZE;

        module_pt(addr)[pt_index(addr)] = (pa + (u64)i * PAGE_SIZE) |
                                          PTE_PRESENT | PTE_WRITABLE | PTE_NX;
    }
    smp_tlb_flush(va, pa, pages);
    return true;
fail_tables:
    for (u32 i = 0; i < table_count; i++)
        free_page(phys_to_page(tables[i].table_phys));
    return false;
}


void paging_module_protect(u64 va, struct page *page, u32 pages,
                           const u64 *flags)
{
    u64 pa = page_to_pfn(page) << PAGE_SHIFT;

    for (u32 i = 0; i < pages; i++) {
        u64 addr = va + (u64)i * PAGE_SIZE;
        u64 *pte = &module_pt(addr)[pt_index(addr)];

        *pte = (*pte & ~PTE_WRITABLE) | PTE_NX;
    }
    smp_tlb_flush(va, pa, pages);
    for (u32 i = 0; i < pages; i++) {
        u64 phys = pa + (u64)i * PAGE_SIZE;
        u64 *direct = module_direct_pte(phys);

        *direct = (*direct & ~PTE_WRITABLE) | PTE_NX;
        if (flags[i] & PTE_WRITABLE)
            *direct |= PTE_WRITABLE;
    }
    smp_tlb_flush(va, pa, pages);
    for (u32 i = 0; i < pages; i++) {
        u64 addr = va + (u64)i * PAGE_SIZE;

        module_pt(addr)[pt_index(addr)] = (pa + (u64)i * PAGE_SIZE) |
                                          PTE_PRESENT | PTE_GLOBAL | flags[i];
    }
    smp_tlb_flush(va, pa, pages);
}

void paging_module_unmap(u64 va, struct page *page, u32 pages)
{
    u64 pa = page_to_pfn(page) << PAGE_SHIFT;

    for (u32 i = 0; i < pages; i++) {
        u64 addr = va + (u64)i * PAGE_SIZE;
        module_pt(addr)[pt_index(addr)] = 0;
    }
    smp_tlb_flush(va, pa, pages);
    for (u32 i = 0; i < pages; i++)
        *module_direct_pte(pa + (u64)i * PAGE_SIZE) |= PTE_WRITABLE | PTE_NX;
    smp_tlb_flush(va, pa, pages);
}

bool paging_range_mapped(u64 va, u64 len)
{
    u64 cr3 = read_cr3();
    u64 *pml4 = __va(cr3 & PTE_ADDR_MASK);

    for (u64 off = 0; off < len; off += PAGE_SIZE) {
        u64 addr = va + off;
        u64 *pdpt, *pd;

        if (!(pml4[pml4_index(addr)] & PTE_PRESENT))
            return false;
        pdpt = __va(pml4[pml4_index(addr)] & PTE_ADDR_MASK);
        if (!(pdpt[pdpt_index(addr)] & PTE_PRESENT))
            return false;
        if (pdpt[pdpt_index(addr)] & PTE_HUGE)
            continue;
        pd = __va(pdpt[pdpt_index(addr)] & PTE_ADDR_MASK);
        if (!(pd[pd_index(addr)] & PTE_PRESENT))
            return false;
        if (pd[pd_index(addr)] & PTE_HUGE)
            continue;
        u64 *pt = __va(pd[pd_index(addr)] & PTE_ADDR_MASK);
        if (!(pt[pt_index(addr)] & PTE_PRESENT))
            return false;
    }
    return true;
}
