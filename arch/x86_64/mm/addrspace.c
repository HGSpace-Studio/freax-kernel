#include <freax/types.h>
#include <freax/errno.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/mm.h>
#include <freax/mm_types.h>
#include <freax/random.h>
#include <freax/panic.h>
#include <freax/sched.h>
#include <asm/cpu.h>
#include <asm/pgtable.h>
#include <uapi/freax/syscall.h>
#include <freax/user.h>
#include <freax/vfs.h>
#include <asm/smp.h>


/* Recursive process-mm serialization used by Linux-ABI multithreaded
 * programs (Mesa/LLVM, JVM): protects VMA lists and page-table allocation.
 * Interrupts stay enabled while waiting so remote TLB shootdown IPIs can be
 * serviced; if the caller had IRQs off we temporarily re-enable them while
 * spinning and restore the disabled state once acquired. */
static volatile u32 mm_guard_locked;
static struct task *mm_guard_owner;
static u32 mm_guard_depth;

void mm_lock(void)
{
    struct task *self = sched_current();

    if (!self)
        self = (struct task *)1;
    if (__atomic_load_n(&mm_guard_owner, __ATOMIC_RELAXED) == self) {
        mm_guard_depth++;
        return;
    }
    /* Keep the holder non-preemptible while the process mm is locked.  While
     * spinning, interrupts must stay enabled so timer/TLB-shootdown IPIs can
     * be serviced even if the caller entered with IRQs disabled. */
    bool irq_on = irqs_enabled();

    preempt_disable();
    if (!irq_on)
        sti();
    for (;;) {
        if (__atomic_exchange_n(&mm_guard_locked, 1u, __ATOMIC_ACQUIRE) == 0)
            break;
        while (__atomic_load_n(&mm_guard_locked, __ATOMIC_RELAXED))
            cpu_relax();
    }
    if (!irq_on)
        cli();
    __atomic_store_n(&mm_guard_owner, self, __ATOMIC_RELAXED);
    mm_guard_depth = 1;
}

void mm_unlock(void)
{
    if (!__atomic_load_n(&mm_guard_owner, __ATOMIC_RELAXED))
        return;
    if (--mm_guard_depth)
        return;
    __atomic_store_n(&mm_guard_owner, NULL, __ATOMIC_RELAXED);
    __atomic_store_n(&mm_guard_locked, 0u, __ATOMIC_RELEASE);
    preempt_enable();
}

static struct mm_struct kernel_mm;
static struct list_head all_mms = LIST_HEAD_INIT(all_mms);
static u64 cr3_switches;

struct mm_struct *mm_kernel(void)
{
    return &kernel_mm;
}

static struct mm_struct *mm_create_internal(bool fail_struct_alloc, bool *root_allocated)
{
    struct page *page = alloc_pages(0, MIGRATE_UNMOVABLE);
    struct mm_struct *mm;
    u64 *pml4;
    u64 *kpml4;

    if (root_allocated)
        *root_allocated = page != NULL;
    if (!page)
        return NULL;
    mm = fail_struct_alloc ? NULL : kzalloc(sizeof(*mm));
    if (!mm) {
        free_page(page);
        return NULL;
    }
    pml4 = page_address(page);
    memset(pml4, 0, PAGE_SIZE);
    kpml4 = __va(paging_kernel_cr3() & PTE_ADDR_MASK);
    for (u32 i = USER_PML4_ENTRIES; i < PTRS_PER_PT; i++)
        pml4[i] = kpml4[i];
    mm->pml4_phys = __pa(pml4);
    mm->refcount = 1;
    list_init(&mm->vmas);
    list_add_tail(&mm->node, &all_mms);
    return mm;
}

struct mm_struct *mm_create(void)
{
    return mm_create_internal(false, NULL);
}

struct mm_struct *mm_test_create_struct_alloc_failure(bool *root_allocated)
{
    return mm_create_internal(true, root_allocated);
}

void mm_destroy(struct mm_struct *mm)
{
    if (!mm || mm == &kernel_mm)
        return;
    if (--mm->refcount)
        return;
    list_del_init(&mm->node);
    free_page(phys_to_page(mm->pml4_phys));
    kfree(mm);
}

void mm_switch(struct mm_struct *mm)
{
    if (!mm)
        return;
    if ((read_cr3() & PTE_ADDR_MASK) != (mm->pml4_phys & PTE_ADDR_MASK)) {
        write_cr3(mm->pml4_phys);
        cr3_switches++;
    }
}

u64 mm_switch_count(void)
{
    return cr3_switches;
}

static u64 *mm_table(u64 *table, u32 index, bool user)
{
    u64 entry = table[index];

    if (!(entry & PTE_PRESENT)) {
        struct page *pg = alloc_pages(0, MIGRATE_UNMOVABLE);
        u64 *next;

        if (!pg)
            return NULL;
        next = page_address(pg);
        memset(next, 0, PAGE_SIZE);
        table[index] = __pa(next) | PTE_PRESENT | PTE_WRITABLE | (user ? PTE_USER : 0);
        return next;
    }
    return __va(entry & PTE_ADDR_MASK);
}

bool mm_map_page__locked(struct mm_struct *mm, u64 va, u64 pa, u64 flags)
{
    u64 *pml4, *pdpt, *pd, *pt;

    if (!mm || va >= USER_TOP)
        return false;
    pml4 = __va(mm->pml4_phys & PTE_ADDR_MASK);
    pdpt = mm_table(pml4, pml4_index(va), true);
    if (!pdpt)
        return false;
    pd = mm_table(pdpt, pdpt_index(va), true);
    if (!pd)
        return false;
    pt = mm_table(pd, pd_index(va), true);
    if (!pt)
        return false;
    if (!(pt[pt_index(va)] & PTE_PRESENT)) {
        if (mm->max_pages && mm->nr_pages >= mm->max_pages)
            return false;
        mm->nr_pages++;
    }
    pt[pt_index(va)] = (pa & PTE_ADDR_MASK) | (flags & PTE_FLAGS_MASK) |
                       PTE_PRESENT | PTE_USER;
    if ((read_cr3() & PTE_ADDR_MASK) == (mm->pml4_phys & PTE_ADDR_MASK))
        invlpg(va);
    return true;
}

bool mm_share_ok(const struct mm_struct *mm)
{
    const u64 *pml4 = __va(mm->pml4_phys & PTE_ADDR_MASK);
    const u64 *kpml4 = __va(paging_kernel_cr3() & PTE_ADDR_MASK);

    for (u32 i = USER_PML4_ENTRIES; i < PTRS_PER_PT; i++)
        if (pml4[i] != kpml4[i])
            return false;
    for (u32 i = 0; i < USER_PML4_ENTRIES; i++)
        if (pml4[i] & PTE_PRESENT)
            return false;
    return true;
}

void mm_arch_init(void)
{
    kernel_mm.pml4_phys = paging_kernel_cr3();
    kernel_mm.refcount = 1;
    list_init(&kernel_mm.vmas);
    list_init(&kernel_mm.node);
}

u64 *mm_walk_pte__locked(struct mm_struct *mm, u64 va)
{
    u64 *pml4, *pdpt, *pd, *pt, e;

    if (!mm || va >= USER_TOP)
        return NULL;
    pml4 = __va(mm->pml4_phys & PTE_ADDR_MASK);
    e = pml4[pml4_index(va)];
    if (!(e & PTE_PRESENT))
        return NULL;
    pdpt = __va(e & PTE_ADDR_MASK);
    e = pdpt[pdpt_index(va)];
    if (!(e & PTE_PRESENT) || (e & PTE_HUGE))
        return NULL;
    pd = __va(e & PTE_ADDR_MASK);
    e = pd[pd_index(va)];
    if (!(e & PTE_PRESENT) || (e & PTE_HUGE))
        return NULL;
    pt = __va(e & PTE_ADDR_MASK);
    return &pt[pt_index(va)];
}

u64 mm_leaf_flags__locked(const struct mm_struct *mm, u64 va)
{
    u64 *pml4, *pdpt, *pd, *pt;
    u64 entry;

    if (!mm)
        return 0;
    pml4 = __va(mm->pml4_phys & PTE_ADDR_MASK);
    entry = pml4[pml4_index(va)];
    if (!(entry & PTE_PRESENT))
        return 0;
    pdpt = __va(entry & PTE_ADDR_MASK);
    entry = pdpt[pdpt_index(va)];
    if (!(entry & PTE_PRESENT))
        return 0;
    if (entry & PTE_HUGE)
        return entry;
    pd = __va(entry & PTE_ADDR_MASK);
    entry = pd[pd_index(va)];
    if (!(entry & PTE_PRESENT))
        return 0;
    if (entry & PTE_HUGE)
        return entry;
    pt = __va(entry & PTE_ADDR_MASK);
    return pt[pt_index(va)];
}

bool mm_add_vma__locked(struct mm_struct *mm, u64 start, u64 end, u32 flags)
{
    struct vm_area *vma;

    if (!mm || end <= start || end > USER_TOP)
        return false;
    vma = kmalloc(sizeof(*vma));
    if (!vma)
        return false;
    vma->start = start;
    vma->end = end;
    vma->flags = flags;
    vma->file_offset = 0;
    vma->file[0] = 0;
    list_add_tail(&vma->node, &mm->vmas);
    return true;
}

bool mm_add_file_vma__locked(struct mm_struct *mm, u64 start, u64 end, u32 flags,
                     const char *file, u64 offset, void *inode)
{
    struct vm_area *vma;

    if (!mm || !file || end <= start || end > USER_TOP)
        return false;
    vma = kmalloc(sizeof(*vma));
    if (!vma)
        return false;
    vma->start = start;
    vma->end = end;
    vma->flags = flags;
    vma->file_offset = offset;
    vma->file_inode = inode;
    strlcpy(vma->file, file, sizeof(vma->file));
    list_add_tail(&vma->node, &mm->vmas);
    return true;
}

bool mm_file_read_page(const struct vm_area *vma, u64 va, void *buf)
{
    struct vfs_node node;
    u64 offset;
    int n;

    if (!vma || (!vma->file[0] && !vma->file_inode) || !buf)
        return false;
    memset(buf, 0, PAGE_SIZE);
    if (vma->file_inode) {
        offset = vma->file_offset + (va - vma->start);
        n = ramfs_read_at((struct ramfs_inode *)vma->file_inode, buf,
                          PAGE_SIZE, (usize)offset);
        return n >= 0;
    }
    if (vfs_resolve(vma->file, &node) != 0) {
        static u32 resolve_fail_logs;

        if (resolve_fail_logs < 8) {
            resolve_fail_logs++;
            pr_info("mm: resolve fail %s\n", vma->file);
        }
        return false;
    }
    offset = vma->file_offset + (va - vma->start);
    n = vfs_read(&node, buf, PAGE_SIZE, offset);
    return n >= 0;
}

bool mm_file_read_range(const struct vm_area *vma, u64 va, void *buf,
                        usize len)
{
    struct vfs_node node;
    u64 offset;
    int n;

    if (!vma || (!vma->file[0] && !vma->file_inode) || !buf || !len)
        return false;
    memset(buf, 0, len);
    offset = vma->file_offset + (va - vma->start);
    if (vma->file_inode)
        n = ramfs_read_at((struct ramfs_inode *)vma->file_inode, buf,
                          len, (usize)offset);
    else {
        if (vfs_resolve(vma->file, &node) != 0)
            return false;
        n = vfs_read(&node, buf, len, offset);
    }
    return n >= 0;
}

bool mm_file_write_page(const struct vm_area *vma, u64 va, const void *buf)
{
    struct vfs_node node;
    u64 offset;

    if (!vma || (!vma->file[0] && !vma->file_inode) || !buf)
        return false;
    if (vma->file_inode) {
        offset = vma->file_offset + (va - vma->start);
        return ramfs_write_at((struct ramfs_inode *)vma->file_inode, buf,
                              PAGE_SIZE, (usize)offset) >= 0;
    }
    if (vfs_resolve(vma->file, &node) != 0)
        return false;
    offset = vma->file_offset + (va - vma->start);
    int ret = vfs_write(&node, buf, PAGE_SIZE, offset);

    if (ret < 0)
        pr_info("mm: file writeback %s off=%lu ret=%d\n", vma->file, offset, ret);
    return ret >= 0;
}

const struct vm_area *mm_find_vma__locked(const struct mm_struct *mm, u64 va)
{
    const struct vm_area *vma;

    if (!mm)
        return NULL;
    list_for_each_entry(vma, &mm->vmas, node)
        if (va >= vma->start && va < vma->end)
            return vma;
    return NULL;
}

static bool user_pte_visit(u64 *pml4, bool (*fn)(u64 va, u64 *pte, void *arg), void *arg)
{
    for (u32 i4 = 0; i4 < USER_PML4_ENTRIES; i4++) {
        u64 *pdpt, *pd, *pt;
        u64 e4 = pml4[i4];

        if (!(e4 & PTE_PRESENT))
            continue;
        pdpt = __va(e4 & PTE_ADDR_MASK);
        for (u32 i3 = 0; i3 < PTRS_PER_PT; i3++) {
            u64 e3 = pdpt[i3];

            if (!(e3 & PTE_PRESENT) || (e3 & PTE_HUGE))
                continue;
            pd = __va(e3 & PTE_ADDR_MASK);
            for (u32 i2 = 0; i2 < PTRS_PER_PT; i2++) {
                u64 e2 = pd[i2];

                if (!(e2 & PTE_PRESENT) || (e2 & PTE_HUGE))
                    continue;
                pt = __va(e2 & PTE_ADDR_MASK);
                for (u32 i1 = 0; i1 < PTRS_PER_PT; i1++) {
                    u64 va;
                    u64 *pte = &pt[i1];

                    if (!(*pte & PTE_PRESENT))
                        continue;
                    va = ((u64)i4 << PML4_SHIFT) | ((u64)i3 << PDPT_SHIFT) |
                         ((u64)i2 << PD_SHIFT) | ((u64)i1 << PT_SHIFT);
                    if (!fn(va, pte, arg))
                        return false;
                }
            }
        }
    }
    return true;
}

struct fork_ctx {
    struct mm_struct *child;
    struct mm_struct *parent;
    bool ok;
    u32 fail_map_after;
};

static bool fork_vma_is_shared(struct mm_struct *mm, u64 va)
{
    const struct vm_area *vma;

    list_for_each_entry(vma, &mm->vmas, node) {
        if (va >= vma->start && va < vma->end)
            return (vma->flags & VM_SHARED) != 0;
    }
    return false;
}

static bool fork_page(u64 va, u64 *pte, void *arg)
{
    struct fork_ctx *ctx = arg;
    u64 flags = *pte & ~PTE_ADDR_MASK;
    u64 pa = *pte & PTE_ADDR_MASK;
    struct page *page = phys_to_page(pa);
    bool shared = fork_vma_is_shared(ctx->parent, va);

    if (!page) {
        ctx->ok = false;
        return false;
    }
    get_page(page);
    if (ctx->fail_map_after && !--ctx->fail_map_after) {
        put_page(page);
        ctx->ok = false;
        return false;
    }
    if (!mm_map_page(ctx->child, va, pa,
                     shared ? flags : ((flags & ~PTE_WRITABLE) | PTE_SOFT_COW))) {
        put_page(page);
        ctx->ok = false;
        return false;
    }
    return true;
}

static bool fork_protect_parent(u64 va, u64 *pte, void *arg)
{
    struct mm_struct *parent = arg;
    u64 flags = *pte & ~PTE_ADDR_MASK;
    u64 pa = *pte & PTE_ADDR_MASK;

    if (fork_vma_is_shared(parent, va))
        return true;
    *pte = pa | (flags & ~PTE_WRITABLE) | PTE_SOFT_COW;
    if ((read_cr3() & PTE_ADDR_MASK) == (parent->pml4_phys & PTE_ADDR_MASK))
        invlpg(va);
    return true;
}

static struct mm_struct *mm_fork_internal(struct mm_struct *parent,
                                           u32 fail_map_after)
{
    struct mm_struct *child;
    struct fork_ctx ctx;
    const struct vm_area *vma;
    u64 *pml4;

    if (!parent)
        return NULL;
    child = mm_create();
    if (!child)
        return NULL;
    child->max_pages = parent->max_pages;
    ctx.child = child;
    ctx.parent = parent;
    ctx.ok = true;
    ctx.fail_map_after = fail_map_after;
    pml4 = __va(parent->pml4_phys & PTE_ADDR_MASK);
    user_pte_visit(pml4, fork_page, &ctx);
    if (!ctx.ok) {
        mm_release_user(child);
        mm_destroy(child);
        return NULL;
    }
    list_for_each_entry(vma, &parent->vmas, node) {
        bool added = (vma->flags & VM_FILE) ?
            mm_add_file_vma(child, vma->start, vma->end, vma->flags,
                            vma->file, vma->file_offset, vma->file_inode) :
            mm_add_vma(child, vma->start, vma->end, vma->flags);
        if (!added) {
            mm_release_user(child);
            mm_destroy(child);
            return NULL;
        }
    }
    user_pte_visit(pml4, fork_protect_parent, parent);
    smp_tlb_flush_mm(parent->pml4_phys);
    return child;
}

struct mm_struct *mm_fork(struct mm_struct *parent)
{
    struct mm_struct *r;

    mm_lock();
    r = mm_fork_internal(parent, 0);
    mm_unlock();
    return r;
}

bool mm_test_fork_parent_protection(struct mm_struct *parent, u32 fail_after)
{
    bool r;

    mm_lock();
    r = mm_fork_internal(parent, fail_after) == NULL;
    mm_unlock();
    return r;
}

static bool release_page(u64 va, u64 *pte, void *arg)
{
    struct page *page = phys_to_page(*pte & PTE_ADDR_MASK);

    (void)va;
    (void)arg;
    if (page)
        put_page(page);
    *pte = 0;
    return true;
}

static void free_table_level(u64 entry, u32 level)
{
    u64 *table = __va(entry & PTE_ADDR_MASK);

    if (!(entry & PTE_PRESENT))
        return;
    if (level > 0) {
        for (u32 i = 0; i < PTRS_PER_PT; i++) {
            if (!(table[i] & PTE_PRESENT))
                continue;
            if (level > 1 && (table[i] & PTE_HUGE))
                continue;
            free_table_level(table[i], level - 1);
        }
    }
    free_page(phys_to_page(entry & PTE_ADDR_MASK));
}

void mm_release_user__locked(struct mm_struct *mm)
{
    struct vm_area *vma;
    u64 *pml4;

    if (!mm || mm == &kernel_mm)
        return;
    pml4 = __va(mm->pml4_phys & PTE_ADDR_MASK);
    user_pte_visit(pml4, release_page, NULL);
    for (u32 i = 0; i < USER_PML4_ENTRIES; i++) {
        if (!(pml4[i] & PTE_PRESENT))
            continue;
        free_table_level(pml4[i], 2);
        pml4[i] = 0;
    }
    while (!list_empty(&mm->vmas)) {
        vma = list_first_entry(&mm->vmas, struct vm_area, node);
        list_del(&vma->node);
        kfree(vma);
    }
}

void mm_put(struct mm_struct *mm)
{
    if (!mm || mm == &kernel_mm)
        return;
    if (__atomic_sub_fetch(&mm->refcount, 1, __ATOMIC_ACQ_REL) != 0)
        return;
    mm_release_user(mm);
    list_del_init(&mm->node);
    free_page(phys_to_page(mm->pml4_phys));
    kfree(mm);
}

struct count_ctx {
    u64 pages;
};

static bool count_page(u64 va, u64 *pte, void *arg)
{
    struct count_ctx *ctx = arg;

    (void)va;
    (void)pte;
    ctx->pages++;
    return true;
}

void mm_set_max_pages(struct mm_struct *mm, u64 pages)
{
    if (mm)
        mm->max_pages = pages;
}

u64 mm_page_count(const struct mm_struct *mm)
{
    return mm ? mm->nr_pages : 0;
}

u64 mm_user_pages(const struct mm_struct *mm)
{
    struct count_ctx ctx = { 0 };
    u64 *pml4;

    if (!mm)
        return 0;
    pml4 = __va(mm->pml4_phys & PTE_ADDR_MASK);
    user_pte_visit(pml4, count_page, &ctx);
    return ctx.pages;
}

#define MMAP_SEARCH_BASE 0x10000000ull
#define MMAP_SEARCH_STEP 0x10000ull

static u64 mmap_hint;

static bool range_free(struct mm_struct *mm, u64 start, u64 end);

u64 mm_brk__locked(struct mm_struct *mm, u64 new_end)
{
    struct vm_area *vma;
    u64 old_end;

    if (!mm)
        return 0;
    if (!mm->brk_start)
        return 0;
    new_end = (new_end + PAGE_SIZE - 1) & PAGE_MASK;
    if (new_end < mm->brk_start)
        return mm->brk_end;
    old_end = mm->brk_end;
    if (new_end == old_end)
        return old_end;
    if (new_end < old_end) {
        mm_free_range(mm, new_end, old_end);
        list_for_each_entry(vma, &mm->vmas, node) {
            if (vma->start <= new_end && vma->end >= old_end) {
                vma->end = new_end;
                if (vma->end == vma->start) {
                    list_del(&vma->node);
                    kfree(vma);
                }
                mm->brk_end = new_end;
                return new_end;
            }
        }
        return old_end;
    }
    if (new_end >= USER_TOP ||
        (mm->max_pages && mm->nr_pages + (new_end - old_end) / PAGE_SIZE > mm->max_pages))
        return old_end;
    if (!range_free(mm, old_end, new_end))
        return old_end;
    vma = NULL;
    list_for_each_entry(vma, &mm->vmas, node) {
        if (vma->end == old_end && (vma->flags & VM_ANON)) {
            vma->end = new_end;
            mm->brk_end = new_end;
            return new_end;
        }
    }
    if (!mm_add_vma(mm, old_end, new_end, VM_READ | VM_WRITE | VM_USER | VM_ANON))
        return old_end;
    mm->brk_end = new_end;
    return new_end;
}

static bool range_free(struct mm_struct *mm, u64 start, u64 end)
{
    const struct vm_area *vma;

    list_for_each_entry(vma, &mm->vmas, node)
        if (start < vma->end && vma->start < end)
            return false;
    return true;
}

u64 mm_mmap__locked(struct mm_struct *mm, u64 addr, u64 len, u32 prot, u64 flags)
{
    const struct vm_area *vma;
    u64 start;
    u64 end;
    u32 vflags = VM_USER | VM_ANON;
    u64 step;

    if (!mm || len == 0)
        return 0;
    len = (len + PAGE_SIZE - 1) & PAGE_MASK;
    if (len == 0 || len >= USER_TOP - MMAP_SEARCH_BASE)
        return 0;
    if (mm->max_pages && mm->nr_pages + len / PAGE_SIZE > mm->max_pages)
        return 0;
    if (prot & FREAX_PROT_WRITE)
        vflags |= VM_WRITE;
    if (prot & FREAX_PROT_READ)
        vflags |= VM_READ;
    if (prot & FREAX_PROT_EXEC)
        vflags |= VM_EXEC;
    if (!(vflags & VM_READ))
        vflags |= VM_READ;
    if (flags & FREAX_MAP_FIXED) {
        if (addr < MMAP_SEARCH_BASE || addr + len > USER_TOP ||
            (addr & (PAGE_SIZE - 1)) || len > USER_TOP - addr)
            return 0;
        /* Linux MAP_FIXED replaces whatever mapping existed in the range
         * (the dynamic linker maps file segments over an initial reservation). */
        if (mm_munmap(mm, addr, len) < 0)
            return 0;
        start = addr;
        end = addr + len;
        if (!mm_add_vma(mm, start, end, vflags))
            return 0;
        return start;
    }
    if (flags & 0x100000ull) { /* Linux MAP_FIXED_NOREPLACE */
        if (addr < MMAP_SEARCH_BASE || addr + len > USER_TOP ||
            (addr & (PAGE_SIZE - 1)) || len > USER_TOP - addr)
            return 0;
        if (!range_free(mm, addr, addr + len))
            return 0;
        if (!mm_add_vma(mm, addr, addr + len, vflags))
            return 0;
        return addr;
    }
    if (addr) {
        u64 cand = addr & PAGE_MASK;

        if (cand < 0x10000ull)
            cand = 0x10000ull;
        if (cand <= USER_TOP - len && range_free(mm, cand, cand + len) &&
            mm_add_vma(mm, cand, cand + len, vflags)) {
            mmap_hint = cand + len;
            return cand;
        }
    }
    {
        u64 rnd = 0;
        random_bytes(&rnd, sizeof(rnd));
        step = MMAP_SEARCH_BASE + (rnd % 64) * MMAP_SEARCH_STEP;
        if (step + len > USER_TOP)
            step = MMAP_SEARCH_BASE;
    }
    for (; step + len <= USER_TOP; step += MMAP_SEARCH_STEP) {
        list_for_each_entry(vma, &mm->vmas, node) {
            if (vma->start >= step && vma->start < step + len) {
                step = vma->end;
                goto retry;
            }
        }
        start = step;
        end = step + len;
        if (!range_free(mm, start, end))
            continue;
        if (!mm_add_vma(mm, start, end, vflags))
            return 0;
        mmap_hint = end;
        return start;
retry:
        if (step + len > USER_TOP)
            break;
    }
    return 0;
}

static bool release_range_page(u64 va, u64 *pte, void *arg)
{
    struct page *page = phys_to_page(*pte & PTE_ADDR_MASK);

    (void)va;
    (void)arg;
    if (page)
        put_page(page);
    *pte = 0;
    return true;
}

void mm_free_range__locked(struct mm_struct *mm, u64 start, u64 end)
{
    u64 first = start & PAGE_MASK;
    u64 last = (end + PAGE_SIZE - 1) & PAGE_MASK;
    bool released = false;
    u64 a = first;

    if (!mm || first >= last)
        return;
    /* Walk only present page-table levels; sparse 4GB PROT_NONE
     * reservations (V8 pointer cage probing) have no PTEs and must be
     * cheap to tear down. */
    {
        u64 *pml4 = __va(mm->pml4_phys & PTE_ADDR_MASK);

        while (a < last) {
            u64 span4 = 1ull << 39;
            u64 next4 = (a & ~(span4 - 1)) + span4;
            u64 e4, e3, e2;

            if (next4 > last)
                next4 = last;
            e4 = pml4[pml4_index(a)];
            if (!(e4 & PTE_PRESENT)) {
                a = next4;
                continue;
            }
            while (a < next4) {
                u64 span3 = 1ull << 30;
                u64 next3 = (a & ~(span3 - 1)) + span3;
                u64 *pdpt;

                if (next3 > next4)
                    next3 = next4;
                pdpt = __va(e4 & PTE_ADDR_MASK);
                e3 = pdpt[pdpt_index(a)];
                if (!(e3 & PTE_PRESENT)) {
                    a = next3;
                    continue;
                }
                while (a < next3) {
                    u64 span2 = 1ull << 21;
                    u64 next2 = (a & ~(span2 - 1)) + span2;
                    u64 *pd;

                    if (next2 > next3)
                        next2 = next3;
                    pd = __va(e3 & PTE_ADDR_MASK);
                    e2 = pd[pd_index(a)];
                    if (!(e2 & PTE_PRESENT)) {
                        a = next2;
                        continue;
                    }
                    {
                        u64 *pt = __va(e2 & PTE_ADDR_MASK);

                        while (a < next2) {
                            u64 *pte = &pt[pt_index(a)];

                            if (*pte & PTE_PRESENT) {
                                release_range_page(a, pte, NULL);
                                released = true;
                            }
                            a += PAGE_SIZE;
                        }
                    }
                }
            }
        }
    }
    if (released)
        smp_tlb_flush_user(mm->pml4_phys, first,
                           (u32)((last - first) / PAGE_SIZE));
}

u64 mm_mmap_file_at__locked(struct mm_struct *mm, u64 addr, const char *file,
                    u64 offset, u64 len, u32 prot, u64 flags, void *inode)
{
    const struct vm_area *vma;
    u32 vflags = VM_USER | VM_FILE;
    u64 step;

    if (!mm || !file || !len || (offset & (PAGE_SIZE - 1)))
        return 0;
    len = (len + PAGE_SIZE - 1) & PAGE_MASK;
    if (len == 0 || len >= USER_TOP - MMAP_SEARCH_BASE)
        return 0;
    if (mm->max_pages && mm->nr_pages + len / PAGE_SIZE > mm->max_pages)
        return 0;
    if (prot & FREAX_PROT_WRITE)
        vflags |= VM_WRITE;
    if (prot & FREAX_PROT_READ)
        vflags |= VM_READ;
    if (prot & FREAX_PROT_EXEC)
        vflags |= VM_EXEC;
    if (flags & FREAX_MAP_SHARED)
        vflags |= VM_SHARED;
    if (!(vflags & VM_READ))
        vflags |= VM_READ;
    if (flags & FREAX_MAP_FIXED) {
        if (addr < MMAP_SEARCH_BASE || (addr & (PAGE_SIZE - 1)) ||
            addr >= USER_TOP || len > USER_TOP - addr)
            return 0;
        (void)mm_munmap(mm, addr, len);
        if (!mm_add_file_vma(mm, addr, addr + len, vflags, file, offset, inode))
            return 0;
        mmap_hint = addr + len;
        return addr;
    }
    if (flags & 0x100000ull) { /* Linux MAP_FIXED_NOREPLACE */
        if (addr < MMAP_SEARCH_BASE || (addr & (PAGE_SIZE - 1)) ||
            addr >= USER_TOP || len > USER_TOP - addr)
            return 0;
        if (!range_free(mm, addr, addr + len))
            return 0;
        if (!mm_add_file_vma(mm, addr, addr + len, vflags, file, offset, inode))
            return 0;
        mmap_hint = addr + len;
        return addr;
    }
    {
        u64 rnd = 0;
        random_bytes(&rnd, sizeof(rnd));
        step = MMAP_SEARCH_BASE + (rnd % 64) * MMAP_SEARCH_STEP;
        if (step + len > USER_TOP)
            step = MMAP_SEARCH_BASE;
    }
    for (; step + len <= USER_TOP; step += MMAP_SEARCH_STEP) {
        list_for_each_entry(vma, &mm->vmas, node) {
            if (vma->start >= step && vma->start < step + len) {
                step = vma->end;
                goto file_retry;
            }
        }
        if (!range_free(mm, step, step + len))
            continue;
        if (!mm_add_file_vma(mm, step, step + len, vflags, file, offset, inode))
            return 0;
        mmap_hint = step + len;
        return step;
file_retry:
        if (step + len > USER_TOP)
            break;
    }
    return 0;
}

u64 mm_mmap_file(struct mm_struct *mm, const char *file, u64 offset, u64 len,
                 u32 prot, u64 flags)
{
    return mm_mmap_file_at(mm, 0, file, offset, len, prot, flags, NULL);
}

static struct vm_area *vma_new_copy(const struct vm_area *src, u64 start,
                                    u64 end)
{
    struct vm_area *v = kmalloc(sizeof(*v));

    if (!v)
        return NULL;
    *v = *src;
    v->start = start;
    v->end = end;
    if (start != src->start && (src->flags & VM_FILE))
        v->file_offset = src->file_offset + (start - src->start);
    return v;
}
int mm_munmap__locked(struct mm_struct *mm, u64 addr, u64 len)
{
    struct list_head *node;
    u64 end;

    if (!mm || (addr & (PAGE_SIZE - 1)) || len == 0 || addr >= USER_TOP ||
        len > USER_TOP - addr || len > ~(u64)0 - (PAGE_SIZE - 1))
        return -1;
    len = (len + PAGE_SIZE - 1) & PAGE_MASK;
    end = addr + len;
    if (end > USER_TOP || end < addr)
        return -1;
    node = mm->vmas.next;
    while (node != &mm->vmas) {
        struct list_head *next = node->next;
        struct vm_area *vma = list_entry(node, struct vm_area, node);
        u64 s, e, old_start = vma->start, old_end = vma->end;

        if (old_end <= addr || old_start >= end) {
            node = next;
            continue;
        }
        s = old_start > addr ? old_start : addr;
        e = old_end < end ? old_end : end;
        if ((vma->flags & (VM_FILE | VM_SHARED)) == (VM_FILE | VM_SHARED)) {
            for (u64 va = s; va < e; va += PAGE_SIZE) {
                u64 *pte = mm_walk_pte(mm, va);

                if (pte && (*pte & PTE_PRESENT))
                    mm_file_write_page(vma, va,
                                       (void *)(uintptr_t)(va & PAGE_MASK));
            }
        }
        mm_free_range(mm, s, e);
        if (s == old_start && e == old_end) {
            list_del(&vma->node);
            kfree(vma);
        } else if (s == old_start) {
            vma->start = e;
            if (vma->flags & VM_FILE)
                vma->file_offset += e - old_start;
        } else if (e == old_end) {
            vma->end = s;
        } else {
            struct vm_area *tail = vma_new_copy(vma, e, old_end);

            if (!tail)
                return -1;
            vma->end = s;
            list_add(&tail->node, &vma->node);
        }
        node = next;
    }
    return 0;
}
int mm_mprotect__locked(struct mm_struct *mm, u64 addr, u64 len, u32 prot)
{
    struct list_head *node;
    u32 perms = 0;
    u64 end;
    int hit = 0;

    if (!mm || (addr & (PAGE_SIZE - 1)) || len == 0 || addr >= USER_TOP ||
        len > USER_TOP - addr || len > ~(u64)0 - (PAGE_SIZE - 1))
        return -1;
    len = (len + PAGE_SIZE - 1) & PAGE_MASK;
    end = addr + len;
    if (end > USER_TOP || end < addr)
        return -1;
    if (prot & FREAX_PROT_WRITE)
        perms |= VM_WRITE;
    if (prot & FREAX_PROT_READ)
        perms |= VM_READ;
    if (prot & FREAX_PROT_EXEC)
        perms |= VM_EXEC;
    node = mm->vmas.next;
    while (node != &mm->vmas) {
        struct list_head *next = node->next;
        struct vm_area *vma = list_entry(node, struct vm_area, node);
        u64 old_start = vma->start, old_end = vma->end;
        u64 s, e;
        u32 mask = VM_READ | VM_WRITE | VM_EXEC;
        u32 new_flags;
        struct list_head *anchor;

        if (old_end <= addr || old_start >= end) {
            node = next;
            continue;
        }
        hit = 1;
        s = old_start > addr ? old_start : addr;
        e = old_end < end ? old_end : end;
        new_flags = (vma->flags & ~mask) | perms | VM_READ;
        if (s == old_start && e == old_end) {
            vma->flags = new_flags;
            node = next;
            continue;
        }
        anchor = vma->node.prev;
        list_del(&vma->node);
        if (s > old_start) {
            struct vm_area *head = vma_new_copy(vma, old_start, s);

            if (!head) {
                kfree(vma);
                return -1;
            }
            list_add(&head->node, anchor);
            anchor = &head->node;
        }
        {
            struct vm_area *mid = vma_new_copy(vma, s, e);

            if (!mid) {
                kfree(vma);
                return -1;
            }
            mid->flags = new_flags;
            list_add(&mid->node, anchor);
            anchor = &mid->node;
        }
        if (e < old_end) {
            struct vm_area *tail = vma_new_copy(vma, e, old_end);

            if (!tail) {
                kfree(vma);
                return -1;
            }
            list_add(&tail->node, anchor);
        }
        kfree(vma);
        node = next;
    }
    if (!hit)
        return -1;
    {
        u64 *pml4 = __va(mm->pml4_phys & PTE_ADDR_MASK);
        bool nx_enabled = (read_msr(MSR_EFER) & EFER_NXE) != 0;
        bool changed = false;
        u64 a = addr;

        while (a < end) {
            u64 span4 = 1ull << 39;
            u64 next4 = (a & ~(span4 - 1)) + span4;
            u64 e4, e3, e2;

            if (next4 > end)
                next4 = end;
            e4 = pml4[pml4_index(a)];
            if (!(e4 & PTE_PRESENT)) {
                a = next4;
                continue;
            }
            while (a < next4) {
                u64 span3 = 1ull << 30;
                u64 next3 = (a & ~(span3 - 1)) + span3;
                u64 *pdpt;

                if (next3 > next4)
                    next3 = next4;
                pdpt = __va(e4 & PTE_ADDR_MASK);
                e3 = pdpt[pdpt_index(a)];
                if (!(e3 & PTE_PRESENT)) {
                    a = next3;
                    continue;
                }
                while (a < next3) {
                    u64 span2 = 1ull << 21;
                    u64 next2 = (a & ~(span2 - 1)) + span2;
                    u64 *pd;

                    if (next2 > next3)
                        next2 = next3;
                    pd = __va(e3 & PTE_ADDR_MASK);
                    e2 = pd[pd_index(a)];
                    if (!(e2 & PTE_PRESENT)) {
                        a = next2;
                        continue;
                    }
                    if (e2 & PTE_HUGE) {
                        u64 *entry = &pd[pd_index(a)];
                        u64 before = *entry;

                        if ((prot & FREAX_PROT_WRITE) &&
                            !(before & PTE_SOFT_COW))
                            *entry |= PTE_WRITABLE;
                        else
                            *entry &= ~PTE_WRITABLE;
                        if (nx_enabled) {
                            if (prot & FREAX_PROT_EXEC)
                                *entry &= ~PTE_NX;
                            else
                                *entry |= PTE_NX;
                        }
                        if (*entry != before)
                            changed = true;
                        a = next2;
                        continue;
                    }
                    {
                        u64 *pt = __va(e2 & PTE_ADDR_MASK);

                        while (a < next2) {
                            u64 *pte = &pt[pt_index(a)];
                            u64 before = *pte;

                            if (before & PTE_PRESENT) {
                                if ((prot & FREAX_PROT_WRITE) &&
                                    !(before & PTE_SOFT_COW))
                                    *pte |= PTE_WRITABLE;
                                else
                                    *pte &= ~PTE_WRITABLE;
                                if (nx_enabled) {
                                    if (prot & FREAX_PROT_EXEC)
                                        *pte &= ~PTE_NX;
                                    else
                                        *pte |= PTE_NX;
                                }
                                if (*pte != before)
                                    changed = true;
                            }
                            a += PAGE_SIZE;
                        }
                    }
                }
            }
        }
        if (changed)
            smp_tlb_flush_user(mm->pml4_phys, addr,
                               (u32)((end - addr) / PAGE_SIZE));
    }
    return 0;
}

int mm_msync__locked(struct mm_struct *mm, u64 addr, u64 len, u32 flags)
{
    struct vm_area *vma;
    u64 end = addr + len;

    (void)flags;
    if (!mm || (addr & (PAGE_SIZE - 1)) || !len || end < addr || end > USER_TOP)
        return -1;
    list_for_each_entry(vma, &mm->vmas, node) {
        if ((vma->flags & (VM_FILE | VM_SHARED)) != (VM_FILE | VM_SHARED) ||
            vma->start >= end || vma->end <= addr)
            continue;
        u64 first = MAX(vma->start, addr);
        u64 last = MIN(vma->end, end);

        for (u64 va = first; va < last; va += PAGE_SIZE) {
            u64 *pte = mm_walk_pte(mm, va);

            if (pte && (*pte & PTE_PRESENT))
                mm_file_write_page(vma, va, (void *)(uintptr_t)(va & PAGE_MASK));
        }
    }
    return 0;
}

int mm_mlock__locked(struct mm_struct *mm, u64 addr, u64 len)
{
    struct vm_area *vma;
    u64 end;
    int hit = 0;

    if (!mm || !len || addr >= USER_TOP || len > USER_TOP - addr)
        return -EINVAL;
    end = addr + len;
    list_for_each_entry(vma, &mm->vmas, node) {
        if (vma->end <= addr || vma->start >= end)
            continue;
        vma->flags |= VM_LOCKED;
        hit = 1;
    }
    return hit ? 0 : -ENOMEM;
}

int mm_munlock__locked(struct mm_struct *mm, u64 addr, u64 len)
{
    struct vm_area *vma;
    u64 end;

    if (!mm || !len || addr >= USER_TOP || len > USER_TOP - addr)
        return -EINVAL;
    end = addr + len;
    list_for_each_entry(vma, &mm->vmas, node) {
        if (vma->end <= addr || vma->start >= end)
            continue;
        vma->flags &= ~VM_LOCKED;
    }
    return 0;
}

int mm_mlockall__locked(struct mm_struct *mm)
{
    struct vm_area *vma;

    if (!mm)
        return -EINVAL;
    list_for_each_entry(vma, &mm->vmas, node)
        vma->flags |= VM_LOCKED;
    return 0;
}

int mm_munlockall__locked(struct mm_struct *mm)
{
    struct vm_area *vma;

    if (!mm)
        return -EINVAL;
    list_for_each_entry(vma, &mm->vmas, node)
        vma->flags &= ~VM_LOCKED;
    return 0;
}

int mm_madvise__locked(struct mm_struct *mm, u64 addr, u64 len, int advice)
{
    if (!mm || (addr & (PAGE_SIZE - 1)) || !len || addr + len < addr ||
        addr + len > USER_TOP)
        return -1;
    if (advice != 4)
        return 0;
    mm_free_range(mm, addr, addr + len);
    return 0;
}

int mm_mincore__locked(struct mm_struct *mm, u64 addr, u64 len, u8 *vec)
{
    u64 pages;

    if (!mm || !vec || (addr & (PAGE_SIZE - 1)) || !len || addr + len < addr ||
        addr + len > USER_TOP)
        return -1;
    pages = (len + PAGE_SIZE - 1) / PAGE_SIZE;
    for (u64 i = 0; i < pages; i++) {
        u64 *pte = mm_walk_pte(mm, addr + i * PAGE_SIZE);

        vec[i] = (pte && (*pte & PTE_PRESENT)) ? 1 : 0;
    }
    return 0;
}

u64 mm_mremap__locked(struct mm_struct *mm, u64 old_addr, u64 old_len, u64 new_len,
              u64 flags, u64 new_addr_hint)
{
    struct vm_area *vma;
    u64 new_addr;
    u64 old_end;
    u32 prot = FREAX_PROT_READ;
    u32 old_flags;
    bool fixed;

    (void)flags;
    if (!mm || !old_len || !new_len || (old_addr & (PAGE_SIZE - 1)))
        return 0;
    old_len = (old_len + PAGE_SIZE - 1) & PAGE_MASK;
    new_len = (new_len + PAGE_SIZE - 1) & PAGE_MASK;
    old_end = old_addr + old_len;
    if (old_end < old_addr)
        return 0;
    vma = NULL;
    {
        struct vm_area *it;

        list_for_each_entry(it, &mm->vmas, node) {
            if (old_addr >= it->start && old_end <= it->end) {
                vma = it;
                break;
            }
        }
    }
    if (!vma)
        return 0;
    if (new_len <= old_len) {
        if (vma->end == old_end) {
            mm_free_range(mm, old_addr + new_len, old_end);
            vma->end = old_addr + new_len;
        }
        return old_addr;
    }
    old_flags = vma->flags;
    if (old_flags & VM_WRITE)
        prot |= FREAX_PROT_WRITE;
    if (old_flags & VM_EXEC)
        prot |= FREAX_PROT_EXEC;
    fixed = (flags & 2) != 0;
    {
        u64 grow_end = old_addr + new_len;
        u64 overlap_lo = old_addr;

        if (grow_end < old_addr)
            return 0;
        if (fixed) {
            if ((new_addr_hint & (PAGE_SIZE - 1)) ||
                new_addr_hint < 0x10000ull ||
                new_addr_hint + new_len > USER_TOP ||
                new_addr_hint + new_len < new_addr_hint)
                return 0;
            if (new_addr_hint < old_end && overlap_lo < new_addr_hint + new_len)
                return 0;
        }
        if (old_end == vma->end && range_free(mm, old_end, grow_end)) {
            vma->end = grow_end;
            return old_addr;
        }
        if (!(flags & 1))
            return 0;
        if (old_flags & VM_FILE) {
            u64 mapflags = (old_flags & VM_SHARED) ? FREAX_MAP_SHARED : 0;

            if (fixed)
                mapflags |= FREAX_MAP_FIXED;
            new_addr = mm_mmap_file_at(mm, fixed ? new_addr_hint : 0,
                                       vma->file, vma->file_offset, new_len,
                                       prot, mapflags, vma->file_inode);
            if (!new_addr)
                return 0;
            if (!(old_flags & VM_SHARED)) {
                u8 *ftmp = kmalloc(PAGE_SIZE);
                u64 fdone = 0;

                if (!ftmp) {
                    mm_munmap(mm, new_addr, new_len);
                    return 0;
                }
                while (fdone < old_len) {
                    u64 n = old_len - fdone;

                    if (n > PAGE_SIZE)
                        n = PAGE_SIZE;
                    if (copy_from_user(ftmp,
                                       (const void *)(uintptr_t)(old_addr + fdone),
                                       (usize)n) != 0 ||
                        copy_to_user((void *)(uintptr_t)(new_addr + fdone),
                                     ftmp, (usize)n) != 0) {
                        kfree(ftmp);
                        mm_munmap(mm, new_addr, new_len);
                        return 0;
                    }
                    fdone += PAGE_SIZE;
                }
                kfree(ftmp);
            }
            mm_munmap(mm, old_addr, old_len);
            return new_addr;
        }
        if (fixed)
            new_addr = mm_mmap(mm, new_addr_hint, new_len, prot,
                               FREAX_MAP_FIXED);
        else
            new_addr = mm_mmap(mm, 0, new_len, prot, 0);
        if (!new_addr)
            return 0;
        {
            u8 *tmp = kmalloc(PAGE_SIZE);

            if (tmp) {
                u64 done = 0;

                while (done < old_len) {
                    u64 n = old_len - done;

                    if (n > PAGE_SIZE)
                        n = PAGE_SIZE;
                    if (copy_from_user(tmp,
                                       (const void *)(uintptr_t)(old_addr + done),
                                       (usize)n) != 0 ||
                        copy_to_user((void *)(uintptr_t)(new_addr + done),
                                     tmp, (usize)n) != 0)
                        break;
                    done += PAGE_SIZE;
                }
                kfree(tmp);
                if (done < old_len) {
                    mm_munmap(mm, new_addr, new_len);
                    return 0;
                }
            } else {
                mm_munmap(mm, new_addr, new_len);
                return 0;
            }
        }
        mm_munmap(mm, old_addr, old_len);
        return new_addr;
    }
}

bool mm_map_page(struct mm_struct *mm, u64 va, u64 pa, u64 flags)
{
    bool r;

    mm_lock();
    r = mm_map_page__locked(mm, va, pa, flags);
    mm_unlock();
    return r;
}

u64 *mm_walk_pte(struct mm_struct *mm, u64 va)
{
    u64 * r;

    mm_lock();
    r = mm_walk_pte__locked(mm, va);
    mm_unlock();
    return r;
}

u64 mm_leaf_flags(const struct mm_struct *mm, u64 va)
{
    u64 r;

    mm_lock();
    r = mm_leaf_flags__locked(mm, va);
    mm_unlock();
    return r;
}

bool mm_add_vma(struct mm_struct *mm, u64 start, u64 end, u32 flags)
{
    bool r;

    mm_lock();
    r = mm_add_vma__locked(mm, start, end, flags);
    mm_unlock();
    return r;
}

bool mm_add_file_vma(struct mm_struct *mm, u64 start, u64 end, u32 flags,
                     const char *file, u64 offset, void *inode)
{
    bool r;

    mm_lock();
    r = mm_add_file_vma__locked(mm, start, end, flags, file, offset, inode);
    mm_unlock();
    return r;
}

const struct vm_area *mm_find_vma(const struct mm_struct *mm, u64 va)
{
    const struct vm_area * r;

    mm_lock();
    r = mm_find_vma__locked(mm, va);
    mm_unlock();
    return r;
}

void mm_release_user(struct mm_struct *mm)
{
    mm_lock();
    mm_release_user__locked(mm);
    mm_unlock();
}

u64 mm_brk(struct mm_struct *mm, u64 new_end)
{
    u64 r;

    mm_lock();
    r = mm_brk__locked(mm, new_end);
    mm_unlock();
    return r;
}

u64 mm_mmap(struct mm_struct *mm, u64 addr, u64 len, u32 prot, u64 flags)
{
    u64 r;

    mm_lock();
    r = mm_mmap__locked(mm, addr, len, prot, flags);
    mm_unlock();
    return r;
}

void mm_free_range(struct mm_struct *mm, u64 start, u64 end)
{
    mm_lock();
    mm_free_range__locked(mm, start, end);
    mm_unlock();
}

u64 mm_mmap_file_at(struct mm_struct *mm, u64 addr, const char *file,
                    u64 offset, u64 len, u32 prot, u64 flags, void *inode)
{
    u64 r;

    mm_lock();
    r = mm_mmap_file_at__locked(mm, addr, file, offset, len, prot, flags, inode);
    mm_unlock();
    return r;
}

int mm_munmap(struct mm_struct *mm, u64 addr, u64 len)
{
    int r;

    mm_lock();
    r = mm_munmap__locked(mm, addr, len);
    mm_unlock();
    return r;
}

int mm_mprotect(struct mm_struct *mm, u64 addr, u64 len, u32 prot)
{
    int r;

    mm_lock();
    r = mm_mprotect__locked(mm, addr, len, prot);
    mm_unlock();
    return r;
}

int mm_msync(struct mm_struct *mm, u64 addr, u64 len, u32 flags)
{
    int r;

    mm_lock();
    r = mm_msync__locked(mm, addr, len, flags);
    mm_unlock();
    return r;
}

int mm_mlock(struct mm_struct *mm, u64 addr, u64 len)
{
    int r;

    mm_lock();
    r = mm_mlock__locked(mm, addr, len);
    mm_unlock();
    return r;
}

int mm_munlock(struct mm_struct *mm, u64 addr, u64 len)
{
    int r;

    mm_lock();
    r = mm_munlock__locked(mm, addr, len);
    mm_unlock();
    return r;
}

int mm_mlockall(struct mm_struct *mm)
{
    int r;

    mm_lock();
    r = mm_mlockall__locked(mm);
    mm_unlock();
    return r;
}

int mm_munlockall(struct mm_struct *mm)
{
    int r;

    mm_lock();
    r = mm_munlockall__locked(mm);
    mm_unlock();
    return r;
}

int mm_madvise(struct mm_struct *mm, u64 addr, u64 len, int advice)
{
    int r;

    mm_lock();
    r = mm_madvise__locked(mm, addr, len, advice);
    mm_unlock();
    return r;
}

int mm_mincore(struct mm_struct *mm, u64 addr, u64 len, u8 *vec)
{
    int r;

    mm_lock();
    r = mm_mincore__locked(mm, addr, len, vec);
    mm_unlock();
    return r;
}

u64 mm_mremap(struct mm_struct *mm, u64 old_addr, u64 old_len, u64 new_len,
              u64 flags, u64 new_addr)
{
    u64 r;

    mm_lock();
    r = mm_mremap__locked(mm, old_addr, old_len, new_len, flags, new_addr);
    mm_unlock();
    return r;
}

