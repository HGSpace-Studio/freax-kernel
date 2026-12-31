#include <freax/types.h>
#include <freax/printk.h>
#include <freax/fs.h>
#include <freax/panic.h>
#include <asm/apic.h>
#include <asm/cpu.h>
#include <asm/io.h>

struct idt_pointer {
    u16 limit;
    u64 base;
} __packed;

void machine_poweroff(void)
{
    pr_info("power: ACPI S5 request\n");
    fs_sync_all();
    acpi_poweroff();
    pr_err("power: poweroff unsupported by firmware, halting\n");
    for (;;) {
        sti();
        halt();
    }
}

void machine_restart(void)
{
    struct idt_pointer idt = { 0, 0 };

    pr_info("power: reset request\n");
    fs_sync_all();
    acpi_reset();
    outb(0x64, 0xfe);
    for (u32 i = 0; i < 100000; i++)
        cpu_relax();
    __asm__ volatile("lidt %0" : : "m"(idt));
    __asm__ volatile("int3");
    for (;;) {
        sti();
        halt();
    }
}
