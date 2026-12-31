#ifndef ASM_PGTABLE_H
#define ASM_PGTABLE_H

#include <freax/types.h>
#include <freax/mm.h>

#define PTE_PRESENT     (1ull << 0)
#define PTE_WRITABLE    (1ull << 1)
#define PTE_USER        (1ull << 2)
#define PTE_PWT         (1ull << 3)
#define PTE_PCD         (1ull << 4)
#define PTE_ACCESSED    (1ull << 5)
#define PTE_DIRTY       (1ull << 6)
#define PTE_HUGE        (1ull << 7)
#define PTE_GLOBAL      (1ull << 8)
#define PTE_NX          (1ull << 63)

#define PTE_SOFT_COW    (1ull << 9)
#define PTE_SOFT_ZERO   (1ull << 10)
#define PTE_SOFT_MASK   (PTE_SOFT_COW | PTE_SOFT_ZERO)

#define PTE_ADDR_MASK   0x000FFFFFFFFFF000ull
#define PTE_FLAGS_MASK  0xFFF0000000000FFFull

#define PML4_SHIFT 39
#define PDPT_SHIFT 30
#define PD_SHIFT   21
#define PT_SHIFT   12

#define PTRS_PER_PT 512
#define PAGE_SIZE   4096ull
#define PAGE_MASK   0xFFFFFFFFFFFFF000ull
#define HUGE_PAGE_SIZE (2ull * 1024 * 1024)

#define KERNEL_PML4_INDEX 511
#define DIRECT_PML4_INDEX 256

#define DIRECT_MAP_BASE 0xFFFF800000000000ull
#define KERNEL_BASE     0xFFFFFFFF80000000ull
#define MODULE_VA_BASE  (KERNEL_BASE - (1ull << PDPT_SHIFT))
#define MODULE_VA_SLOT_SIZE (PAGE_SIZE << MAX_ORDER)

#define __va(phys) ((void *)((u64)(phys) + DIRECT_MAP_BASE))
#define __pa(virt) ((u64)(virt) - DIRECT_MAP_BASE)
#define __pa_kernel(virt) ((u64)(virt) - KERNEL_BASE)

static inline u64 pml4_index(u64 va)
{
    return (va >> PML4_SHIFT) & 0x1FF;
}

static inline u64 pdpt_index(u64 va)
{
    return (va >> PDPT_SHIFT) & 0x1FF;
}

static inline u64 pd_index(u64 va)
{
    return (va >> PD_SHIFT) & 0x1FF;
}

static inline u64 pt_index(u64 va)
{
    return (va >> PT_SHIFT) & 0x1FF;
}

void paging_init(void);
void paging_map_mmio(u64 phys, u64 len);
void paging_map_mmio_wc(u64 phys, u64 len);
u64 paging_kernel_cr3(void);
u64 paging_phys_limit(void);
bool paging_range_mapped(u64 va, u64 len);
bool paging_is_ready(void);
u64 paging_leaf_flags(u64 va);
bool paging_module_map(u64 va, struct page *page, u32 pages);
void paging_module_test_fail_split_allocation(u32 number);
void paging_module_protect(u64 va, struct page *page, u32 pages,
                           const u64 *flags);
void paging_module_unmap(u64 va, struct page *page, u32 pages);

#endif
