#include <freax/types.h>
#include <freax/string.h>
#include <asm/gdt.h>
#include <asm/cpu.h>
#include <asm/percpu.h>

#define GDT_ENTRIES 8

static u64 gdt_table[PERCPU_MAX_CPUS][GDT_ENTRIES];
static struct tss64 tss[PERCPU_MAX_CPUS];
static struct desc_ptr gdtr[PERCPU_MAX_CPUS];
static u8 ist_stack[3][16384] __aligned(16);

static u64 make_desc(u32 base, u32 limit, u8 access, u8 gran)
{
    u64 d = 0;

    d |= (u64)(limit & 0xFFFF);
    d |= (u64)(base & 0xFFFF) << 16;
    d |= (u64)((base >> 16) & 0xFF) << 32;
    d |= (u64)access << 40;
    d |= (u64)((limit >> 16) & 0xF) << 48;
    d |= (u64)(gran & 0xF0) << 48;
    d |= (u64)((base >> 24) & 0xFF) << 56;
    return d;
}

extern void gdt_flush(u64 cs, u64 ds);

static void reload_segments(void)
{
    gdt_flush(GDT_KERNEL_CODE, GDT_KERNEL_DATA);
}

static void gdt_build_cpu(u32 cpu)
{
    u64 *table;
    struct tss64 *task_state;
    struct desc_ptr *desc;
    u64 tss_base;
    u64 tss_limit;

    if (cpu >= PERCPU_MAX_CPUS)
        return;
    table = gdt_table[cpu];
    task_state = &tss[cpu];
    desc = &gdtr[cpu];
    table[0] = 0;
    table[1] = make_desc(0, 0, 0x9A, 0xAF);
    table[2] = make_desc(0, 0, 0x92, 0xCF);
    table[3] = make_desc(0, 0, 0xF2, 0xCF);
    table[4] = make_desc(0, 0, 0xFA, 0xAF);
    table[5] = make_desc(0, 0, 0xF2, 0xCF);
    memset(task_state, 0, sizeof(*task_state));
    task_state->iomap_base = sizeof(*task_state);
    tss_base = (u64)(uintptr_t)task_state;
    tss_limit = sizeof(*task_state) - 1;
    table[6] = make_desc((u32)tss_base, (u32)tss_limit, 0x89, 0x00);
    table[7] = tss_base >> 32;
    desc->limit = (u16)(sizeof(gdt_table[cpu]) - 1);
    desc->base = (u64)(uintptr_t)table;
    lgdt(desc);
    reload_segments();
    ltr(GDT_TSS);
}

void gdt_init(void)
{
    gdt_build_cpu(0);
}

void gdt_init_cpu(u32 cpu)
{
    gdt_build_cpu(cpu);
}

static u32 gdt_cpu_id(void)
{
    if (percpu_ready())
        return percpu_cpu_id();
    return 0;
}

void gdt_get_desc(struct desc_ptr *out)
{
    u32 cpu = gdt_cpu_id();

    if (cpu >= PERCPU_MAX_CPUS)
        cpu = 0;
    *out = gdtr[cpu];
}

void gdt_set_kernel_stack(u64 rsp0)
{
    u32 cpu = gdt_cpu_id();

    if (cpu >= PERCPU_MAX_CPUS)
        cpu = 0;
    tss[cpu].rsp0 = rsp0;
}

struct tss64 *gdt_tss(void)
{
    u32 cpu = gdt_cpu_id();

    if (cpu >= PERCPU_MAX_CPUS)
        cpu = 0;
    return &tss[cpu];
}

void gdt_set_ist(u32 idx, u64 top)
{
    u32 cpu = gdt_cpu_id();

    if (cpu >= PERCPU_MAX_CPUS)
        cpu = 0;
    if (idx < 7)
        tss[cpu].ist[idx] = top;
}

u64 gdt_ist_top(u32 idx)
{
    return (u64)(uintptr_t)&ist_stack[idx][sizeof(ist_stack[idx])];
}
