#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/mm.h>
#include <freax/mm_types.h>
#include <freax/sched.h>
#include <freax/panic.h>
#include <freax/user.h>
#include <freax/fs.h>
#include <asm/idt.h>
#include <asm/cpu.h>
#include <asm/pgtable.h>
#include <asm/smp.h>

#define PF_PRESENT 0x1ull
#define PF_WRITE   0x2ull
#define PF_USER    0x4ull
#define PF_INSTR   0x10ull

static struct task *fault_task(void)
{
    struct task *t = sched_current();

    return (t && (t->flags & TF_USER)) ? t : NULL;
}

static bool cow_break(struct mm_struct *mm, u64 va, u64 *pte)
{
    u64 entry = *pte;
    u64 flags = entry & ~PTE_ADDR_MASK;
    u64 old_pa = entry & PTE_ADDR_MASK;
    struct page *old_page = phys_to_page(old_pa);
    struct page *new_page;
    u64 pa;

    if (!(flags & PTE_SOFT_COW))
        return false;
    new_page = alloc_page(MIGRATE_UNMOVABLE);
    if (!new_page)
        return false;
    memcpy(page_address(new_page), __va(old_pa), PAGE_SIZE);
    pa = __pa(page_address(new_page));
    *pte = pa | ((flags & ~PTE_SOFT_COW) | PTE_WRITABLE);
    if (old_page)
        put_page(old_page);
    smp_tlb_flush_user(mm->pml4_phys, va, 1);
    return true;
}

static bool demand_file(struct mm_struct *mm, const struct vm_area *vma,
                        u64 va, u64 *pte, u32 vma_flags)
{
    struct page *page;
    u64 flags = 0;

    if ((vma_flags & VM_SHARED) && vma->file_inode) {
        u64 off = vma->file_offset + (va - vma->start);

        page = ramfs_inode_shm_page((struct ramfs_inode *)vma->file_inode,
                                    (usize)(off >> PAGE_SHIFT));
        if (!page)
            return false;
        if (vma_flags & VM_WRITE)
            flags |= PTE_WRITABLE;
        if (!(vma_flags & VM_EXEC) && (read_msr(MSR_EFER) & EFER_NXE))
            flags |= PTE_NX;
        if (!mm_map_page(mm, va, __pa(page_address(page)), flags)) {
            put_page(page);
            return false;
        }
        invlpg(va);
        return true;
    }
    {
        u64 fkey = 0;
        bool private_file = !(vma_flags & VM_SHARED) && vma->file[0];
        bool writable = (vma_flags & VM_WRITE) != 0;

        if (private_file) {
            fkey = file_page_cache_key(vma->file,
                    vma->file_offset + (va - vma->start));
            page = file_page_cache_lookup(fkey);
            if (page) {
                if (!(vma_flags & VM_EXEC) &&
                    (read_msr(MSR_EFER) & EFER_NXE))
                    flags |= PTE_NX;
                if (writable)
                    flags |= PTE_SOFT_COW;
                if (!mm_map_page(mm, va, __pa(page_address(page)), flags)) {
                    put_page(page);
                    return false;
                }
                invlpg(va);
                return true;
            }
        }
        if (private_file) {
            const u32 prefetch_order = 4; /* 16 pages = 64 KiB */
            const u32 prefetch_pages = 16;
            u32 np = 1;
            u8 *buf = NULL;
            bool ok = false;
            for (u32 i = 1; i < prefetch_pages; i++) {
                if (va + (u64)(i + 1) * PAGE_SIZE > vma->end)
                    break;
                np++;
            }
            if (np > 1)
                buf = alloc_pages_va(prefetch_order);
            if (buf) {
                memset(buf, 0, (usize)np * PAGE_SIZE);
                ok = mm_file_read_range(vma, va, buf, (usize)np * PAGE_SIZE);
            }
            if (!buf || !ok) {
                if (buf)
                    free_pages_va(buf, prefetch_order);
                page = alloc_zeroed_page(MIGRATE_UNMOVABLE);
                if (!page)
                    return false;
                if (!mm_file_read_page(vma, va, page_address(page))) {
                    put_page(page);
                    return false;
                }
                if (!(vma_flags & VM_EXEC) && (read_msr(MSR_EFER) & EFER_NXE))
                    flags |= PTE_NX;
                if (writable)
                    flags |= PTE_SOFT_COW;
                file_page_cache_insert(fkey, page);
                if (!mm_map_page(mm, va, __pa(page_address(page)), flags)) {
                    put_page(page);
                    return false;
                }
                invlpg(va);
                return true;
            }
            page = NULL;
            for (u32 i = 0; i < np; i++) {
                u64 pva = va + (u64)i * PAGE_SIZE;
                u64 pkey = (i == 0) ? fkey :
                    file_page_cache_key(vma->file,
                        vma->file_offset + (pva - vma->start));
                struct page *pg = NULL;

                pg = alloc_zeroed_page(MIGRATE_UNMOVABLE);
                if (!pg)
                    break;
                memcpy(page_address(pg), buf + (usize)i * PAGE_SIZE,
                       PAGE_SIZE);
                if (i == 0) {
                    page = pg;
                    file_page_cache_insert(pkey, page);
                } else {
                    file_page_cache_insert(pkey, pg);
                    put_page(pg);
                }
            }
            free_pages_va(buf, prefetch_order);
            if (!page)
                return false;
            if (!(vma_flags & VM_EXEC) && (read_msr(MSR_EFER) & EFER_NXE))
                flags |= PTE_NX;
            if (writable)
                flags |= PTE_SOFT_COW;
            if (!mm_map_page(mm, va, __pa(page_address(page)), flags)) {
                put_page(page);
                return false;
            }
            invlpg(va);
            return true;
        }
        page = alloc_zeroed_page(MIGRATE_UNMOVABLE);
        if (!page)
            return false;
        {
        }
        if (!mm_file_read_page(vma, va, page_address(page))) {
            put_page(page);
            return false;
        }
        if (!private_file && writable)
            flags |= PTE_WRITABLE;
        if (!(vma_flags & VM_EXEC) && (read_msr(MSR_EFER) & EFER_NXE))
            flags |= PTE_NX;
        if (private_file)
            file_page_cache_insert(fkey, page);
        if (!mm_map_page(mm, va, __pa(page_address(page)), flags)) {
            put_page(page);
            return false;
        }
        invlpg(va);
        return true;
    }
}

static bool demand_zero(struct mm_struct *mm, u64 va, u64 *pte, u32 vma_flags)
{
    struct page *page;
    u64 flags = 0;

    page = alloc_zeroed_page(MIGRATE_UNMOVABLE);
    if (!page)
        return false;
    if (vma_flags & VM_WRITE)
        flags |= PTE_WRITABLE;
    if (!(vma_flags & VM_EXEC) && (read_msr(MSR_EFER) & EFER_NXE))
        flags |= PTE_NX;
    if (!mm_map_page(mm, va, __pa(page_address(page)), flags)) {
        free_page(page);
        return false;
    }
    invlpg(va);
    return true;
}

static bool ensure_user_page_inner(struct mm_struct *mm, u64 va, bool write);

static bool ensure_user_page(struct mm_struct *mm, u64 va, bool write);

static bool mm_handle_fault_inner(struct pt_regs *regs, u64 va)
{
    u64 page_va = va & PAGE_MASK;
    u64 err = regs->error;
    struct task *t = fault_task();
    const struct vm_area *vma;
    u64 *pte;

    if (!t || !t->mm)
        return false;
    if (va >= USER_TOP)
        return false;
    if (!(err & PF_USER)) {
        /* uaccess paths still dereference user pointers directly; resolve
         * lazy anonymous/file pages on behalf of the kernel as well. */
        u64 pva = va & PAGE_MASK;
        const struct vm_area *kv = mm_find_vma(t->mm, pva);

        if (kv && (kv->flags & VM_USER) &&
            (!(err & PF_WRITE) || (kv->flags & VM_WRITE)) &&
            ensure_user_page(t->mm, pva, (err & PF_WRITE) != 0))
            return true;
        return false;
    }
    vma = mm_find_vma(t->mm, page_va);
    if (!vma)
        return false;
    if ((err & PF_WRITE) && !(vma->flags & VM_WRITE))
        return false;
    pte = mm_walk_pte(t->mm, page_va);
    if (pte && (*pte & PTE_PRESENT)) {
        u64 pv = *pte;

        if ((err & PF_WRITE) && (pv & PTE_SOFT_COW))
            return cow_break(t->mm, page_va, pte);
        /* Another thread may have installed the page between our hardware
         * fault and acquiring the mm lock, leaving a stale TLB entry. */
        if (!(err & PF_PRESENT))
            return true;
        if ((err & PF_WRITE) && (pv & PTE_WRITABLE)) {
            invlpg(page_va);
            return true;
        }
        if ((err & PF_INSTR) && !(pv & PTE_NX)) {
            invlpg(page_va);
            return true;
        }
        return false;
    }
    if (vma->flags & VM_FILE)
        return (vma->flags & VM_READ) ?
               demand_file(t->mm, vma, page_va, pte, vma->flags) : false;
    if (err & PF_WRITE) {
        if (!demand_zero(t->mm, page_va, pte, vma->flags))
            return false;
        return true;
    }
    if (vma->flags & VM_READ)
        return demand_zero(t->mm, page_va, pte, vma->flags);
    return false;
}

static bool ensure_user_page_inner(struct mm_struct *mm, u64 va, bool write)
{
    const struct vm_area *vma = mm_find_vma(mm, va);
    u64 *pte;

    if (va >= USER_TOP || !vma || !(vma->flags & VM_USER) ||
        (write && !(vma->flags & VM_WRITE)))
        return false;
    pte = mm_walk_pte(mm, va);

    if (pte && (*pte & PTE_PRESENT)) {
        if (!(*pte & PTE_USER))
            return false;
        if (!write)
            return true;
        if (*pte & PTE_SOFT_COW)
            return cow_break(mm, va, pte);
        return (*pte & PTE_WRITABLE) != 0;
    }
    if (!vma)
        return false;
    if (vma->flags & VM_FILE)
        return demand_file(mm, vma, va, pte, vma->flags);
    return demand_zero(mm, va, pte, write ? (vma->flags | VM_WRITE) : vma->flags);
}

static int copy_to_user_inner(void *uaddr, const void *kaddr, usize len)
{
    struct task *t = sched_current();
    u64 va = (u64)(uintptr_t)uaddr;
    const u8 *src = kaddr;

    if (!t || !t->mm || (len && (va >= USER_TOP || len > USER_TOP - va)))
        return -EFAULT;
    while (len) {
        u64 page = va & PAGE_MASK;
        usize off = (usize)(va - page);
        usize n = PAGE_SIZE - off;

        if (n > len)
            n = len;
        if (!ensure_user_page(t->mm, page, true))
            return -EFAULT;
        memcpy((u8 *)(uintptr_t)(page + off), src, n);
        va += n;
        src += n;
        len -= n;
    }
    return 0;
}

static int copy_from_user_inner(void *kaddr, const void *uaddr, usize len)
{
    struct task *t = sched_current();
    u64 va = (u64)(uintptr_t)uaddr;
    u8 *dst = kaddr;

    if (!t || !t->mm || (len && (va >= USER_TOP || len > USER_TOP - va)))
        return -EFAULT;
    while (len) {
        u64 page = va & PAGE_MASK;
        usize off = (usize)(va - page);
        usize n = PAGE_SIZE - off;

        if (n > len)
            n = len;
        if (!ensure_user_page(t->mm, page, false))
            return -EFAULT;
        memcpy(dst, (const u8 *)(uintptr_t)(page + off), n);
        va += n;
        dst += n;
        len -= n;
    }
    return 0;
}

static bool ensure_user_page(struct mm_struct *mm, u64 va, bool write)
{
    bool r;

    mm_lock();
    r = ensure_user_page_inner(mm, va, write);
    mm_unlock();
    return r;
}

void mm_debug_vma_near(struct mm_struct *mm, u64 va)
{
    const struct vm_area *v;
    u64 lo = va > 0x200000ull ? va - 0x200000ull : 0;
    u64 hi = va + 0x200000ull;
    int count = 0;
    u64 contain = 0;

    if (!mm)
        return;
    mm_lock();
    list_for_each_entry(v, &mm->vmas, node) {
        count++;
        if (v->start <= va && v->end > va)
            contain = 1;
        if (v->end >= lo && v->start <= hi) {
            pr_err("  vma %lx-%lx f=%x %s\n", v->start, v->end,
                   v->flags, (v->flags & VM_FILE) ? v->file : "");
        }
    }
    pr_err("  vma total=%d contain=%lx\n", count, contain);
    mm_unlock();
}

bool mm_handle_fault_at(struct pt_regs *regs, u64 va)
{
    bool r;

    mm_lock();
    r = mm_handle_fault_inner(regs, va);
    mm_unlock();
    return r;
}

bool mm_handle_fault(struct pt_regs *regs)
{
    return mm_handle_fault_at(regs, read_cr2());
}

bool mm_prefault_file(struct mm_struct *mm, const char *path)
{
    struct vm_area *vma;
    bool any = false;

    if (!mm || !path || !path[0])
        return false;
    mm_lock();
    list_for_each_entry(vma, &mm->vmas, node) {
        if (!(vma->flags & VM_FILE) || strcmp(vma->file, path) != 0)
            continue;
        for (u64 va = vma->start; va < vma->end; va += PAGE_SIZE) {
            u64 *pte = mm_walk_pte(mm, va);

            if (pte && (*pte & PTE_PRESENT))
                continue;
            (void)demand_file(mm, vma, va, pte, vma->flags);
        }
        any = true;
    }
    mm_unlock();
    return any;
}

int copy_to_user(void *uaddr, const void *kaddr, usize len)
{
    int r;

    mm_lock();
    r = copy_to_user_inner(uaddr, kaddr, len);
    mm_unlock();
    return r;
}

int copy_from_user(void *kaddr, const void *uaddr, usize len)
{
    int r;

    mm_lock();
    r = copy_from_user_inner(kaddr, uaddr, len);
    mm_unlock();
    return r;
}

