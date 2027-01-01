#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/mm.h>
#include <freax/time.h>
#include <freax/panic.h>
#include <asm/smp.h>
#include <asm/apic.h>
#include <asm/cpu.h>
#include <asm/setup.h>
#include <asm/gdt.h>
#include <asm/idt.h>
#include <asm/percpu.h>
#include <asm/pgtable.h>
#include <asm/boot.h>
#include <freax/panic.h>
#include <freax/spinlock.h>
#include <freax/sched.h>

extern void ap_entry(u32 cpu, u32 token);
#include <trampoline_blob.h>

#define TRAMP_BASE    0x20000ull
#define TRAMP_PML4    0x22000ull
#define TRAMP_PDPT    0x23000ull
#define TRAMP_PD      0x24000ull
#define TRAMP_GDTR    0x1000ull
#define TRAMP_GDT_LIMIT 0x1fu
#define SIPI_VECTOR   ((u32)(TRAMP_BASE >> 12))
#define AP_STACK_ORDER 2
#define AP_ONLINE_POLLS 200u
#define AP_ONLINE_POLL_US 500ull
#define AP_INIT_DELAY_US 10000ull
#define AP_SIPI_DELAY_US 200ull
#define AP_START_PENDING 1u
#define AP_START_CLAIMED 2u
#define AP_START_TIMED_OUT 3u
#define AP_TEST_LATE_MARGIN_US 100000ull

static volatile u32 cpus_online = 1;
static u64 cpus_online_mask = 1;
static u32 starting_apic_id;
static u32 starting_cpu;
static u32 ap_start_state;
static u32 ap_start_token;
static u32 ap_claim_token;
static u32 online_apic_ids[PERCPU_MAX_CPUS];
static u32 ap_test_expected_id;
static u32 ap_test_rejected;
static u32 ap_test_wrong_identity;
static struct spinlock tlb_lock = SPINLOCK_INITIALIZER("tlb");
static volatile u64 tlb_ack[PERCPU_MAX_CPUS];
static u64 tlb_generation;
static u64 tlb_confirmed;
static u64 tlb_retries;
static u64 tlb_slow;
static u64 tlb_timeouts;
static u64 tlb_va;
static u64 tlb_pa;
static u64 tlb_pml4;
static u32 tlb_pages;
static u32 tlb_kind;
static volatile u64 tlb_dbg_rip[PERCPU_MAX_CPUS];
static volatile u64 tlb_dbg_tsc[PERCPU_MAX_CPUS];

void smp_note_tick(u64 rip)
{
    u32 cpu = percpu_ready() ? percpu_cpu_id() : 0;

    if (cpu < PERCPU_MAX_CPUS) {
        tlb_dbg_rip[cpu] = rip;
        tlb_dbg_tsc[cpu] = read_tsc();
    }
}

static volatile u32 nmi_dump_req[PERCPU_MAX_CPUS];

u64 smp_tick_age_us(u32 cpu)
{
    u64 hz = time_tsc_hz();
    u64 t;
    u64 now;

    if (cpu >= PERCPU_MAX_CPUS || !hz)
        return 0;
    t = tlb_dbg_tsc[cpu];
    if (!t)
        return 0;
    now = read_tsc();
    return now > t ? (now - t) * 1000000ull / hz : 0;
}

u64 smp_dbg_rip(u32 cpu)
{
    return cpu < PERCPU_MAX_CPUS ? tlb_dbg_rip[cpu] : 0;
}

void smp_nmi_dump_cpu(u32 cpu)
{
    if (cpu >= PERCPU_MAX_CPUS || !(cpus_online_mask & (1ull << cpu)))
        return;
    if (online_apic_ids[cpu] == apic_id())
        return;
    __atomic_store_n(&nmi_dump_req[cpu], 1u, __ATOMIC_RELEASE);
    (void)apic_send_nmi(online_apic_ids[cpu]);
}

bool smp_nmi_handle(u32 cpu)
{
    if (cpu >= PERCPU_MAX_CPUS)
        return false;
    if (!__atomic_exchange_n(&nmi_dump_req[cpu], 0u, __ATOMIC_ACQ_REL))
        return false;
    return true;
}

#define TLB_KIND_KERNEL 0
#define TLB_KIND_USER_RANGE 1
#define TLB_KIND_MM_ALL 2
static volatile u32 tlb_active;
#define TLB_ACK_SECONDS 30ull
void (*smp_ap_hook)(u32 cpu);

u32 smp_cpus_online(void)
{
    return __atomic_load_n(&cpus_online, __ATOMIC_ACQUIRE);
}

u64 smp_tlb_confirmed_count(void)
{
    return __atomic_load_n(&tlb_confirmed, __ATOMIC_ACQUIRE);
}

void smp_tlb_get_stats(u64 *retries, u64 *slow, u64 *timeouts)
{
    if (retries)
        *retries = __atomic_load_n(&tlb_retries, __ATOMIC_ACQUIRE);
    if (slow)
        *slow = __atomic_load_n(&tlb_slow, __ATOMIC_ACQUIRE);
    if (timeouts)
        *timeouts = __atomic_load_n(&tlb_timeouts, __ATOMIC_ACQUIRE);
}

static void tlb_flush_local(u64 va, u64 pa, u32 pages)
{
    for (u32 i = 0; i < pages; i++) {
        invlpg(va + (u64)i * PAGE_SIZE);
        invlpg(DIRECT_MAP_BASE + pa + (u64)i * PAGE_SIZE);
    }
}

static void tlb_apply_local(void)
{
    if (tlb_kind == TLB_KIND_MM_ALL) {
        if ((read_cr3() & PTE_ADDR_MASK) == tlb_pml4)
            write_cr3(tlb_pml4);
        return;
    }
    if (tlb_kind == TLB_KIND_USER_RANGE) {
        if ((read_cr3() & PTE_ADDR_MASK) != tlb_pml4)
            return;
        if (tlb_pages > 256) {
            write_cr3(tlb_pml4);
            return;
        }
        for (u32 i = 0; i < tlb_pages; i++)
            invlpg(tlb_va + (u64)i * PAGE_SIZE);
        return;
    }
    tlb_flush_local(tlb_va, tlb_pa, tlb_pages);
}

static void tlb_service_pending(u32 self)
{
    u64 generation;

    if (!__atomic_load_n(&tlb_active, __ATOMIC_ACQUIRE) || self >= PERCPU_MAX_CPUS)
        return;
    generation = __atomic_load_n(&tlb_generation, __ATOMIC_ACQUIRE);
    if (!generation ||
        __atomic_load_n(&tlb_ack[self], __ATOMIC_ACQUIRE) == generation)
        return;
    tlb_apply_local();
    __atomic_store_n(&tlb_ack[self], generation, __ATOMIC_RELEASE);
}

void smp_tlb_poll(void)
{
    if (percpu_ready())
        tlb_service_pending(percpu_cpu_id());
}

void smp_tlb_ipi(void)
{
    u32 cpu = percpu_cpu_id();

    if (cpu >= PERCPU_MAX_CPUS ||
        !(__atomic_load_n(&cpus_online_mask, __ATOMIC_ACQUIRE) & (1ull << cpu)) ||
        __atomic_load_n(&online_apic_ids[cpu], __ATOMIC_ACQUIRE) != apic_id())
        panic("tlb: unrecognized AP ack cpu=%u apic=%u", cpu, apic_id());
    {
        u64 generation = __atomic_load_n(&tlb_generation,
                                         __ATOMIC_ACQUIRE);

        tlb_apply_local();
        __atomic_store_n(&tlb_ack[cpu], generation, __ATOMIC_RELEASE);
    }
}

static void smp_tlb_shootdown(u32 kind, u64 va, u64 pa, u32 pages, u64 pml4)
{
    u64 flags;
    u32 self = percpu_ready() ? percpu_cpu_id() : 0;

    for (;;) {
        flags = irq_save();
        if (spin_trylock(&tlb_lock))
            break;
        irq_restore(flags);
        tlb_service_pending(self);
        cpu_relax();
    }
    lockdep_acquire(&tlb_lock, false);
    u64 online = __atomic_load_n(&cpus_online_mask, __ATOMIC_ACQUIRE);
    u64 generation;

    /* Publish the request fields before advancing the generation so an AP
     * waking from a delayed/old IPI cannot ack the new generation while
     * applying half-updated state.  A stale IPI only acks the generation it
     * observed; the initiator will re-broadcast for the new one. */
    tlb_kind = kind;
    tlb_va = va;
    tlb_pa = pa;
    tlb_pml4 = pml4;
    tlb_pages = pages;
    __atomic_store_n(&tlb_active, 1, __ATOMIC_RELEASE);
    generation = __atomic_add_fetch(&tlb_generation, 1, __ATOMIC_ACQ_REL);
    tlb_apply_local();
    if (online & ~(1ull << self)) {
        u64 hz = time_tsc_hz();
        u64 start = read_tsc();
        u64 last_ipi = start;
        bool warned = false;

        if (!hz || !apic_send_tlb_ipi())
            panic("tlb: cannot send shootdown");
        for (;;) {
            bool complete = true;
            u64 now = read_tsc();

            for (u32 cpu = 0; cpu < PERCPU_MAX_CPUS; cpu++) {
                if ((online & (1ull << cpu)) && cpu != self &&
                    __atomic_load_n(&tlb_ack[cpu], __ATOMIC_ACQUIRE) != generation)
                    complete = false;
            }
            if (complete)
                break;
            /* Re-broadcast periodically: a single IPI can be delayed or lost
             * while an AP is busy in a long IRQ-off section. */
            if (now - last_ipi >= hz / 20) {
                (void)apic_send_tlb_ipi();
                __atomic_add_fetch(&tlb_retries, 1, __ATOMIC_RELAXED);
                last_ipi = now;
            }
            if (!warned && now - start > hz * 3) {
                pr_err("tlb: slow ack gen=%lu online=%lx self=%u\n",
                       generation, online, self);
                __atomic_add_fetch(&tlb_slow, 1, __ATOMIC_RELAXED);
                warned = true;
            }
            if (now - start > hz * TLB_ACK_SECONDS) {
                bool late_ok = true;

                for (u32 cpu = 0; cpu < PERCPU_MAX_CPUS; cpu++) {
                    if ((online & (1ull << cpu)) && cpu != self &&
                        __atomic_load_n(&tlb_ack[cpu], __ATOMIC_ACQUIRE) != generation)
                        late_ok = false;
                }
                if (late_ok)
                    break;
                pr_err("tlb: timeout gen=%lu online=%lx self=%u kind=%u va=%lx pages=%u\n",
                       generation, online, self, kind, va, pages);
                for (u32 cpu = 0; cpu < 8; cpu++) {
                    u64 t = tlb_dbg_tsc[cpu];
                    u64 age = t && read_tsc() > t ?
                              (read_tsc() - t) * 1000000ull / hz : 0;

                    if (online & (1ull << cpu))
                        pr_err("tlb: cpu%u ack=%lu dbg_rip=%lx age_us=%lu\n",
                               cpu, tlb_ack[cpu], tlb_dbg_rip[cpu], age);
                }
                for (u32 cpu = 0; cpu < 8; cpu++) {
                    if ((online & (1ull << cpu)) && cpu != self &&
                        __atomic_load_n(&tlb_ack[cpu], __ATOMIC_ACQUIRE) != generation) {
                        pr_err("tlb: NMI dump cpu%u\n", cpu);
                        smp_nmi_dump_cpu(cpu);
                    }
                }
                __atomic_add_fetch(&tlb_timeouts, 1, __ATOMIC_RELAXED);
                {
                    u64 wstart = read_tsc();

                    while (read_tsc() - wstart < hz / 4)
                        cpu_relax();
                }
                panic("tlb: shootdown timeout generation=%lu", generation);
            }
            cpu_relax();
        }
        __atomic_add_fetch(&tlb_confirmed, 1, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&tlb_active, 0, __ATOMIC_RELEASE);
    spin_unlock(&tlb_lock);
    irq_restore(flags);
}

void smp_tlb_flush(u64 va, u64 pa, u32 pages)
{
    smp_tlb_shootdown(TLB_KIND_KERNEL, va, pa, pages, 0);
}

void smp_tlb_flush_user(u64 pml4, u64 va, u32 pages)
{
    if (!pml4 || !pages)
        return;
    smp_tlb_shootdown(TLB_KIND_USER_RANGE, va & PAGE_MASK, 0, pages, pml4);
}

void smp_tlb_flush_mm(u64 pml4)
{
    if (!pml4)
        return;
    smp_tlb_shootdown(TLB_KIND_MM_ALL, 0, 0, 0, pml4);
}

static void tramp_patch(u64 offset, u64 value)
{
    *(u64 *)((u8 *)__va(TRAMP_BASE) + offset) = value;
}

static void tramp_prepare(u32 cpu, u32 token, u64 stack_top)
{
    u8 *blob = __va(TRAMP_BASE);
    u64 *pml4 = __va(TRAMP_PML4);
    u64 *pdpt = __va(TRAMP_PDPT);
    u64 *pd = __va(TRAMP_PD);
    u64 *kpml4 = __va(paging_kernel_cr3());
    struct desc_ptr gdtr;
    struct desc_ptr idtr;
    u8 *slot;

    memcpy(blob, smp_trampoline, SMP_TRAMPOLINE_len);
    memset(pml4, 0, PAGE_SIZE);
    memset(pdpt, 0, PAGE_SIZE);
    memset(pd, 0, PAGE_SIZE);
    for (u32 i = 0; i < PTRS_PER_PT; i++)
        pml4[i] = kpml4[i];
    pml4[0] = TRAMP_PDPT | PTE_PRESENT | PTE_WRITABLE;
    pdpt[0] = TRAMP_PD | PTE_PRESENT | PTE_WRITABLE;
    pd[0] = PTE_PRESENT | PTE_WRITABLE | PTE_HUGE;

    gdt_get_desc(&gdtr);
    idt_get_desc(&idtr);

    tramp_patch(TRAMP_OFF_TRAMP_CR3_KERNEL, paging_kernel_cr3());
    tramp_patch(TRAMP_OFF_TRAMP_HIGH_PTR,
                DIRECT_MAP_BASE + TRAMP_BASE + TRAMP_OFF_TRAMP_HIGH);
    tramp_patch(TRAMP_OFF_TRAMP_STACK_PTR, stack_top);
    tramp_patch(TRAMP_OFF_TRAMP_ENTRY_PTR, (u64)(uintptr_t)ap_entry);
    tramp_patch(TRAMP_OFF_TRAMP_CPU_PTR, cpu);
    tramp_patch(TRAMP_OFF_TRAMP_TOKEN_PTR, token);

    slot = blob + TRAMP_OFF_TRAMP_KGDT_DESC;
    *(u16 *)slot = gdtr.limit;
    *(u64 *)(slot + 2) = gdtr.base;
    slot = blob + TRAMP_OFF_TRAMP_KIDT_DESC;
    *(u16 *)slot = idtr.limit;
    *(u64 *)(slot + 2) = idtr.base;

    *(u16 *)__va(TRAMP_GDTR) = TRAMP_GDT_LIMIT;
    *(u32 *)((u8 *)__va(TRAMP_GDTR) + 2) =
        (u32)(TRAMP_BASE + TRAMP_OFF_TRAMP_GDT);
}

static bool ap_start(u32 cpu, u32 apic_id)
{
    struct page *page = alloc_pages(AP_STACK_ORDER, MIGRATE_UNMOVABLE);
    u64 stack_top;

    if (!page) {
        pr_warn("smp: no stack for cpu %u\n", cpu);
        return false;
    }
    stack_top = (u64)(uintptr_t)page_address(page) + (PAGE_SIZE << AP_STACK_ORDER);
    stack_top &= ~0xFull;
    if (ap_start_state == AP_START_PENDING || ap_start_state == AP_START_TIMED_OUT)
        panic("smp: attempted to reuse unresolved AP trampoline");
    ap_start_token++;
    starting_apic_id = apic_id;
    starting_cpu = cpu;
    __atomic_store_n(&ap_claim_token, 0, __ATOMIC_RELEASE);
    tramp_prepare(cpu, ap_start_token, stack_top);
    __atomic_store_n(&ap_start_state, AP_START_PENDING, __ATOMIC_RELEASE);
    apic_send_init(apic_id);
    time_sleep_us(AP_INIT_DELAY_US);
    apic_send_sipi(apic_id, SIPI_VECTOR);
    time_sleep_us(AP_SIPI_DELAY_US);
    apic_send_sipi(apic_id, SIPI_VECTOR);
    for (u32 i = 0; i < AP_ONLINE_POLLS; i++) {
        if (__atomic_load_n(&cpus_online_mask, __ATOMIC_ACQUIRE) & (1ull << cpu)) {
            if (__atomic_load_n(&ap_claim_token, __ATOMIC_ACQUIRE) != ap_start_token)
                panic("smp: AP online without matching startup token");
            return true;
        }
        time_sleep_us(AP_ONLINE_POLL_US);
    }
    u32 pending = AP_START_PENDING;

    if (__atomic_compare_exchange_n(&ap_start_state, &pending, AP_START_TIMED_OUT,
                                    false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        pr_warn("smp: apic %u (cpu %u) startup timed out; trampoline retained\n",
                apic_id, cpu);
        return false;
    }
    if (pending == AP_START_CLAIMED &&
        (__atomic_load_n(&cpus_online_mask, __ATOMIC_ACQUIRE) & (1ull << cpu)))
        return true;
    panic("smp: AP startup state inconsistent cpu=%u state=%u", cpu, pending);
}

void ap_entry(u32 cpu, u32 token)
{
    u64 mask = 1ull << cpu;
    u32 pending = AP_START_PENDING;
    u32 id = apic_id();

    if (cpu == 1 && strstr(boot_cmdline(), "smp-test=late-ap")) {
        u64 deadline = time_tsc_hz() *
                       ((u64)AP_ONLINE_POLLS * AP_ONLINE_POLL_US +
                        AP_TEST_LATE_MARGIN_US) / 1000000ull;
        u64 start = read_tsc();

        while (read_tsc() - start < deadline)
            cpu_relax();
    }
    if (cpu == 0 || cpu >= percpu_cpu_count() || cpu != starting_cpu ||
        token != ap_start_token || id != starting_apic_id ||
        (__atomic_load_n(&cpus_online_mask, __ATOMIC_ACQUIRE) & mask) ||
        !__atomic_compare_exchange_n(&ap_start_state, &pending, AP_START_CLAIMED,
                                     false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        if (strstr(boot_cmdline(), "smp-test=late-ap")) {
            if (cpu == 1 && id == ap_test_expected_id &&
                token == ap_start_token && pending == AP_START_TIMED_OUT)
                __atomic_store_n(&ap_test_rejected, 1, __ATOMIC_RELEASE);
            else
                __atomic_store_n(&ap_test_wrong_identity, 1, __ATOMIC_RELEASE);
        }
        for (;;)
            halt();
    }
    __atomic_store_n(&ap_claim_token, token, __ATOMIC_RELEASE);
    gdt_init_cpu(cpu);
    percpu_cpu_start(cpu);
    if (id != apic_id() || percpu_cpu_id() != cpu)
        panic("smp: AP changed identity during startup cpu=%u", cpu);
    if (!(read_msr(MSR_EFER) & EFER_NXE) || !(read_cr0() & CR0_WP))
        panic("smp: cpu%u missing NXE or write protection", cpu);
    arch_cpu_enable_fpu();
    arch_cpu_enable_smep();
    cpu_pat_enable_wc();
    apic_cpu_init_local();
    apic_timer_start_ap();
    __atomic_store_n(&online_apic_ids[cpu], id, __ATOMIC_RELEASE);
    if (__atomic_fetch_or(&cpus_online_mask, mask, __ATOMIC_ACQ_REL) & mask)
        panic("smp: duplicate AP online cpu=%u", cpu);
    __atomic_add_fetch(&cpus_online, 1, __ATOMIC_SEQ_CST);
    pr_info("cpu%u: online apic=%u\n", cpu, apic_id());
    sti();
    if (smp_ap_hook)
        smp_ap_hook(cpu);
    for (;;) {
        cli();
        if (sched_is_ready())
            sched_ap_init(cpu);
        sti();
        halt();
    }
}

void smp_boot(void)
{
    u32 ids[PERCPU_MAX_CPUS];
    u32 got;

    if (!apic_available()) {
        pr_info("%u CPUs online\n", cpus_online);
        return;
    }
    got = apic_madt_ids(ids, PERCPU_MAX_CPUS);
    if (got < 2) {
        pr_info("%u CPUs online\n", cpus_online);
        return;
    }
    u32 bsp = apic_id();
    bool late_test = strstr(boot_cmdline(), "smp-test=late-ap") != NULL;

    __atomic_store_n(&online_apic_ids[0], bsp, __ATOMIC_RELEASE);

    for (u32 i = 0, cpu = 1; i < got && cpu < percpu_cpu_count(); i++) {
        if (ids[i] == bsp)
            continue;
        pr_info("smp: starting apic %u as cpu %u\n", ids[i], cpu);
        if (late_test && cpu == 1)
            ap_test_expected_id = ids[i];
        if (!ap_start(cpu, ids[i])) {
            if (late_test) {
                u64 hz = time_tsc_hz();
                u64 start = read_tsc();

                if (!hz)
                    panic("smp: late AP test has no TSC frequency");
                while (!__atomic_load_n(&ap_test_rejected, __ATOMIC_ACQUIRE)) {
                    if (read_tsc() - start > hz)
                        panic("smp: late AP did not reject startup token");
                    cpu_relax();
                }
                if (__atomic_load_n(&ap_test_wrong_identity, __ATOMIC_ACQUIRE) ||
                    __atomic_load_n(&cpus_online_mask, __ATOMIC_ACQUIRE) != 1 ||
                    __atomic_load_n(&cpus_online, __ATOMIC_ACQUIRE) != 1)
                    panic("smp: rejected AP entered online mask");
                pr_info("smp: AP rejected cpu=1 apic=%u; online mask=1 trampoline retained\n",
                        ap_test_expected_id);
            }
            break;
        }
        cpu++;
    }
    pr_info("%u CPUs online\n", cpus_online);
}
