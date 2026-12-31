#include <freax/types.h>
#include <freax/printk.h>
#include <freax/compiler.h>
#include <asm/apic.h>
#include <asm/cpu.h>
#include <asm/io.h>
#include <asm/idt.h>
#include <asm/pgtable.h>

#define IOAPIC_MAX_RED 24u
#define IOAPIC_DEST_SHIFT 24
#define IOAPIC_ID_SHIFT 24
#define IOAPIC_RED_COUNT_SHIFT 16
#define IOAPIC_ISA_GSI_MAX 16u

static volatile u32 *ioapic;
static u32 red_count;

static u32 ioapic_read(u32 reg)
{
    ioapic[IOAPIC_REGSEL / 4] = reg;
    return ioapic[IOAPIC_IOWIN / 4];
}

static void ioapic_write(u32 reg, u32 value)
{
    ioapic[IOAPIC_REGSEL / 4] = reg;
    ioapic[IOAPIC_IOWIN / 4] = value;
    (void)ioapic_read(IOAPIC_ID_REG);
}

void ioapic_set_entry(u32 gsi, u32 vector, bool masked)
{
    u32 low = (vector & 0xFF) | IOAPIC_RED_MASKED;

    ioapic_write(IOAPIC_REDTBL_BASE + gsi * 2, low);
    if (!masked)
        ioapic_write(IOAPIC_REDTBL_BASE + gsi * 2, low & ~IOAPIC_RED_MASKED);
}

void ioapic_mask_all(void)
{
    for (u32 gsi = 0; gsi < red_count; gsi++)
        ioapic_set_entry(gsi, IRQ_BASE + gsi, true);
}

void apic_irq_enable(u32 gsi)
{
    if (!ioapic || gsi >= red_count)
        return;
    ioapic_set_entry(gsi, IRQ_BASE + gsi, false);
}

void apic_irq_disable(u32 gsi)
{
    if (!ioapic || gsi >= red_count)
        return;
    ioapic_set_entry(gsi, IRQ_BASE + gsi, true);
}

void apic_mask_legacy_pic(void)
{
    outb(PIC1_DATA_PORT, 0xFF);
    outb(PIC2_DATA_PORT, 0xFF);
    io_delay();
}

void apic_mask_lint0(void)
{
    *(volatile u32 *)__va(apic_lapic_base() + LAPIC_LVT_LINT0) = LAPIC_LVT_MASKED;
}

void ioapic_init(u32 lapic_id)
{
    u8 imr1 = inb(PIC1_DATA_PORT);
    u8 imr2 = inb(PIC2_DATA_PORT);
    u32 ver, id;

    ioapic = __va(apic_ioapic_base());
    ver = ioapic_read(IOAPIC_VER_REG);
    id = ioapic_read(IOAPIC_ID_REG) >> IOAPIC_ID_SHIFT;
    red_count = ((ver >> IOAPIC_RED_COUNT_SHIFT) & 0xFF) + 1;
    if (red_count > IOAPIC_MAX_RED)
        red_count = IOAPIC_MAX_RED;
    ioapic_mask_all();
    for (u32 gsi = 0; gsi < IOAPIC_ISA_GSI_MAX && gsi < red_count; gsi++) {
        bool masked = gsi < 8 ? ((imr1 >> gsi) & 1) != 0 : ((imr2 >> (gsi - 8)) & 1) != 0;

        ioapic_write(IOAPIC_REDTBL_BASE + gsi * 2 + 1, lapic_id << IOAPIC_DEST_SHIFT);
        ioapic_set_entry(gsi, IRQ_BASE + gsi, masked);
    }
    pr_info("ioapic: id=%u ver=0x%lx entries=%u\n", id, (unsigned long)(ver & 0xFF), red_count);
    apic_mask_lint0();
    apic_mask_legacy_pic();
}
