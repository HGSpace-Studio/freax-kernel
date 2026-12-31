#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/compiler.h>
#include <freax/panic.h>
#include <asm/apic.h>
#include <asm/cpu.h>
#include <asm/io.h>
#include <asm/pgtable.h>

#define APIC_MMIO_MAP_LEN 0x1000ull
#define APIC_BASE_ADDR_MASK 0x000FFFFFFFFFF000ull
#define APIC_BASE_ENABLE    (1ull << 11)
#define APIC_BASE_BSP       (1ull << 8)
#define ICR_ALL_EXCLUDING_SELF (3u << 18)
#define ICR_WAIT_POLLS 1000000u

static struct apic_info info;
static volatile u32 *lapic;
static bool apic_ready;

static u32 lapic_read(u32 reg)
{
    return lapic[reg / 4];
}

static void lapic_write(u32 reg, u32 value)
{
    lapic[reg / 4] = value;
    (void)lapic_read(LAPIC_ID);
}

u64 apic_lapic_base(void)
{
    return info.lapic_base;
}

u64 apic_ioapic_base(void)
{
    return info.ioapic_base;
}

u32 apic_id(void)
{
    return lapic ? (lapic_read(LAPIC_ID) >> 24) : 0;
}

u32 apic_cpu_count(void)
{
    return info.cpu_count ? info.cpu_count : 1;
}

u32 apic_madt_ids(u32 *out, u32 max)
{
    u32 n = MIN(info.lapic_id_count, max);

    for (u32 i = 0; i < n; i++)
        out[i] = info.lapic_ids[i];
    return n;
}

void apic_cpu_init_local(void)
{
    if (!lapic)
        return;
    lapic_write(LAPIC_TPR, 0);
    lapic_write(LAPIC_SVR, LAPIC_SVR_ENABLE | APIC_SPURIOUS_VECTOR);
    lapic_write(LAPIC_LVT_TIMER, LAPIC_LVT_MASKED);
    lapic_write(LAPIC_LVT_ERROR, LAPIC_LVT_MASKED | 0xFE);
    lapic_write(LAPIC_LVT_LINT0, LAPIC_LVT_MASKED);
}

static void icr_wait(void)
{
    for (u32 i = 0; i < 1000000u; i++) {
        if (!(lapic_read(LAPIC_ICR_LOW) & ICR_SEND_PENDING))
            return;
        cpu_relax();
    }
}

bool apic_send_tlb_ipi(void)
{
    if (!apic_ready)
        return false;
    for (u32 i = 0; i < ICR_WAIT_POLLS; i++) {
        if (!(lapic_read(LAPIC_ICR_LOW) & ICR_SEND_PENDING)) {
            lapic_write(LAPIC_ICR_LOW, ICR_ALL_EXCLUDING_SELF | APIC_TLB_VECTOR);
            for (u32 j = 0; j < ICR_WAIT_POLLS; j++) {
                if (!(lapic_read(LAPIC_ICR_LOW) & ICR_SEND_PENDING))
                    return true;
                cpu_relax();
            }
            return false;
        }
        cpu_relax();
    }
    return false;
}

bool apic_send_nmi(u32 apic_id)
{
    if (!apic_ready)
        return false;
    for (u32 i = 0; i < ICR_WAIT_POLLS; i++) {
        if (!(lapic_read(LAPIC_ICR_LOW) & ICR_SEND_PENDING)) {
            lapic_write(LAPIC_ICR_HIGH, apic_id << ICR_DEST_SHIFT);
            lapic_write(LAPIC_ICR_LOW, 0x00004400u); /* NMI, assert, physical */
            return true;
        }
        cpu_relax();
    }
    return false;
}

void apic_send_init(u32 apic_id)
{
    if (!lapic)
        return;
    lapic_write(LAPIC_ICR_HIGH, apic_id << ICR_DEST_SHIFT);
    lapic_write(LAPIC_ICR_LOW, ICR_DELIVERY_INIT | ICR_LEVEL_ASSERT);
    icr_wait();
}

void apic_send_sipi(u32 apic_id, u32 vector)
{
    if (!lapic)
        return;
    lapic_write(LAPIC_ICR_HIGH, apic_id << ICR_DEST_SHIFT);
    lapic_write(LAPIC_ICR_LOW, ICR_DELIVERY_STARTUP | (vector & 0xFF));
    icr_wait();
}

bool apic_available(void)
{
    return apic_ready;
}

void apic_eoi(void)
{
    if (lapic)
        lapic_write(LAPIC_EOI, 0);
}

bool apic_init(void)
{
    u64 apic_base = read_msr(MSR_APIC_BASE);

    if (!acpi_madt_probe(&info)) {
        pr_info("apic: MADT unavailable, fallback to 8259 + PIT\n");
        return false;
    }
    if (!(apic_base & APIC_BASE_ENABLE)) {
        write_msr(MSR_APIC_BASE, apic_base | APIC_BASE_ENABLE);
        apic_base = read_msr(MSR_APIC_BASE);
    }
    info.lapic_base = apic_base & APIC_BASE_ADDR_MASK;
    paging_map_mmio(info.lapic_base, APIC_MMIO_MAP_LEN);
    paging_map_mmio(info.ioapic_base, APIC_MMIO_MAP_LEN);
    lapic = __va(info.lapic_base);
    if ((lapic_read(LAPIC_VERSION) & 0xFF) == 0x00 ||
        (lapic_read(LAPIC_VERSION) & 0xFF) == 0xFF) {
        pr_info("apic: LAPIC version probe failed, fallback to 8259 + PIT\n");
        lapic = NULL;
        return false;
    }
    lapic_write(LAPIC_TPR, 0);
    lapic_write(LAPIC_SVR, LAPIC_SVR_ENABLE | APIC_SPURIOUS_VECTOR);
    lapic_write(LAPIC_LVT_TIMER, LAPIC_LVT_MASKED);
    lapic_write(LAPIC_LVT_ERROR, LAPIC_LVT_MASKED | 0xFE);
    apic_ready = true;
    pr_info("apic: lapic=0x%lx ioapic=0x%lx cpus=%u\n", info.lapic_base,
            info.ioapic_base, info.cpu_count);
    return true;
}
