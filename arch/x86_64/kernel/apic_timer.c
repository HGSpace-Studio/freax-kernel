#include <freax/types.h>
#include <freax/printk.h>
#include <freax/compiler.h>
#include <freax/time.h>
#include <freax/panic.h>
#include <asm/apic.h>
#include <asm/cpu.h>
#include <asm/idt.h>
#include <asm/pgtable.h>

#define APIC_TIMER_CAL_MS   10ull
#define APIC_TIMER_MAX_COUNT 0xFFFFFFFFull

extern void isr64(void);

static u64 timer_hz;
static u64 timer_reload;

static u32 lapic_reg_read(u32 reg)
{
    return *(volatile u32 *)__va(apic_lapic_base() + reg);
}

static void lapic_reg_write(u32 reg, u32 value)
{
    *(volatile u32 *)__va(apic_lapic_base() + reg) = value;
    (void)lapic_reg_read(LAPIC_ID);
}

bool apic_timer_init(void)
{
    u64 tsc_hz = time_tsc_hz();
    u64 start_tsc, elapsed_tsc, counted;
    u32 cur;

    if (!apic_available() || !tsc_hz)
        return false;
    lapic_reg_write(LAPIC_TIMER_DIV, LAPIC_TIMER_DIV_16);
    lapic_reg_write(LAPIC_LVT_TIMER, LAPIC_LVT_MASKED);
    lapic_reg_write(LAPIC_TIMER_INIT, (u32)APIC_TIMER_MAX_COUNT);
    start_tsc = read_tsc();
    do {
        elapsed_tsc = read_tsc() - start_tsc;
    } while (elapsed_tsc < tsc_hz * APIC_TIMER_CAL_MS / 1000ull);
    cur = lapic_reg_read(LAPIC_TIMER_CUR);
    counted = APIC_TIMER_MAX_COUNT - cur;
    lapic_reg_write(LAPIC_TIMER_INIT, 0);
    if (!counted || !elapsed_tsc)
        return false;
    timer_hz = counted * tsc_hz / elapsed_tsc;
    timer_reload = timer_hz / HZ;
    if (!timer_reload)
        timer_reload = 1;
    if (timer_reload > APIC_TIMER_MAX_COUNT)
        timer_reload = APIC_TIMER_MAX_COUNT;
    idt_set_gate(APIC_TIMER_VECTOR, (u64)(uintptr_t)isr64, 0, 0);
    pr_info("apic-timer: hz=%lu reload=%lu div=16 periodic=%lums\n",
            (unsigned long)timer_hz, (unsigned long)timer_reload,
            (unsigned long)(1000ull / HZ));
    return true;
}

void apic_timer_start_ap(void)
{
    lapic_reg_write(LAPIC_TIMER_DIV, LAPIC_TIMER_DIV_16);
    lapic_reg_write(LAPIC_LVT_TIMER, APIC_TIMER_VECTOR | LAPIC_LVT_PERIODIC);
    lapic_reg_write(LAPIC_TIMER_INIT, (u32)timer_reload);
}

void apic_timer_start_periodic(void)
{
    lapic_reg_write(LAPIC_LVT_TIMER, APIC_TIMER_VECTOR | LAPIC_LVT_PERIODIC);
    lapic_reg_write(LAPIC_TIMER_INIT, (u32)timer_reload);
}
