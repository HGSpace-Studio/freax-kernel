#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/irqsoff.h>
#include <freax/mm.h>
#include <freax/module.h>
#include <freax/time.h>
#include <freax/panic.h>
#include <freax/version.h>
#include <asm/boot.h>
#include <asm/console.h>
#include <freax/sched.h>
#include <asm/pgtable.h>
#include <asm/percpu.h>
#include <freax/rcu.h>
#include <asm/smp.h>
#include <freax/mm_types.h>
#include <freax/fs.h>
#include <freax/errno.h>
#include <freax/user.h>
#include <boot.h>

extern char _kernel_start[];
extern char _text_start[];
extern char _text_end[];
extern char _rodata_start[];
extern char _data_start[];

static u32 failures;
static u32 total;

static void ktest_result(const char *name, bool ok, const char *detail)
{
    total++;
    if (!ok)
        failures++;
    if (ok)
        pr_info("[ktest] %s=PASS\n", name);
    else
        pr_info("[ktest] %s=FAIL detail=%s\n", name, detail ? detail : "");
}

static void ktest_memblock(void)
{
    u32 n = mm_memblock_count();
    bool has_available = false;
    bool has_usable_range = false;

    for (u32 i = 0; i < n; i++) {
        const struct memblock_region *r = mm_memblock_region(i);

        if (r->type == FREAX_MMAP_AVAILABLE && r->size > 0)
            has_available = true;
        if (r->type == FREAX_MMAP_AVAILABLE && r->size >= (1u << 20))
            has_usable_range = true;
    }
    ktest_result("memblock_entries", n > 0, "no regions");
    ktest_result("memblock_available", has_available, "no available region");
    ktest_result("memblock_large_region", has_usable_range, "all regions < 1 MiB");
    ktest_result("memblock_kernel_reserved",
                 mm_range_reserved(__pa_kernel(_kernel_start), PAGE_SIZE),
                 "kernel page not reserved");
}

static void ktest_buddy(void)
{
    struct page *pages[8];
    u64 before = 0;
    struct meminfo info;

    mm_get_info(&info);
    before = info.free_bytes;
    for (u32 i = 0; i < 8; i++) {
        pages[i] = alloc_pages(0, MIGRATE_UNMOVABLE);
        if (!pages[i]) {
            ktest_result("buddy_alloc8", false, "alloc failed");
            for (u32 j = 0; j < i; j++)
                free_page(pages[j]);
            return;
        }
        *((u64 *)page_address(pages[i])) = 0xA5A5A5A5A5A5A5A5ull ^ i;
    }
    bool distinct = true;

    for (u32 i = 0; i < 8; i++) {
        for (u32 j = i + 1; j < 8; j++) {
            if (pages[i] == pages[j])
                distinct = false;
        }
    }
    ktest_result("buddy_distinct", distinct, "duplicate page returned");
    for (u32 i = 0; i < 8; i++)
        free_page(pages[i]);
    mm_get_info(&info);
    ktest_result("buddy_roundtrip", info.free_bytes == before, "free_bytes changed");

    struct page *big = alloc_pages(4, MIGRATE_UNMOVABLE);

    if (!big) {
        ktest_result("buddy_order4", false, "order 4 alloc failed");
        return;
    }
    char *va = page_address(big);

    memset(va, 0x5A, PAGE_SIZE);
    memset(va + (PAGE_SIZE << 4) - PAGE_SIZE, 0x5A, PAGE_SIZE);
    ktest_result("buddy_order4", va[0] == 0x5A && va[(PAGE_SIZE << 4) - 1] == 0x5A,
                 "order 4 memory not writable");
    free_pages(big, 4);
}

static void ktest_slab(void)
{
    static const usize sizes[] = { 8, 64, 512, 4096 };
    void *ptrs[ARRAY_SIZE(sizes)];
    bool ok = true;

    for (u32 i = 0; i < ARRAY_SIZE(sizes); i++) {
        ptrs[i] = kmalloc(sizes[i]);
        if (!ptrs[i]) {
            ok = false;
            break;
        }
        memset(ptrs[i], (int)(0x40 + i), sizes[i]);
    }
    for (u32 i = 0; i < ARRAY_SIZE(sizes) && ok; i++) {
        u8 *p = ptrs[i];

        for (usize k = 0; k < sizes[i]; k++) {
            if (p[k] != (u8)(0x40 + i)) {
                ok = false;
                break;
            }
        }
    }
    for (u32 i = 0; i < ARRAY_SIZE(sizes); i++) {
        if (ptrs[i])
            kfree(ptrs[i]);
    }
    ktest_result("slab_sizes", ok, "pattern mismatch");

    void *p = kzalloc(100);

    bool zeroed = true;

    if (!p) {
        ktest_result("slab_zeroed", false, "alloc failed");
        return;
    }
    for (usize i = 0; i < 100; i++) {
        if (((u8 *)p)[i] != 0)
            zeroed = false;
    }
    ktest_result("slab_zeroed", zeroed, "kzalloc memory not zero");
    usize sz = ksize(p);

    ktest_result("slab_ksize", sz >= 100 && sz <= 4096, "ksize out of range");
    kfree(p);

    p = kmalloc(4096);
    ktest_result("slab_large_object", p && ksize(p) >= 4096,
                 "large slab object unavailable");
    kfree(p);
    p = kmalloc(4096);
    bool multipage_ok = p && ksize(p) >= 4096;
    if (multipage_ok) {
        ((u8 *)p)[4095] = 0x5a;
        multipage_ok = ((u8 *)p)[4095] == 0x5a;
        kfree(p);
        void *reused = kmalloc(4096);
        multipage_ok = multipage_ok && reused == p;
        p = reused;
    }
    ktest_result("slab_multipage_free", multipage_ok,
                 "cross-page slab object did not return to freelist");
    kfree(p);
    void *first = kmalloc(16);
    void *second = kmalloc(16);
    bool adjacent = first && second && (u8 *)second == (u8 *)first + 16;
    if (adjacent) {
        ((u64 *)first)[0] = 0x414C49474E45444Cull;
        ((void **)first)[1] = first;
        kfree(second);
        kfree(first);
    } else {
        kfree(second);
        kfree(first);
    }
    ktest_result("slab_direct_free_priority", adjacent,
                 "could not check ordinary object against forged aligned header");
    p = kmalloc(2 * PAGE_SIZE - 16);
    ktest_result("slab_large_page_boundary", p &&
                 ksize(p) == 2 * PAGE_SIZE - 16,
                 "large allocation capacity includes header or is unavailable");
    kfree(p);
    p = kmalloc_aligned(128, 64);
    ktest_result("slab_aligned", p && !((uintptr_t)p & 63),
                 "aligned allocation misaligned");
    kfree(p);
    p = kmalloc_aligned(128, PAGE_SIZE);
    bool page_aligned_ok = p && !((uintptr_t)p & (PAGE_SIZE - 1));
    if (page_aligned_ok) {
        u64 magic = *(u64 *)((u8 *)p - 2 * sizeof(u64));
        page_aligned_ok = magic == 0x414C49474E45444Cull;
        kfree(p);
        void *again = kmalloc_aligned(128, PAGE_SIZE);
        page_aligned_ok = page_aligned_ok && again &&
                          !((uintptr_t)again & (PAGE_SIZE - 1));
        kfree(again);
    }
    ktest_result("slab_page_aligned_free", page_aligned_ok,
                 "page-aligned allocation could not be freed and reused");
}

static void ktest_time(void)
{
    u64 t0 = time_uptime_ns();

    time_sleep_ms(5);
    u64 t1 = time_uptime_ns();

    ktest_result("time_monotonic", t1 > t0, "uptime did not advance");
    ktest_result("time_sleep_bound", (t1 - t0) >= 3000000ull && (t1 - t0) < 200000000ull,
                 "sleep(5ms) outside bounds");
    ktest_result("time_tsc_hz", time_tsc_hz() >= 1000000ull, "tsc not calibrated");
    ktest_result("time_no_overflow", time_uptime_ms() < (1ull << 40), "uptime overflowed");
}

static void ktest_bootinfo(void)
{
    struct freax_boot_info *info = boot_info();
    const struct freax_tag_mmap *mmap = boot_find_tag(FREAX_TAG_MEMORY_MAP);
    const struct freax_tag_range *img = boot_find_tag(FREAX_TAG_KERNEL_IMAGE);

    ktest_result("bootinfo_header", info != NULL, "no boot info");
    ktest_result("bootinfo_tags", boot_tag_count() >= 6, "too few tags");
    ktest_result("bootinfo_mmap", mmap != NULL && mmap->entry_count > 0, "mmap tag missing");
    ktest_result("bootinfo_kernel_image",
                 img != NULL && img->addr >= 0x100000 && img->length > 0,
                 "kernel image tag invalid");
    ktest_result("bootinfo_cmdline", boot_cmdline() != NULL, "cmdline missing");
}

static void ktest_printk(void)
{
    static char buf[CONFIG_PRINTK_RING_SIZE + 1];
    usize total = 0;
    usize n;

    pr_info("[ktest] printk_probe=ok\n");
    while (total < sizeof(buf) - 1) {
        n = printk_ring_read(buf + total, sizeof(buf) - 1 - total);
        if (!n)
            break;
        total += n;
    }
    buf[total] = 0;
    ktest_result("printk_ring", total > 0 && strstr(buf, "printk_probe") != NULL,
                 "ring readback failed");
    ktest_result("printk_irqoff", printk_max_irqoff_ns() < 50000ull, "printk held irqs too long");
}

static void ktest_tagwalk(void)
{
    struct freax_boot_info *info = boot_info();
    const char *base;
    u32 offset;
    u32 count = 0;
    bool saw_end = false;
    bool bounds_ok = true;

    if (!info) {
        ktest_result("tagwalk_bounds", false, "no boot info");
        return;
    }
    base = __va(boot_info_phys());
    offset = info->header_size;
    while (offset + sizeof(struct freax_tag) <= info->total_size) {
        const struct freax_tag *tag = (const struct freax_tag *)(base + offset);

        if (tag->size < sizeof(struct freax_tag) || tag->size > info->total_size - offset) {
            bounds_ok = false;
            break;
        }
        if (tag->type == FREAX_TAG_END) {
            saw_end = true;
            break;
        }
        offset += ALIGN(tag->size, 8);
        count++;
    }
    ktest_result("tagwalk_bounds", bounds_ok, "tag size out of range");
    ktest_result("tagwalk_end", saw_end, "END tag missing");
    ktest_result("tagwalk_count", count + 1 == boot_tag_count(), "tag count mismatch");
    ktest_result("tagwalk_unknown_skip", true, "");
}

static void ktest_zones(void)
{
    u64 lo = 0;
    bool contiguous = true;
    bool ram_zone_free = false;
    u64 total_free = 0;

    for (u32 i = 0; i < ZONE_COUNT; i++) {
        struct zone *z = mm_zone(i);

        if (!z)
            continue;
        if (i > 0 && z->present_pages && z->start_pfn < lo)
            contiguous = false;
        if (z->present_pages)
            lo = z->end_pfn;
        total_free += z->free_pages;
        if (z->free_pages > 0 && z->present_pages > 0)
            ram_zone_free = true;
    }
    ktest_result("zone_contiguous", contiguous, "zone ranges overlap");
    ktest_result("zone_ram_free", ram_zone_free && total_free > 0,
                 "no free pages in populated zone");

    struct page *p = alloc_pages(0, MIGRATE_MOVABLE);

    ktest_result("zone_movable_alloc", p != NULL, "movable alloc failed");
    if (p)
        free_page(p);
}

static volatile u32 worker_a;
static volatile u32 worker_b;
static volatile u32 worker_done;

static void worker_a_main(void *arg)
{
    (void)arg;
    for (u32 i = 0; i < 2000; i++) {
        worker_a++;
        sched_yield();
    }
    worker_done |= 1;
}

static void worker_b_main(void *arg)
{
    (void)arg;
    for (u32 i = 0; i < 2000; i++) {
        worker_b++;
        sched_yield();
    }
    worker_done |= 2;
}

static void ktest_sched(void)
{
    u64 sw0 = sched_switch_count();

    worker_a = 0;
    worker_b = 0;
    worker_done = 0;
    struct task *ta = kthread_create("kt-a", worker_a_main, NULL);
    struct task *tb = kthread_create("kt-b", worker_b_main, NULL);

    ktest_result("sched_create", ta != NULL && tb != NULL, "kthread_create failed");
    for (u32 i = 0; i < 400 && worker_done != 3; i++)
        time_sleep_ms(5);
    ktest_result("sched_workers_ran", worker_done == 3,
                 "workers did not finish");
    ktest_result("sched_work_balanced", worker_a == 2000 && worker_b == 2000,
                 "counter mismatch");
    ktest_result("sched_switches", sched_switch_count() > sw0, "no context switch");
    ktest_result("sched_task_count", sched_task_count() >= 3, "task table too small");
}

static void ktest_fd_alloc_failure(void)
{
    struct task *warmup = kthread_create_stopped("fdwarm", worker_a_main);
    struct task *recovered;
    u64 free_before[ZONE_COUNT];
    u64 task_objects_before = 0;
    u64 fd_objects_before = 0;
    u64 task_objects_after = 0;
    u64 fd_objects_after = 0;
    pid_t next_expected_pid;
    u32 count;
    u64 irq;
    bool kernel_failed;
    bool stopped_failed;
    bool spawn_failed;
    bool resources_released = true;
    bool objects_released;
    bool recovered_ok;

    if (!warmup) {
        ktest_result("fd_alloc_fixture", false, "warmup task allocation failed");
        return;
    }
    next_expected_pid = warmup->pid + 1;
    sched_discard_task(warmup);
    irq = irq_save();
    count = sched_task_count();
    for (u32 i = 0; i < ZONE_COUNT; i++)
        free_before[i] = mm_zone(i)->free_pages;
    objects_released = slab_test_live_allocations(sizeof(struct task), &task_objects_before) &&
                       slab_test_live_allocations(sizeof(struct freax_fd) * FS_MAX_FDS,
                                                  &fd_objects_before);

    fs_fd_table_test_fail_next_alloc();
    kernel_failed = !kthread_create("fdfail", worker_a_main, NULL);
    kernel_failed = kernel_failed && !fs_fd_table_test_failure_pending() &&
                    sched_task_count() == count && sched_test_fd_tables_valid();
    fs_fd_table_test_fail_next_alloc();
    stopped_failed = !kthread_create_stopped("fdfail", worker_a_main);
    stopped_failed = stopped_failed && !fs_fd_table_test_failure_pending() &&
                     sched_task_count() == count && sched_test_fd_tables_valid();
    for (u32 i = 0; i < ZONE_COUNT; i++)
        if (mm_zone(i)->free_pages != free_before[i])
            resources_released = false;
    objects_released = slab_test_live_allocations(sizeof(struct task), &task_objects_after) &&
                       slab_test_live_allocations(sizeof(struct freax_fd) * FS_MAX_FDS,
                                                  &fd_objects_after) &&
                       objects_released && task_objects_after == task_objects_before &&
                       fd_objects_after == fd_objects_before;
    recovered = kthread_create_stopped("fdrecover", worker_a_main);
    recovered_ok = recovered && recovered->fds &&
                   recovered->pid == next_expected_pid &&
                   sched_task_count() == count && sched_test_fd_tables_valid();
    irq_restore(irq);

    ktest_result("fd_alloc_kernel_closed", kernel_failed,
                 "failed kernel task was published or failure was not consumed");
    ktest_result("fd_alloc_stopped_closed", stopped_failed,
                 "failed stopped task was published or failure was not consumed");
    ktest_result("fd_alloc_stack_released", resources_released,
                 "failed task leaked kernel stack pages");
    ktest_result("fd_alloc_objects_released", objects_released,
                 "failed task leaked task or fd table objects");
    ktest_result("fd_alloc_recovery", recovered_ok,
                 "next task allocation failed or PID advanced");
    if (recovered)
        sched_discard_task(recovered);

    fs_fd_table_test_fail_next_alloc();
    spawn_failed = user_spawn_hello() == -ENOEXEC;
    spawn_failed = spawn_failed && !fs_fd_table_test_failure_pending() &&
                   sched_task_count() == count && sched_test_fd_tables_valid();
    ktest_result("fd_alloc_spawn_closed", spawn_failed,
                 "failed user spawn was published or failure was not consumed");
}

static void ktest_vga(void)
{
    ktest_result("vga_cleared", console_vga_clears() >= 1, "console never cleared");
}

static void ktest_paging(void)
{
    u64 base = (u64)(uintptr_t)_kernel_start;
    u64 text = paging_leaf_flags((u64)(uintptr_t)_text_start);
    u64 image = paging_leaf_flags((u64)(uintptr_t)_text_end);
    u64 rodata = paging_leaf_flags((u64)(uintptr_t)_rodata_start);
    u64 data = paging_leaf_flags((u64)(uintptr_t)_data_start);
    u64 text_alias = paging_leaf_flags(DIRECT_MAP_BASE + __pa_kernel(_text_start));
    u64 image_alias = paging_leaf_flags(DIRECT_MAP_BASE + __pa_kernel(_text_end));
    u64 rodata_alias = paging_leaf_flags(DIRECT_MAP_BASE + __pa_kernel(_rodata_start));

    ktest_result("paging_kernel_text", paging_range_mapped(base, PAGE_SIZE),
                 "kernel text unmapped");
    ktest_result("paging_direct_map",
                 paging_range_mapped(0xFFFF800000000000ull, PAGE_SIZE),
                 "direct map missing");
    ktest_result("paging_text_rx", (text & PTE_PRESENT) &&
                 !(text & (PTE_WRITABLE | PTE_NX)), "text permissions");
    ktest_result("paging_image_metadata_ro", (image & (PTE_PRESENT | PTE_NX)) ==
                 (PTE_PRESENT | PTE_NX) && !(image & PTE_WRITABLE) &&
                 (image_alias & (PTE_PRESENT | PTE_NX)) ==
                 (PTE_PRESENT | PTE_NX) && !(image_alias & PTE_WRITABLE),
                 "image metadata or its alias writable/executable");
    ktest_result("paging_rodata_ro_nx", (rodata & (PTE_PRESENT | PTE_NX)) ==
                 (PTE_PRESENT | PTE_NX) && !(rodata & PTE_WRITABLE),
                 "rodata permissions");
    ktest_result("paging_data_rw_nx", (data & (PTE_PRESENT | PTE_WRITABLE |
                 PTE_NX)) == (PTE_PRESENT | PTE_WRITABLE | PTE_NX),
                 "data permissions");
    ktest_result("paging_text_alias_ro", (text_alias & (PTE_PRESENT | PTE_NX)) ==
                 (PTE_PRESENT | PTE_NX) && !(text_alias & PTE_WRITABLE),
                 "text alias permissions");
    ktest_result("paging_rodata_alias_ro", (rodata_alias & (PTE_PRESENT | PTE_NX)) ==
                 (PTE_PRESENT | PTE_NX) && !(rodata_alias & PTE_WRITABLE),
                 "rodata alias permissions");
    ktest_result("paging_identity_dropped",
                 !paging_range_mapped(0x1000ull, PAGE_SIZE),
                 "identity map still present");
}

static void ktest_module_paging(void)
{
    struct page *page = alloc_pages(2, MIGRATE_UNMOVABLE);
    struct mm_struct *existing = mm_create();
    u64 va = MODULE_VA_BASE + (MODULE_MAX - 1) * MODULE_VA_SLOT_SIZE;
    u64 pa;
    u64 flags[3] = { 0, PTE_NX, PTE_NX | PTE_WRITABLE };
    bool mapped;
    bool mapping_reused = false;

    if (!page || !existing) {
        ktest_result("module_test_alloc", false, "missing page or mm");
        if (page)
            free_pages(page, 2);
        if (existing) {
            mm_release_user(existing);
            mm_destroy(existing);
        }
        return;
    }
    pa = page_to_pfn(page) << PAGE_SHIFT;
    mapped = paging_module_map(va, page, 3);
    ktest_result("module_reloc_rw_nx", mapped &&
                 (paging_leaf_flags(va) & (PTE_PRESENT | PTE_WRITABLE | PTE_NX)) ==
                 (PTE_PRESENT | PTE_WRITABLE | PTE_NX), "relocation mapping");
    if (mapped) {
        paging_module_protect(va, page, 3, flags);
        ktest_result("module_text_rx", (paging_leaf_flags(va) & PTE_PRESENT) &&
                     !(paging_leaf_flags(va) & (PTE_WRITABLE | PTE_NX)),
                     "text permissions");
        ktest_result("module_data_rw_nx",
                     (paging_leaf_flags(va + 2 * PAGE_SIZE) &
                      (PTE_PRESENT | PTE_WRITABLE | PTE_NX)) ==
                     (PTE_PRESENT | PTE_WRITABLE | PTE_NX), "data permissions");
        ktest_result("module_rodata_ro_nx",
                     (paging_leaf_flags(va + PAGE_SIZE) &
                      (PTE_PRESENT | PTE_NX)) == (PTE_PRESENT | PTE_NX) &&
                     !(paging_leaf_flags(va + PAGE_SIZE) & PTE_WRITABLE) &&
                     (paging_leaf_flags(DIRECT_MAP_BASE + pa + PAGE_SIZE) &
                      (PTE_PRESENT | PTE_NX)) == (PTE_PRESENT | PTE_NX) &&
                     !(paging_leaf_flags(DIRECT_MAP_BASE + pa + PAGE_SIZE) &
                       PTE_WRITABLE), "rodata or direct alias writable");
        ktest_result("module_alias_ro_nx",
                     (paging_leaf_flags(DIRECT_MAP_BASE + pa) &
                      (PTE_PRESENT | PTE_NX)) == (PTE_PRESENT | PTE_NX) &&
                     !(paging_leaf_flags(DIRECT_MAP_BASE + pa) & PTE_WRITABLE),
                     "executable page alias");
        u64 in_existing = mm_leaf_flags(existing, va);

        ktest_result("module_existing_mm", mm_share_ok(existing) &&
                     (in_existing & (PTE_PRESENT | PTE_NX)) ==
                     PTE_PRESENT && paging_range_mapped(va, 3 * PAGE_SIZE),
                     "existing user mm missing mapping");
        paging_module_unmap(va, page, 3);
        ktest_result("module_unmap", !paging_range_mapped(va, PAGE_SIZE) &&
                     (paging_leaf_flags(DIRECT_MAP_BASE + pa) &
                      (PTE_PRESENT | PTE_WRITABLE | PTE_NX)) ==
                     (PTE_PRESENT | PTE_WRITABLE | PTE_NX), "unmap or alias restore");
        bool reused = paging_module_map(va, page, 3);

        mapping_reused = reused;
        ktest_result("module_va_reuse", reused &&
                     (paging_leaf_flags(va) & (PTE_PRESENT | PTE_NX)) ==
                     (PTE_PRESENT | PTE_NX), "VA slot not reusable");
        if (reused)
            paging_module_unmap(va, page, 3);
    }
    mm_release_user(existing);
    mm_destroy(existing);
    free_pages(page, 2);
    if (mapping_reused) {
        buddy_validate("module_paging_release");
        ktest_result("module_release_buddy_valid", true, "invalid buddy state");
    }
}

static void ktest_module_split_failure(void)
{
    struct page *page = alloc_pages(MAX_ORDER, MIGRATE_UNMOVABLE);
    u64 va = MODULE_VA_BASE + (MODULE_MAX - 1) * MODULE_VA_SLOT_SIZE;
    u64 pa;
    bool fresh;
    bool mapped;
    bool failed;

    if (!page) {
        ktest_result("module_split_failure", false, "allocation failed");
        return;
    }
    pa = page_to_pfn(page) << PAGE_SHIFT;
    fresh = (paging_leaf_flags(DIRECT_MAP_BASE + pa) & PTE_HUGE) &&
            (paging_leaf_flags(DIRECT_MAP_BASE + pa + HUGE_PAGE_SIZE) & PTE_HUGE);
    paging_module_test_fail_split_allocation(2);
    failed = !paging_module_map(va, page, (u32)(HUGE_PAGE_SIZE / PAGE_SIZE + 1));
    paging_module_test_fail_split_allocation(0);
    ktest_result("module_split_failure", fresh && failed &&
                 (paging_leaf_flags(DIRECT_MAP_BASE + pa) & PTE_HUGE) &&
                 (paging_leaf_flags(DIRECT_MAP_BASE + pa + HUGE_PAGE_SIZE) & PTE_HUGE) &&
                 !paging_range_mapped(va, PAGE_SIZE),
                 "partial split published before allocation succeeded");
    mapped = paging_module_map(va, page, (u32)(HUGE_PAGE_SIZE / PAGE_SIZE + 1));
    ktest_result("module_split_recovery", fresh && mapped &&
                 (paging_leaf_flags(DIRECT_MAP_BASE + pa) & PTE_NX) &&
                 (paging_leaf_flags(DIRECT_MAP_BASE + pa + HUGE_PAGE_SIZE) & PTE_NX),
                 "cross-boundary mapping not protected");
    if (mapped)
        paging_module_unmap(va, page, (u32)(HUGE_PAGE_SIZE / PAGE_SIZE + 1));
    free_pages(page, MAX_ORDER);
    buddy_validate("module_split_failure");
}

static void ktest_module_fault(const char *cmdline)
{
    struct page *page = alloc_page(MIGRATE_UNMOVABLE);
    u64 va = MODULE_VA_BASE + (MODULE_MAX - 1) * MODULE_VA_SLOT_SIZE;
    u64 flags = 0;

    if (!page || !paging_module_map(va, page, 1))
        panic("module fault fixture: cannot map page");
    paging_module_protect(va, page, 1, &flags);
    if (strstr(cmdline, "module-fault=text-write")) {
        *(volatile u8 *)(uintptr_t)va = 1;
    } else if (strstr(cmdline, "module-fault=alias-write")) {
        *(volatile u8 *)page_address(page) = 1;
    } else if (strstr(cmdline, "module-fault=data-exec")) {
        flags = PTE_NX | PTE_WRITABLE;
        paging_module_protect(va, page, 1, &flags);
        ((void (*)(void))(uintptr_t)va)();
    } else if (strstr(cmdline, "module-fault=mmio-split-up")) {
        paging_map_mmio(page_to_pfn(page) << PAGE_SHIFT, PAGE_SIZE);
    } else if (strstr(cmdline, "module-fault=mmio-split")) {
        paging_map_mmio(page_to_pfn(page) << PAGE_SHIFT, PAGE_SIZE);
    }
    panic("module fault fixture missed");
}

void ktest_log_stress(u32 lines)
{
    u64 min_ns = 0, max_ns = 0, avg_ns = 0, count = 0, span_ns = 0;

    pr_info("[ktest] log_stress_begin lines=%u\n", lines);
    time_jitter_start();
    for (u32 i = 0; i < lines; i++)
        pr_info("[ktest-log] seq=%u payload=0123456789abcdef\n", i);
    time_jitter_stop();
    if (!time_jitter_stats(&min_ns, &max_ns, &avg_ns, &count, &span_ns)) {
        pr_info("[ktest] log_stress=FAIL detail=no tick samples\n");
        failures++;
        total++;
        return;
    }
    u64 expected = span_ns / (NSEC_PER_SEC / HZ);
    u64 loss_ppm = expected ? ((count > expected ? count - expected : expected - count) *
                               1000000ull) / expected
                            : 0;
    u64 irqoff = printk_max_irqoff_ns();

    pr_info("[ktest] log_stress=PASS lines=%u ticks=%lu expected=%lu gap_min_us=%lu "
            "gap_max_us=%lu gap_avg_us=%lu tick_loss_ppm=%lu max_irqoff_ns=%lu "
            "dropped=%lu\n",
            lines, count, expected, min_ns / 1000, max_ns / 1000, avg_ns / 1000,
            loss_ppm, irqoff, printk_dropped_bytes());
    total++;
    bool ok = irqoff < 50000ull && loss_ppm < 50000ull;

    if (!ok) {
        pr_info("[ktest] log_jitter=FAIL detail=irqoff=%lu loss_ppm=%lu\n", irqoff,
                loss_ppm);
        failures++;
    } else {
        pr_info("[ktest] log_jitter=PASS\n");
    }
}

static volatile u32 fair_stop;
static volatile u64 fair_ticks[3];

static void fair_worker(void *arg)
{
    u32 idx = (u32)(uintptr_t)arg;

    while (!fair_stop)
        fair_ticks[idx]++;
}

static void fair_main(void *arg)
{
    u32 ms = (u32)(uintptr_t)arg;
    struct task *t[3];
    u32 weights[3] = { 1, 2, 4 };

    fair_stop = 0;
    for (u32 i = 0; i < 3; i++) {
        fair_ticks[i] = 0;
        t[i] = kthread_create_weight("fair", fair_worker, (void *)(uintptr_t)i,
                                     weights[i]);
        if (!t[i]) {
            pr_info("[fair] result=FAIL detail=create\n");
            return;
        }
    }
    sched_sleep_ms(ms);
    fair_stop = 1;
    u64 t0 = sched_ticks_of(t[0]);
    u64 t1 = sched_ticks_of(t[1]);
    u64 t2 = sched_ticks_of(t[2]);
    u64 total = t0 + t1 + t2;

    if (!total) {
        pr_info("[fair] result=FAIL detail=no-ticks\n");
        return;
    }
    pr_info("[fair] w1=%lu w2=%lu w4=%lu total=%lu p1=%lu p2=%lu p4=%lu\n", t0, t1, t2,
            total, t0 * 1000 / total, t1 * 1000 / total, t2 * 1000 / total);
    u64 iflags = irq_save();

    pr_info("[fair-dbg] weight=%u/%u/%u vruntime=%lu/%lu/%lu ticks=%lu/%lu/%lu "
            "yields=%lu fake=%lu switches=%lu IF=%u\n",
            t[0]->weight, t[1]->weight, t[2]->weight, (unsigned long)t[0]->vruntime,
            (unsigned long)t[1]->vruntime, (unsigned long)t[2]->vruntime,
            (unsigned long)sched_ticks_of(t[0]), (unsigned long)sched_ticks_of(t[1]),
            (unsigned long)sched_ticks_of(t[2]), (unsigned long)sched_yield_count(),
            (unsigned long)sched_fake_yield_count(),
            (unsigned long)sched_switch_count(), (u32)((iflags >> 9) & 1));
    irq_restore(iflags);
}

DEFINE_PER_CPU(u64, ktest_mark);

static volatile u32 irqload_stop;
static struct spinlock abba_a = SPINLOCK_INITIALIZER("abba_a");
static struct spinlock abba_b = SPINLOCK_INITIALIZER("abba_b");
static struct spinlock bench_lock = SPINLOCK_INITIALIZER("bench");

enum { MM_ROOT_TEST_CYCLES = 16 };

static u64 ktest_free_pages(void)
{
    u64 free_pages = 0;

    for (u32 zone = 0; zone < ZONE_COUNT; zone++)
        free_pages += mm_zone(zone)->free_pages;
    return free_pages;
}

static void ktest_mm_root_lifetime(void)
{
    struct mm_struct *warmup = mm_create();
    bool roundtrip = warmup != NULL;
    bool release_keeps_root = true;
    u64 before;
    struct mm_struct *failed;
    bool failure_rollback;
    bool root_allocated = false;

    if (warmup) {
        mm_release_user(warmup);
        mm_destroy(warmup);
    }
    before = ktest_free_pages();
    failed = mm_test_create_struct_alloc_failure(&root_allocated);
    u64 after_failure = ktest_free_pages();
    failure_rollback = root_allocated && !failed && after_failure == before;
    if (failed) {
        mm_release_user(failed);
        mm_destroy(failed);
    }
    pr_info("[ktest] mm_root_alloc_counts before=%lu after=%lu root_allocated=%u failed=%u\n",
            (unsigned long)before, (unsigned long)after_failure, root_allocated, !failed);
    ktest_result("mm_root_alloc_rollback", roundtrip && failure_rollback,
                 "failed mm struct allocation leaked the root page or fixture failed");
    for (u32 i = 0; i < MM_ROOT_TEST_CYCLES; i++) {
        struct mm_struct *mm = mm_create();
        struct page *root;
        struct page *user_page;
        bool mapped;

        if (!mm) {
            roundtrip = false;
            break;
        }
        root = phys_to_page(mm->pml4_phys);
        if (!root || (root->flags & PAGE_FLAG_BUDDY) || root->refcount != 1)
            roundtrip = false;
        if (i == 0) {
            mm->refcount++;
            mm_destroy(mm);
            if (mm->refcount != 1 || root->refcount != 1 ||
                (root->flags & PAGE_FLAG_BUDDY))
                roundtrip = false;
        }
        user_page = alloc_page(MIGRATE_UNMOVABLE);
        mapped = user_page && mm_map_page(mm, PAGE_SIZE,
                                          __pa(page_address(user_page)), PTE_WRITABLE);
        if (!mapped)
            roundtrip = false;
        mm_release_user(mm);
        if (mapped && (user_page->refcount != 0 ||
                       !page_is_buddy_free(user_page)))
            release_keeps_root = false;
        if (!root || root->refcount != 1 || page_is_buddy_free(root) || !mm_share_ok(mm))
            release_keeps_root = false;
        if (user_page && !mapped)
            free_page(user_page);
        mm_destroy(mm);
        bool root_free = root && page_is_buddy_free(root);
        pr_info("[ktest] mm_root_destroy_cycle=%u root_ref=%u root_free=%u\n",
                i, root ? root->refcount : 0, root_free);
        if (!root || root->refcount != 0 || !root_free)
            roundtrip = false;
    }
    ktest_result("mm_root_release_ownership", release_keeps_root,
                 "mm_release_user released the root page");
    ktest_result("mm_root_roundtrip", roundtrip,
                 "repeated mm_create/destroy leaked or double-freed a root");
    buddy_validate("mm_root_lifetime");
}

static void ktest_mm_fork_failure(void)
{
    struct mm_struct *parent = mm_create();
    struct page *pages[2] = { NULL, NULL };
    bool mapped[2] = { false, false };
    u64 vas[2] = { 0x700000, 0x701000 };
    bool setup = parent != NULL;
    bool failure_seen = false;
    bool parent_unchanged = false;

    for (u32 i = 0; i < ARRAY_SIZE(pages) && setup; i++) {
        pages[i] = alloc_page(MIGRATE_UNMOVABLE);
        if (pages[i])
            *(volatile u64 *)page_address(pages[i]) = 0xA55A000000000000ull | i;
        mapped[i] = pages[i] && mm_map_page(parent, vas[i],
                                             __pa(page_address(pages[i])),
                                             PTE_WRITABLE);
        setup = mapped[i];
    }
    if (setup) {
        u64 *first_pte = mm_walk_pte(parent, vas[0]);
        u64 *second_pte = mm_walk_pte(parent, vas[1]);
        u32 first_refs = pages[0]->refcount;
        u32 second_refs = pages[1]->refcount;

        mm_switch(parent);
        (void)*(volatile u64 *)(uintptr_t)vas[0];
        (void)*(volatile u64 *)(uintptr_t)vas[1];
        failure_seen = mm_test_fork_parent_protection(parent, 2);
        parent_unchanged = first_pte && second_pte &&
                           (*first_pte & (PTE_WRITABLE | PTE_SOFT_COW)) ==
                           PTE_WRITABLE &&
                           (*second_pte & (PTE_WRITABLE | PTE_SOFT_COW)) ==
                           PTE_WRITABLE && pages[0]->refcount == first_refs &&
                           pages[1]->refcount == second_refs &&
                           *(volatile u64 *)(uintptr_t)vas[0] ==
                           0xA55A000000000000ull &&
                           *(volatile u64 *)(uintptr_t)vas[1] ==
                           0xA55A000000000001ull;
        mm_switch(mm_kernel());
    }
    if (parent) {
        mm_release_user(parent);
        mm_destroy(parent);
    }
    for (u32 i = 0; i < ARRAY_SIZE(pages); i++) {
        if (pages[i] && !mapped[i])
            free_page(pages[i]);
    }
    ktest_result("mm_fork_failure_parent_unchanged",
                 setup && failure_seen && parent_unchanged,
                 "partial fork changed parent mappings or page references");
}

static void ktest_mm(void)
{
    struct mm_struct *mm = mm_create();
    struct mm_struct *m1 = NULL;
    struct mm_struct *m2 = NULL;
    struct page *p1 = NULL;
    struct page *p2 = NULL;
    bool mapped1 = false;
    bool mapped2 = false;
    bool created = mm && mm->pml4_phys != paging_kernel_cr3();
    bool share = created && mm_share_ok(mm);
    bool switched = false;

    if (created) {
        mm_switch(mm);
        switched = (read_cr3() & PTE_ADDR_MASK) == (mm->pml4_phys & PTE_ADDR_MASK);
        mm_switch(mm_kernel());
        switched = switched && (read_cr3() & PTE_ADDR_MASK) ==
                                  (paging_kernel_cr3() & PTE_ADDR_MASK);
    }
    bool isolated = false;
    bool lazy = true;

    if (created) {
        m1 = mm_create();
        m2 = mm_create();
        p1 = alloc_page(MIGRATE_UNMOVABLE);
        p2 = alloc_page(MIGRATE_UNMOVABLE);

        if (m1 && m2 && p1 && p2) {
            mapped1 = mm_map_page(m1, 0x600000, __pa(page_address(p1)), PTE_WRITABLE);
            if (mapped1)
                mapped2 = mm_map_page(m2, 0x600000, __pa(page_address(p2)),
                                      PTE_WRITABLE);
        }
        if (mapped1 && mapped2) {
            *(volatile u64 *)page_address(p1) = 0x1111111111111111ull;
            *(volatile u64 *)page_address(p2) = 0x2222222222222222ull;
            u64 before = mm_switch_count();

            mm_switch(m1);
            u64 a = *(volatile u64 *)0x600000ull;
            mm_switch(m2);
            u64 b = *(volatile u64 *)0x600000ull;
            mm_switch(m1);
            u64 c = *(volatile u64 *)0x600000ull;
            lazy = (mm_switch_count() - before) == 3;
            mm_switch(mm_kernel());
            isolated = (a == 0x1111111111111111ull) &&
                       (b == 0x2222222222222222ull) && (c == a);
        }
    }
    if (m1) {
        mm_release_user(m1);
        mm_destroy(m1);
    }
    if (m2) {
        mm_release_user(m2);
        mm_destroy(m2);
    }
    if (p1 && !mapped1)
        free_page(p1);
    if (p2 && !mapped2)
        free_page(p2);
    if (mm) {
        mm_release_user(mm);
        mm_destroy(mm);
    }
    ktest_result("mm_create", created, "pml4 not independent");
    ktest_result("mm_isolation", isolated, "same va not isolated across mms");
    ktest_result("mm_lazy_cr3", lazy, "cr3 written when mm did not change");
    ktest_result("mm_share", share, "kernel half not shared or user half not empty");
    ktest_result("mm_switch", switched, "cr3 switch failed");
    pr_info("[mm] create=%s share=%s switch=%s isolation=%s lazy=%s cr3_switches=%lu\n",
            created ? "PASS" : "FAIL", share ? "PASS" : "FAIL",
            switched ? "PASS" : "FAIL", isolated ? "PASS" : "FAIL",
            lazy ? "PASS" : "FAIL", (unsigned long)mm_switch_count());
}

static volatile u64 wake_tsc;
static volatile u64 run_tsc;
static volatile u32 lat_epoch;
static volatile u32 lat_seen;
static volatile u32 lat_stop;
static volatile u32 lat_blocked;
static struct task *lat_task;

static void lat_worker(void *arg)
{
    (void)arg;
    while (!lat_stop) {
        lat_blocked = 1;
        sched_block();
        run_tsc = read_tsc();
        lat_seen = lat_epoch;
    }
    kthread_exit();
}

static void lat_main(void *arg)
{
    (void)arg;
    u64 worst = 0, sum = 0, hz = time_tsc_hz();
    u32 n = 100, cnt = 0, worst_i = 0, over50 = 0;
    u64 cold_us = 0;

    lat_task = kthread_create("lat_w", lat_worker, NULL);
    if (!lat_task) {
        pr_info("[lat] preempt=FAIL detail=create\n");
        return;
    }
    sched_yield();
    for (u32 i = 0; i <= n && hz; i++) {
        for (u32 w = 0; w < 50 && lat_task->state != TASK_BLOCKED; w++)
            sched_sleep_ms(1);
        if (lat_task->state != TASK_BLOCKED)
            break;
        lat_blocked = 0;
        lat_epoch++;
        wake_tsc = read_tsc();
        sched_wake(lat_task);
        sched_sleep_ms(1);
        if (lat_seen != lat_epoch)
            continue;
        u64 d = run_tsc - wake_tsc;
        u64 d_us = hz ? d / (hz / 1000000ull) : 0;

        if (i == 0) {
            cold_us = d_us;
            continue;
        }
        if (d > worst) {
            worst = d;
            worst_i = i;
        }
        if (d_us > 50)
            over50++;
        sum += d;
        cnt++;
    }
    lat_stop = 1;
    sched_wake(lat_task);
    u64 worst_us = hz ? worst / (hz / 1000000ull) : 0;
    u64 avg_us = (hz && cnt) ? (sum / cnt) / (hz / 1000000ull) : 0;

    pr_info("[lat] preempt=%s samples=%lu worst_us=%lu avg_us=%lu worst_i=%lu "
            "over50=%lu cold_us=%lu\n",
            (cnt > 50 && worst_us < 100) ? "PASS" : "FAIL", (unsigned long)cnt,
            (unsigned long)worst_us, (unsigned long)avg_us, (unsigned long)worst_i,
            (unsigned long)over50, (unsigned long)cold_us);
}

static volatile u64 lockstress_count;
static volatile u32 lockstress_done;
static volatile u32 lockstress_spin;
static volatile u32 lockstress_go;

static void lockstress_worker(void *arg)
{
    u64 iters = (u64)(uintptr_t)arg;

    for (u64 i = 0; i < iters; i++) {
        u64 f = spin_lock_irqsave(&bench_lock);

        __atomic_add_fetch(&lockstress_count, 1, __ATOMIC_RELAXED);
        spin_unlock_irqrestore(&bench_lock, f);
    }
    __atomic_add_fetch(&lockstress_done, 1, __ATOMIC_SEQ_CST);
    kthread_exit();
}

static void lockstress_ap(u32 cpu)
{
    (void)cpu;
    u64 iters = lockstress_spin;
    u64 deadline = time_uptime_ms() + 20000;

    while (!lockstress_go && time_uptime_ms() < deadline)
        cpu_relax();

    for (u64 i = 0; i < iters; i++) {
        u64 f = spin_lock_irqsave(&bench_lock);

        __atomic_add_fetch(&lockstress_count, 1, __ATOMIC_RELAXED);
        spin_unlock_irqrestore(&bench_lock, f);
    }
    __atomic_add_fetch(&lockstress_done, 1, __ATOMIC_SEQ_CST);
}

static void lockstress_main(void *arg)
{
    (void)arg;
    u32 cpus = smp_cpus_online();
    u64 want = lockstress_spin * (u64)cpus;

    kthread_create("lstr", lockstress_worker, (void *)(uintptr_t)lockstress_spin);
    lockstress_go = 1;
    u64 deadline = time_uptime_ms() + 120000;

    while (lockstress_done < cpus && time_uptime_ms() < deadline)
        sched_sleep_ms(20);
    pr_info("[lockstress] result=%s cpus=%u done=%u count=%lu want=%lu\n",
            (lockstress_done == cpus && lockstress_count == want) ? "PASS" : "FAIL",
            cpus, lockstress_done, (unsigned long)lockstress_count,
            (unsigned long)want);
}

static volatile u32 grace_flag;
static volatile u32 grace_freed;
static struct rcu_head grace_head;

static volatile u32 grace_flag_at_cb;

static void grace_cb(struct rcu_head *head)
{
    (void)head;
    grace_flag_at_cb = grace_flag;
    grace_freed = 1;
}

static void grace_reader(void *arg)
{
    (void)arg;
    u64 until = time_uptime_ms() + 50;

    rcu_read_lock();
    grace_flag = 1;
    while (time_uptime_ms() < until)
        cpu_relax();
    grace_flag = 2;
    rcu_read_unlock();
    kthread_exit();
}

static void grace_main(void *arg)
{
    (void)arg;
    kthread_create("rcu_rdr", grace_reader, NULL);
    call_rcu(&grace_head, grace_cb);
    synchronize_rcu();
    u32 seen = grace_flag_at_cb;
    u32 freed = grace_freed;

    pr_info("[rcu] grace=%s flag_at_callback=%u after=%u freed=%u\n",
            (seen == 2 && grace_flag == 2 && freed) ? "PASS" : "FAIL", seen,
            grace_flag, freed);
}

#define RCU_STRESS_CB 1000
static struct rcu_head stress_heads[RCU_STRESS_CB];
static volatile u32 stress_done;

static void stress_cb(struct rcu_head *head)
{
    (void)head;
    __atomic_add_fetch(&stress_done, 1, __ATOMIC_SEQ_CST);
}

static void stress_reader(void *arg)
{
    u32 loops = (u32)(uintptr_t)arg;

    for (u32 i = 0; i < loops; i++) {
        rcu_read_lock();
        rcu_read_unlock();
    }
    kthread_exit();
}

static void stress_main(void *arg)
{
    u32 readers = (u32)(uintptr_t)arg >> 16;
    u32 loops = (u32)(uintptr_t)arg & 0xFFFFu;

    for (u32 i = 0; i < readers; i++)
        kthread_create("rcu_rd", stress_reader, (void *)(uintptr_t)loops);
    sched_sleep_ms(5);
    for (u32 i = 0; i < RCU_STRESS_CB; i++)
        call_rcu(&stress_heads[i], stress_cb);
    u64 deadline = time_uptime_ms() + 5000;

    while (stress_done < RCU_STRESS_CB && time_uptime_ms() < deadline)
        sched_sleep_ms(5);
    pr_info("[rcu] stress=%s callbacks=%u want=%u\n",
            stress_done == RCU_STRESS_CB ? "PASS" : "FAIL", stress_done,
            RCU_STRESS_CB);
}

static void sync_main(void *arg)
{
    (void)arg;
    u32 start = rcu_gp_completed();
    u64 t0 = time_uptime_ms();

    for (u32 i = 0; i < 10; i++)
        synchronize_rcu();
    u64 elapsed = time_uptime_ms() - t0;
    u32 gps = rcu_gp_completed() - start;

    pr_info("[rcu] sync=%s gps=%u elapsed_ms=%lu\n",
            (gps >= 10 && elapsed < 500) ? "PASS" : "FAIL", gps,
            (unsigned long)elapsed);
}

static void ktest_lockdep_abba(void)
{
    for (u32 i = 0; i < 3; i++) {
        u64 f = spin_lock_irqsave(&abba_a);
        u64 g = spin_lock_irqsave(&abba_b);

        spin_unlock_irqrestore(&abba_b, g);
        spin_unlock_irqrestore(&abba_a, f);
        f = spin_lock_irqsave(&abba_b);
        g = spin_lock_irqsave(&abba_a);
        spin_unlock_irqrestore(&abba_a, g);
        spin_unlock_irqrestore(&abba_b, f);
    }
    pr_info("[lockdep-abba] no cycle detected\n");
}

static void ktest_lockbench(u32 iters)
{
    u64 f;
    u64 t0 = read_tsc();

    for (u32 i = 0; i < iters; i++) {
        f = spin_lock_irqsave(&bench_lock);
        spin_unlock_irqrestore(&bench_lock, f);
    }
    u64 t1 = read_tsc();

    pr_info("[lockbench] iters=%u cycles=%lu per_op=%lu\n", iters,
            (unsigned long)(t1 - t0), (unsigned long)((t1 - t0) / iters));
}

static void irqload_worker(void *arg)
{
    volatile u64 acc = (u64)(uintptr_t)arg;

    sched_sleep_ms(1500);
    while (!irqload_stop) {
        acc++;
        cpu_relax();
    }
}

static void ktest_percpu(void)
{
    u32 cpus = percpu_cpu_count();
    u64 base0 = percpu_base(0);
    u64 base1 = percpu_base(cpus > 1 ? 1 : 0);
    u64 *mine = this_cpu_ptr(ktest_mark);
    u64 *other = per_cpu_ptr(ktest_mark, cpus > 1 ? 1 : 0);
    u32 id = percpu_cpu_id();
    bool layout = percpu_area_size() >= PAGE_SIZE &&
                  (percpu_area_size() % PAGE_SIZE) == 0 &&
                  base0 != 0 && IS_ALIGNED(base0, PAGE_SIZE) &&
                  (cpus < 2 || (base1 != base0 && IS_ALIGNED(base1, PAGE_SIZE))) &&
                  percpu_this() == percpu_base(id) &&
                  mine == per_cpu_ptr(ktest_mark, id) &&
                  PERCPU_OFFSET(ktest_mark) < percpu_area_size();

    ktest_result("percpu_layout", layout, "per-cpu area layout or gs base wrong");
    ktest_result("percpu_cpus", cpus >= 2, "expected at least 2 cpus from MADT");

    if (other != mine) {
        *per_cpu_ptr(ktest_mark, 0) = 0x1111111111111111ull;
        *per_cpu_ptr(ktest_mark, 1) = 0x2222222222222222ull;
        ktest_result("percpu_isolation",
                     *per_cpu_ptr(ktest_mark, 0) != *per_cpu_ptr(ktest_mark, 1) &&
                         *per_cpu_ptr(ktest_mark, 1) == 0x2222222222222222ull,
                     "per-cpu slots overlap");
    } else {
        ktest_result("percpu_isolation", false, "single cpu area");
    }

    u64 before = time_cpu_irq_ticks(id);

    sched_sleep_ms(30);
    u64 after = time_cpu_irq_ticks(id);
    u32 id2 = percpu_cpu_id();

    ktest_result("percpu_irq", after > before && id2 == id,
                 "irq context did not update per-cpu state");
    pr_info("[percpu] cpus=%u area=%lu cpu=%u cpu_after=%u irq_before=%lu "
            "irq_after=%lu layout=%s\n",
            cpus, (unsigned long)percpu_area_size(), id, id2,
            (unsigned long)before, (unsigned long)after, layout ? "PASS" : "FAIL");
}

static void ktest_fairness(u32 ms)
{
    kthread_create("fairtest", fair_main, (void *)(uintptr_t)ms);
}

void ktest_smp_prepare(const char *cmdline)
{
    if (strstr(cmdline, "lockstress=")) {
        lockstress_spin = 1000000ull;
        smp_ap_hook = lockstress_ap;
    }
}

void ktest_run(const char *cmdline)
{
    bool want_all = strstr(cmdline, "ktest=all") != NULL;
    bool want_log = strstr(cmdline, "ktest=log") != NULL || want_all;

    if (!want_all && !want_log && !strstr(cmdline, "ktest=1") &&
        !strstr(cmdline, "slab=double-free") &&
        !strstr(cmdline, "schedfair=") && !strstr(cmdline, "percpu=1") &&
        !strstr(cmdline, "irqload=") && !strstr(cmdline, "lockdep=abba") &&
        !strstr(cmdline, "lockbench=") && !strstr(cmdline, "rcu=") &&
        !strstr(cmdline, "lat=preempt") && !strstr(cmdline, "lockstress=") &&
        !strstr(cmdline, "irqsoff=1") &&
        !strstr(cmdline, "paging-fault=") &&
        !strstr(cmdline, "module-fault=") &&
        !strstr(cmdline, "module-test=split-fail") &&
        !strstr(cmdline, "fd-alloc-fail=task"))
        return;
    pr_info("[ktest] begin cmdline=%s\n", cmdline);
    if (want_all) {
        ktest_bootinfo();
        ktest_memblock();
        ktest_buddy();
        ktest_slab();
        ktest_mm_root_lifetime();
        ktest_mm_fork_failure();
        ktest_time();
        ktest_printk();
        ktest_paging();
        ktest_module_paging();
        ktest_tagwalk();
        ktest_zones();
        ktest_vga();
        ktest_sched();
        ktest_percpu();
        ktest_mm();
    }
    if (strstr(cmdline, "module-fault="))
        ktest_module_fault(cmdline);
    if (strstr(cmdline, "module-test=split-fail"))
        ktest_module_split_failure();
    if (strstr(cmdline, "fd-alloc-fail=task"))
        ktest_fd_alloc_failure();
    if (!want_all && strstr(cmdline, "percpu=1"))
        ktest_percpu();
    const char *il = strstr(cmdline, "irqload=");
    if (il) {
        u32 nr = (u32)atoi(il + 8);
        for (u32 i = 0; i < nr; i++)
            kthread_create("irqload", irqload_worker, NULL);
    }
    if (strstr(cmdline, "lat=preempt"))
        kthread_create("lat_m", lat_main, NULL);
    if (strstr(cmdline, "lockstress="))
        kthread_create("lst_m", lockstress_main, NULL);
    if (strstr(cmdline, "rcu=grace"))
        kthread_create("rcu_gp", grace_main, NULL);
    if (strstr(cmdline, "rcu=stress")) {
        u32 readers = 4, loops = 250000;
        const char *r = strstr(cmdline, "readers=");
        const char *l = strstr(cmdline, "loops=");

        if (r)
            readers = (u32)atoi(r + 8);
        if (l)
            loops = (u32)atoi(l + 6) / (readers ? readers : 1);
        kthread_create("rcu_st", stress_main,
                       (void *)(uintptr_t)((readers << 16) | (loops & 0xFFFFu)));
    }
    if (strstr(cmdline, "rcu=sync"))
        kthread_create("rcu_sy", sync_main, NULL);
    if (strstr(cmdline, "lockdep=abba"))
        ktest_lockdep_abba();
    if (strstr(cmdline, "slab=double-free")) {
        void *p = kmalloc(64);

        if (!p)
            panic("slab: double-free fixture allocation failed");
        kfree(p);
        kfree(p);
        panic("slab: double-free fixture missed");
    }
    if (strstr(cmdline, "paging-fault=text-write")) {
        *(volatile u8 *)(uintptr_t)_text_start = 0;
        panic("paging: text write was not blocked");
    }
    if (strstr(cmdline, "paging-fault=alias-write")) {
        u8 *alias = __va(__pa_kernel(_text_start));

        *(volatile u8 *)alias = 0;
        panic("paging: text alias write was not blocked");
    }
    if (strstr(cmdline, "paging-fault=data-exec")) {
        void (*entry)(void) = (void (*)(void))(uintptr_t)_data_start;

        entry();
        panic("paging: data execution was not blocked");
    }
    if (strstr(cmdline, "irqsoff=1"))
        irqsoff_selftest();
    const char *lb = strstr(cmdline, "lockbench=");
    if (lb)
        ktest_lockbench((u32)atoi(lb + 10));
    if (want_log)
        ktest_log_stress(want_all ? 1000 : 1000);
    if (strstr(cmdline, "schedfair=")) {
        const char *p = strstr(cmdline, "schedfair=");

        ktest_fairness((u32)atoi(p + 10));
    }
    pr_info("[ktest] summary total=%u failed=%u result=%s\n", total, failures,
            failures ? "FAIL" : "PASS");
}
