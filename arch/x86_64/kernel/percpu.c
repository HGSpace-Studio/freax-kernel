#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/mm.h>
#include <freax/panic.h>
#include <asm/percpu.h>
#include <asm/cpu.h>
#include <asm/apic.h>
#include <asm/pgtable.h>

struct percpu_hdr {
    u64 self;
    u32 cpu;
    u32 pad;
};

#define PERCPU_AREA_BYTES 8192
static u8 percpu_areas[PERCPU_MAX_CPUS][PERCPU_AREA_BYTES]
    __attribute__((aligned(4096)));
static u64 bases[PERCPU_MAX_CPUS];
static u32 cpu_count;
static u64 area_size;
static bool percpu_up;

bool percpu_ready(void)
{
    return percpu_up;
}

u64 percpu_area_size(void)
{
    return area_size;
}

u32 percpu_cpu_count(void)
{
    return cpu_count ? cpu_count : 1;
}

u64 percpu_base(u32 cpu)
{
    if (cpu >= PERCPU_MAX_CPUS)
        return 0;
    return bases[cpu];
}

u32 percpu_cpu_id(void)
{
    u32 v;

    __asm__ volatile("movl %%gs:8, %0" : "=r"(v));
    return v;
}

void percpu_cpu_start(u32 cpu)
{
    if (cpu >= cpu_count)
        panic("percpu: cpu %u out of range (%u)", cpu, cpu_count);
    write_msr(MSR_GS_BASE, bases[cpu]);
    write_msr(MSR_KERNEL_GS_BASE, bases[cpu]);
}

void percpu_init(void)
{
    u64 need = PERCPU_HEADER_OFFSET + (u64)(__percpu_end - __percpu_start);

    area_size = (u64)ALIGN(need, PAGE_SIZE);
    if (area_size > PERCPU_AREA_BYTES)
        panic("percpu: area %lu exceeds static budget", (unsigned long)area_size);
    cpu_count = apic_available() ? apic_cpu_count() : 1;
    if (cpu_count > PERCPU_MAX_CPUS)
        cpu_count = PERCPU_MAX_CPUS;
    if (!area_size)
        area_size = PAGE_SIZE;
    for (u32 i = 0; i < cpu_count; i++) {
        u64 addr = (u64)(uintptr_t)percpu_areas[i];
        struct percpu_hdr *hdr;

        memset((void *)(uintptr_t)addr, 0, area_size);
        memcpy((void *)(uintptr_t)(addr + PERCPU_HEADER_OFFSET), __percpu_start,
               (usize)(__percpu_end - __percpu_start));
        hdr = (struct percpu_hdr *)(uintptr_t)addr;
        hdr->self = addr;
        hdr->cpu = i;
        bases[i] = addr;
    }
    percpu_cpu_start(0);
    percpu_up = true;
    pr_info("percpu: cpus=%u area=%lu bytes\n", cpu_count, (unsigned long)area_size);
}
