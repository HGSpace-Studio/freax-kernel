#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/irqsoff.h>
#include <freax/time.h>
#include <freax/sched.h>
#include <asm/cpu.h>
#include <asm/percpu.h>

volatile u32 irqsoff_active;

static u64 off_start[PERCPU_MAX_CPUS];
static u8 off_tracking[PERCPU_MAX_CPUS];
static u64 max_ns;
static u64 max_addr;
static u64 samples;

static u32 cpu_slot(void)
{
    u32 cpu = percpu_ready() ? percpu_cpu_id() : 0;

    return cpu < PERCPU_MAX_CPUS ? cpu : 0;
}

void irqsoff_begin(void)
{
    u32 cpu = cpu_slot();

    if (off_tracking[cpu])
        return;
    off_tracking[cpu] = 1;
    off_start[cpu] = read_tsc();
}

void irqsoff_end(void)
{
    u32 cpu = cpu_slot();
    u64 delta;
    u64 ns;
    u64 addr;

    if (!off_tracking[cpu])
        return;
    off_tracking[cpu] = 0;
    delta = read_tsc() - off_start[cpu];
    ns = time_tsc_to_ns(delta);
    addr = (u64)(uintptr_t)__builtin_return_address(0);
    samples++;
    if (ns > max_ns) {
        max_ns = ns;
        max_addr = addr;
    }
}

void irqsoff_start_trace(void)
{
    irqsoff_reset();
    irqsoff_active = 1;
}

void irqsoff_stop_trace(void)
{
    irqsoff_active = 0;
}

void irqsoff_reset(void)
{
    memset(off_tracking, 0, sizeof(off_tracking));
    max_ns = 0;
    max_addr = 0;
    samples = 0;
}

u64 irqsoff_max_ns(void)
{
    return max_ns;
}

u64 irqsoff_max_addr(void)
{
    return max_addr;
}

u64 irqsoff_samples(void)
{
    return samples;
}

void irqsoff_selftest(void)
{
    u64 before;
    u64 spin;
    u64 target;
    u64 worst;

    irqsoff_start_trace();
    before = read_tsc();
    target = time_tsc_hz() / 1000ull;
    do {
        spin = read_tsc() - before;
    } while (spin < target);
    {
        u64 flags = irq_save();
        u64 t0 = read_tsc();

        while (read_tsc() - t0 < target)
            cpu_relax();
        irq_restore(flags);
    }
    irqsoff_stop_trace();
    worst = irqsoff_max_ns() / 1000ull;
    pr_info("[irqsoff] max_us=%lu addr=0x%lx samples=%lu result=%s\n",
            (unsigned long)worst, (unsigned long)irqsoff_max_addr(),
            (unsigned long)irqsoff_samples(),
            (worst >= 500 && irqsoff_max_addr()) ? "PASS" : "FAIL");
}
