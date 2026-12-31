#ifndef ASM_APIC_H
#define ASM_APIC_H

#include <freax/types.h>

#define APIC_TIMER_VECTOR    0x40
#define APIC_TLB_VECTOR      (APIC_TIMER_VECTOR + 1)
#define APIC_SPURIOUS_VECTOR 0xFF

#define LAPIC_ID        0x020
#define LAPIC_VERSION   0x030
#define LAPIC_TPR       0x080
#define LAPIC_EOI       0x0B0
#define LAPIC_SVR       0x0F0
#define LAPIC_ESR       0x280
#define LAPIC_LVT_CMCI  0x2F0
#define LAPIC_LVT_TIMER 0x320
#define LAPIC_LVT_LINT0 0x350
#define LAPIC_LVT_LINT1 0x360
#define LAPIC_LVT_ERROR 0x370
#define LAPIC_TIMER_INIT 0x380
#define LAPIC_TIMER_CUR  0x390
#define LAPIC_TIMER_DIV  0x3E0

#define LAPIC_SVR_ENABLE      (1u << 8)
#define LAPIC_LVT_MASKED      (1u << 16)
#define LAPIC_LVT_PERIODIC    (1u << 17)
#define LAPIC_LVT_EXTINT      (7u << 8)
#define LAPIC_TIMER_DIV_16    0x3u

#define IOAPIC_REGSEL 0x00
#define IOAPIC_IOWIN  0x10
#define IOAPIC_ID_REG 0x00
#define IOAPIC_VER_REG 0x01
#define IOAPIC_REDTBL_BASE 0x10

#define IOAPIC_RED_MASKED  (1u << 16)

#define LAPIC_ICR_LOW   0x300
#define LAPIC_ICR_HIGH  0x310
#define ICR_DELIVERY_INIT    (5u << 8)
#define ICR_DELIVERY_STARTUP (6u << 8)
#define ICR_LEVEL_ASSERT     (1u << 14)
#define ICR_SEND_PENDING     (1u << 12)
#define ICR_DEST_SHIFT       24

#define PIC1_CMD_PORT  0x20
#define PIC1_DATA_PORT 0x21
#define PIC2_CMD_PORT  0xA0
#define PIC2_DATA_PORT 0xA1

#define ACPI_RSDP_SIG "RSD PTR "
#define ACPI_MADT_SIG "APIC"

#define ACPI_MADT_LOCAL_APIC 0
#define ACPI_MADT_IO_APIC    1
#define ACPI_MADT_X2APIC     9

struct apic_info {
    u64 lapic_base;
    u32 lapic_ids[64];
    u32 lapic_id_count;
    u64 ioapic_base;
    u32 lapic_id;
    u32 ioapic_id;
    u32 ioapic_gsi_base;
    u32 cpu_count;
    bool have_madt;
};

bool acpi_madt_probe(struct apic_info *info);
bool acpi_poweroff(void);
bool acpi_reset(void);
void acpi_init_events(void);
void acpi_runtime_start_c(void);
int acpi_runtime_prepare_s5_c(unsigned short *type_a, unsigned short *type_b);

bool apic_init(void);
bool apic_available(void);
void apic_eoi(void);
bool apic_send_nmi(u32 apic_id);
u32 apic_id(void);
u32 apic_cpu_count(void);
u64 apic_lapic_base(void);
u64 apic_ioapic_base(void);

void apic_cpu_init_local(void);
void apic_send_init(u32 apic_id);
void apic_send_sipi(u32 apic_id, u32 vector);
bool apic_send_tlb_ipi(void);
u32 apic_madt_ids(u32 *out, u32 max);
bool apic_timer_init(void);
void apic_timer_start_ap(void);
void apic_timer_start_periodic(void);

void ioapic_init(u32 lapic_id);
void ioapic_set_entry(u32 gsi, u32 vector, bool masked);
void ioapic_mask_all(void);
void apic_irq_enable(u32 gsi);
void apic_irq_disable(u32 gsi);
void apic_mask_legacy_pic(void);
void apic_mask_lint0(void);

#endif
