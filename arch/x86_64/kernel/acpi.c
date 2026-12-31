#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/compiler.h>
#include <boot.h>
#include <asm/boot.h>
#include <asm/pgtable.h>
#include <asm/apic.h>
#include <asm/cpu.h>
#include <asm/io.h>
#include <asm/idt.h>
#include <freax/sched.h>
#include <freax/syscall.h>

#define ACPI_RSDP_LEGACY_LEN 20
#define ACPI_SDT_HEADER_LEN  36
#define ACPI_MADT_HEADER_LEN 44
#define ACPI_RSDP_RSDT_OFF   16
#define ACPI_RSDP_XSDT_OFF   24
#define ACPI_RSDP_REV_2      2

struct acpi_sdt_header {
    char signature[4];
    u32 length;
    u8 revision;
    u8 checksum;
    char oem_id[6];
    char oem_table_id[8];
    u32 oem_revision;
    u32 creator_id;
    u32 creator_revision;
} __packed;

struct acpi_madt {
    struct acpi_sdt_header hdr;
    u32 lapic_base;
    u32 flags;
} __packed;

struct acpi_madt_entry {
    u8 type;
    u8 length;
} __packed;

struct acpi_madt_local_apic {
    struct acpi_madt_entry hdr;
    u8 processor_id;
    u8 apic_id;
    u32 flags;
} __packed;

struct acpi_madt_x2apic {
    struct acpi_madt_entry hdr;
    u16 reserved;
    u32 apic_id;
    u32 flags;
    u32 processor_id;
} __packed;

struct acpi_madt_ioapic {
    struct acpi_madt_entry hdr;
    u8 ioapic_id;
    u8 reserved;
    u32 address;
    u32 gsi_base;
} __packed;

static bool rsdp_checksum_ok(const u8 *rsdp)
{
    u8 sum = 0;

    for (u32 i = 0; i < ACPI_RSDP_LEGACY_LEN; i++)
        sum = (u8)(sum + rsdp[i]);
    return sum == 0;
}

static const u8 *find_rsdp_phys(void)
{
    const struct freax_tag_u64 *tag = boot_find_tag(FREAX_TAG_ACPI_RSDP);

    if (!tag || !tag->value)
        return NULL;
    if (tag->value + ACPI_RSDP_LEGACY_LEN >= paging_phys_limit())
        return NULL;
    return __va(tag->value);
}

static bool table_in_range(u64 phys, u32 length)
{
    if (!length || length < ACPI_SDT_HEADER_LEN)
        return false;
    if (phys + length > paging_phys_limit())
        return false;
    return true;
}

static const struct acpi_sdt_header *find_table(const u8 *rsdp, const char *sig)
{
    bool xsdt = rsdp[15] >= ACPI_RSDP_REV_2;
    u64 root_phys = xsdt ? *(const u64 *)(const void *)(rsdp + ACPI_RSDP_XSDT_OFF)
                         : (u64)*(const u32 *)(const void *)(rsdp + ACPI_RSDP_RSDT_OFF);
    u64 phys_limit = paging_phys_limit();
    u32 entry_size;
    u32 count;
    const u8 *entries;
    const struct acpi_sdt_header *root;

    if (!root_phys || root_phys + ACPI_SDT_HEADER_LEN >= phys_limit)
        return NULL;
    root = __va(root_phys);
    if (!table_in_range(root_phys, root->length))
        return NULL;
    entry_size = xsdt ? 8 : 4;
    count = (root->length - ACPI_SDT_HEADER_LEN) / entry_size;
    entries = (const u8 *)root + ACPI_SDT_HEADER_LEN;
    for (u32 i = 0; i < count; i++) {
        u64 table_phys;
        const struct acpi_sdt_header *table;

        if (xsdt)
            table_phys = *(const u64 *)(const void *)(entries + i * entry_size);
        else
            table_phys = (u64)*(const u32 *)(const void *)(entries + i * entry_size);
        if (!table_phys || table_phys + ACPI_SDT_HEADER_LEN >= phys_limit)
            continue;
        table = __va(table_phys);
        if (!table_in_range(table_phys, table->length))
            continue;
        if (memcmp(table->signature, sig, 4) == 0)
            return table;
    }
    return NULL;
}

static const u8 *acpi_rsdp(void)
{
    const u8 *rsdp = find_rsdp_phys();

    if (!rsdp || memcmp(rsdp, ACPI_RSDP_SIG, 8) != 0 || !rsdp_checksum_ok(rsdp))
        return NULL;
    return rsdp;
}

bool acpi_madt_probe(struct apic_info *info)
{
    const u8 *rsdp;

    memset(info, 0, sizeof(*info));
    rsdp = acpi_rsdp();
    if (!rsdp)
        return false;

    const struct acpi_sdt_header *hdr = find_table(rsdp, ACPI_MADT_SIG);

    if (!hdr)
        return false;
    const struct acpi_madt *madt = (const struct acpi_madt *)hdr;
    const u8 *base = (const u8 *)madt;
    u32 offset = ACPI_MADT_HEADER_LEN;

    info->have_madt = true;
    info->lapic_base = madt->lapic_base;
    while (offset + sizeof(struct acpi_madt_entry) <= madt->hdr.length) {
        const struct acpi_madt_entry *entry =
            (const struct acpi_madt_entry *)(const void *)(base + offset);

        if (entry->length < sizeof(struct acpi_madt_entry))
            break;
        if (offset + entry->length > madt->hdr.length)
            break;
        if (entry->type == ACPI_MADT_LOCAL_APIC &&
            entry->length >= sizeof(struct acpi_madt_local_apic)) {
            const struct acpi_madt_local_apic *apic =
                (const struct acpi_madt_local_apic *)(const void *)entry;

            if ((apic->flags & 1u) && info->cpu_count == 0)
                info->lapic_id = apic->apic_id;
            if ((apic->flags & 1u) && info->lapic_id_count < ARRAY_SIZE(info->lapic_ids))
                info->lapic_ids[info->lapic_id_count++] = apic->apic_id;
            if (apic->flags & 1u)
                info->cpu_count++;
        } else if (entry->type == ACPI_MADT_X2APIC &&
                   entry->length >= sizeof(struct acpi_madt_x2apic)) {
            const struct acpi_madt_x2apic *x2 =
                (const struct acpi_madt_x2apic *)(const void *)entry;

            if (x2->flags & 1u)
                info->cpu_count++;
        } else if (entry->type == ACPI_MADT_IO_APIC &&
                   entry->length >= sizeof(struct acpi_madt_ioapic)) {
            const struct acpi_madt_ioapic *io =
                (const struct acpi_madt_ioapic *)(const void *)entry;

            if (!info->ioapic_base) {
                info->ioapic_base = io->address;
                info->ioapic_id = io->ioapic_id;
                info->ioapic_gsi_base = io->gsi_base;
            }
        }
        offset += entry->length;
    }
    return info->lapic_base && info->ioapic_base && info->cpu_count;
}

#define ACPI_FADT_SIG        "FACP"
#define ACPI_FADT_DSDT       40
#define ACPI_FADT_SCI_INT    46
#define ACPI_FADT_PM1A_EVT   56
#define ACPI_FADT_PM1B_EVT   60
#define ACPI_FADT_PM1A_CNT   64
#define ACPI_FADT_PM1B_CNT   68
#define ACPI_FADT_RESET_REG  116
#define ACPI_FADT_RESET_VAL  128
#define ACPI_FADT_X_DSDT     140
#define ACPI_FADT_X_PM1A_EVT 148
#define ACPI_FADT_X_PM1B_EVT 160
#define ACPI_FADT_X_PM1A_CNT 172
#define ACPI_FADT_X_PM1B_CNT 184
#define ACPI_GAS_IO_SPACE    1
#define ACPI_SLP_EN          (1u << 13)
#define ACPI_SLP_TYP_SHIFT   10
#define ACPI_PM1_PWRBTN_STS  0x0100
#define ACPI_PM1_PWRBTN_EN   0x0100

struct acpi_gas {
    u8 space_id;
    u8 bit_width;
    u8 bit_offset;
    u8 access_size;
    u64 address;
} __packed;

static u32 fadt_block(const u8 *fadt, u32 legacy_off, u32 gas_off)
{
    u32 len = ((const struct acpi_sdt_header *)fadt)->length;
    u32 block = 0;

    if (gas_off + sizeof(struct acpi_gas) <= len) {
        const struct acpi_gas *gas =
            (const struct acpi_gas *)(const void *)(fadt + gas_off);

        if (gas->space_id == ACPI_GAS_IO_SPACE && gas->address &&
            gas->address < 0x10000u)
            block = (u32)gas->address;
    }
    if (!block && legacy_off + 4 <= len)
        block = *(const u32 *)(const void *)(fadt + legacy_off);
    return block;
}

static const u8 *acpi_fadt(void)
{
    const u8 *rsdp = acpi_rsdp();

    if (!rsdp)
        return NULL;
    return (const u8 *)find_table(rsdp, ACPI_FADT_SIG);
}

static bool aml_skip_pkglen(const u8 *p, u32 n, u32 *pos, u32 *pkg_len)
{
    u32 start = *pos;
    u8 lead;
    u32 extra;
    u32 value;

    if (start >= n)
        return false;
    lead = p[start];
    extra = lead >> 6;
    if (extra > 3 || start + 1 + extra > n)
        return false;
    if (!extra) {
        value = lead & 0x3F;
    } else {
        value = lead & 0x0F;
        for (u32 i = 0; i < extra; i++)
            value |= (u32)p[start + 1 + i] << (4 + i * 8);
    }
    *pos = start + 1 + extra;
    if (pkg_len)
        *pkg_len = value;
    return true;
}

static bool aml_parse_int(const u8 *p, u32 n, u32 *pos, u32 *out)
{
    u8 op;

    if (*pos >= n)
        return false;
    op = p[(*pos)++];
    if (op == 0x00) {
        *out = 0;
        return true;
    }
    if (op == 0x01) {
        *out = 1;
        return true;
    }
    if (op == 0xFF) {
        *out = 0xFFFFFFFFu;
        return true;
    }
    if (op == 0x0A) {
        if (*pos + 1 > n)
            return false;
        *out = p[(*pos)++];
        return true;
    }
    if (op == 0x0B) {
        if (*pos + 2 > n)
            return false;
        *out = (u32)p[*pos] | ((u32)p[*pos + 1] << 8);
        *pos += 2;
        return true;
    }
    if (op == 0x0C || op == 0x0E) {
        u32 width = op == 0x0C ? 4 : 8;

        if (*pos + width > n)
            return false;
        *out = (u32)p[*pos] | ((u32)p[*pos + 1] << 8) |
               ((u32)p[*pos + 2] << 16) | ((u32)p[*pos + 3] << 24);
        *pos += width;
        return true;
    }
    return false;
}

/* Find Name(_S5, Package(...)) in the DSDT AML and return SLP_TYPa/SLP_TYPb. */
static bool acpi_dsdt_s5(const u8 *fadt, u32 *type_a, u32 *type_b)
{
    u64 phys = 0;
    u32 len;
    u32 n;
    const u8 *tbl;
    const u8 *aml;
    u32 flen = ((const struct acpi_sdt_header *)fadt)->length;

    if (flen >= ACPI_FADT_X_DSDT + 8)
        phys = *(const u64 *)(const void *)(fadt + ACPI_FADT_X_DSDT);
    if (!phys && flen >= ACPI_FADT_DSDT + 4)
        phys = *(const u32 *)(const void *)(fadt + ACPI_FADT_DSDT);
    if (!phys || phys + ACPI_SDT_HEADER_LEN >= paging_phys_limit())
        return false;
    tbl = __va(phys);
    if (memcmp(tbl, "DSDT", 4) != 0)
        return false;
    len = *(const u32 *)(const void *)(tbl + 4);
    if (!table_in_range(phys, len))
        return false;
    aml = tbl + ACPI_SDT_HEADER_LEN;
    n = len - ACPI_SDT_HEADER_LEN;
    for (u32 i = 0; i + 8 < n; i++) {
        if (aml[i] != 0x08 || aml[i + 1] != '_' || aml[i + 2] != 'S' ||
            aml[i + 3] != '5' || aml[i + 4] != '_')
            continue;
        u32 pos = i + 5;
        u32 pkg;
        u32 count;
        u32 a = 0;
        u32 b = 0;

        if (pos >= n || aml[pos] != 0x12)
            continue;
        pos++;
        if (!aml_skip_pkglen(aml, n, &pos, &pkg) || pos >= n)
            continue;
        count = aml[pos++];
        if (count < 2)
            continue;
        if (!aml_parse_int(aml, n, &pos, &a) ||
            !aml_parse_int(aml, n, &pos, &b))
            continue;
        *type_a = a;
        *type_b = b;
        return true;
    }
    return false;
}

static void acpi_write_s5(u16 pm1a, u16 pm1b, u32 typa, u32 typb)
{
    u16 va = (u16)((typa << ACPI_SLP_TYP_SHIFT) | ACPI_SLP_EN);
    u16 vb = (u16)((typb << ACPI_SLP_TYP_SHIFT) | ACPI_SLP_EN);

    if (pm1a)
        outw(pm1a, va);
    if (pm1b)
        outw(pm1b, vb);
}

static bool acpi_try_s5(u16 pm1a, u16 pm1b, u32 type)
{
    acpi_write_s5(pm1a, pm1b, type, type);
    for (u32 i = 0; i < 2000000; i++)
        cpu_relax();
    return false;
}

bool acpi_poweroff(void)
{
    const u8 *fadt = acpi_fadt();
    u16 pm1a;
    u16 pm1b;
    u32 ta = 0;
    u32 tb = 0;

    if (!fadt)
        return false;
    pm1a = (u16)fadt_block(fadt, ACPI_FADT_PM1A_CNT, ACPI_FADT_X_PM1A_CNT);
    pm1b = (u16)fadt_block(fadt, ACPI_FADT_PM1B_CNT, ACPI_FADT_X_PM1B_CNT);
    if (!pm1a)
        return false;
    bool have_s5 = acpi_dsdt_s5(fadt, &ta, &tb);
    {
        unsigned short ua = 0, ub = 0;
        int prepared = acpi_runtime_prepare_s5_c(&ua, &ub);

        if (prepared == 0 && (ua || ub)) {
            ta = ((u32)ua) >> 10;
            tb = ((u32)ub) >> 10;
            have_s5 = true;
        }
    }

    pr_info("acpi: poweroff pm1a=%04x pm1b=%04x s5=%u/%u found=%u\n", pm1a,
            pm1b, ta, tb, have_s5 ? 1u : 0u);
    if (have_s5) {
        acpi_write_s5(pm1a, pm1b, ta, tb);
        for (u32 i = 0; i < 4000000; i++)
            cpu_relax();
        return false;
    }
    for (u32 type = 5; type < 8; type++)
        acpi_try_s5(pm1a, pm1b, type);
    return false;
}

bool acpi_reset(void)
{
    const u8 *fadt = acpi_fadt();
    const struct acpi_gas *gas;
    u8 value;

    if (!fadt)
        return false;
    if (ACPI_FADT_RESET_REG + sizeof(struct acpi_gas) + 1 >
        ((const struct acpi_sdt_header *)fadt)->length)
        return false;
    gas = (const struct acpi_gas *)(const void *)(fadt + ACPI_FADT_RESET_REG);
    value = *(const u8 *)(const void *)(fadt + ACPI_FADT_RESET_VAL);
    if (gas->space_id != ACPI_GAS_IO_SPACE || !gas->address || !value)
        return false;
    outb((u16)gas->address, value);
    for (u32 i = 0; i < 2000000; i++)
        cpu_relax();
    return false;
}

static u16 acpi_pm1a_evt;
static u16 acpi_pm1b_evt;
static volatile bool acpi_pwr_pending;

static void acpi_sci_irq(struct pt_regs *regs, void *data)
{
    u16 sts;

    (void)regs;
    (void)data;
    sts = inw(acpi_pm1a_evt);
    if (sts & ACPI_PM1_PWRBTN_STS) {
        outw(acpi_pm1a_evt, ACPI_PM1_PWRBTN_STS);
        acpi_pwr_pending = true;
    }
    if (acpi_pm1b_evt) {
        u16 stsb = inw(acpi_pm1b_evt);

        if (stsb & ACPI_PM1_PWRBTN_STS) {
            outw(acpi_pm1b_evt, ACPI_PM1_PWRBTN_STS);
            acpi_pwr_pending = true;
        }
    }
}

static void acpi_pwr_thread(void *arg)
{
    (void)arg;
    for (;;) {
        u16 sts;

        sched_sleep_ms(100);
        if (!acpi_pm1a_evt)
            continue;
        /* uACPI masks fixed events while initializing its own event table;
         * keep the firmware power-button enable asserted for Freax's poll. */
        {
            u16 en = inw((u16)(acpi_pm1a_evt + 2));

            if (!(en & ACPI_PM1_PWRBTN_EN))
                outw((u16)(acpi_pm1a_evt + 2), (u16)(en | ACPI_PM1_PWRBTN_EN));
        }
        sts = inw(acpi_pm1a_evt);
        if (sts & ACPI_PM1_PWRBTN_STS) {
            outw(acpi_pm1a_evt, ACPI_PM1_PWRBTN_STS);
            acpi_pwr_pending = true;
        }
        if (acpi_pm1b_evt) {
            u16 stsb = inw(acpi_pm1b_evt);

            if (stsb & ACPI_PM1_PWRBTN_STS) {
                outw(acpi_pm1b_evt, ACPI_PM1_PWRBTN_STS);
                acpi_pwr_pending = true;
            }
        }
        if (acpi_pwr_pending) {
            acpi_pwr_pending = false;
            pr_info("acpi: power button pressed\n");
            machine_poweroff();
        }
    }
}

void acpi_init_events(void)
{
    const u8 *fadt = acpi_fadt();
    u32 evt;
    u32 evtb;
    u16 sci = 0;
    u16 en;

    if (!fadt)
        return;
    evt = fadt_block(fadt, ACPI_FADT_PM1A_EVT, ACPI_FADT_X_PM1A_EVT);
    evtb = fadt_block(fadt, ACPI_FADT_PM1B_EVT, ACPI_FADT_X_PM1B_EVT);
    if (!evt || evt >= 0x10000u)
        return;
    if (((const struct acpi_sdt_header *)fadt)->length >= ACPI_FADT_SCI_INT + 2)
        sci = *(const u16 *)(const void *)(fadt + ACPI_FADT_SCI_INT);
    acpi_pm1a_evt = (u16)evt;
    acpi_pm1b_evt = evtb < 0x10000u ? (u16)evtb : 0;
    /* Clear stale status and enable the power-button event. */
    outw(acpi_pm1a_evt, (u16)(inw(acpi_pm1a_evt) & 0xFFFF));
    en = inw((u16)(acpi_pm1a_evt + 2));
    outw((u16)(acpi_pm1a_evt + 2), (u16)(en | ACPI_PM1_PWRBTN_EN));
    if (acpi_pm1b_evt) {
        outw(acpi_pm1b_evt, inw(acpi_pm1b_evt));
        en = inw((u16)(acpi_pm1b_evt + 2));
        outw((u16)(acpi_pm1b_evt + 2), (u16)(en | ACPI_PM1_PWRBTN_EN));
    }
    if (sci < 16)
        irq_request(sci, acpi_sci_irq, NULL, "acpi-sci");
    kthread_create("acpipwr", acpi_pwr_thread, NULL);
    pr_info("acpi: events evt=%04x evtb=%04x sci=%u\n", acpi_pm1a_evt,
            acpi_pm1b_evt, sci);
}
