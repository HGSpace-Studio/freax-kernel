#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/compiler.h>
#include <freax/panic.h>
#include <freax/fpu.h>
#include <asm/setup.h>
#include <asm/cpu.h>
#include <asm/gdt.h>
#include <asm/idt.h>
#include <asm/serial.h>
#include <asm/console.h>

#define MSR_APIC_BASE_ENABLE (1ull << 11)
#define MSR_APIC_BASE_BSP    (1ull << 8)
#define APIC_DEFAULT_BASE    0xFEE00000ull

static char cpu_vendor[13];
static char cpu_model[49];
static u32 cpu_max_leaf;
static u32 cpu_family;
static u32 cpu_model_num;
static u32 cpu_stepping;
static u32 cpu_feature_ecx;
static u32 cpu_feature_edx;
static u32 cpu_ext_edx;
static u32 cpu_ext_ecx;
static u32 cpu_leaf7_ebx;

void arch_cpu_init(void)
{
    struct cpuid_regs r;

    cpuid(0, 0, &r);
    cpu_max_leaf = r.eax;
    *(u32 *)&cpu_vendor[0] = r.ebx;
    *(u32 *)&cpu_vendor[4] = r.edx;
    *(u32 *)&cpu_vendor[8] = r.ecx;
    cpu_vendor[12] = 0;

    cpuid(1, 0, &r);
    cpu_stepping = r.eax & 0xF;
    cpu_model_num = (r.eax >> 4) & 0xF;
    cpu_family = (r.eax >> 8) & 0xF;
    cpu_feature_ecx = r.ecx;
    cpu_feature_edx = r.edx;

    cpuid(0x80000000u, 0, &r);
    if (r.eax >= 0x80000004u) {
        cpuid(0x80000002u, 0, &r);
        memcpy(cpu_model, &r, 16);
        cpuid(0x80000003u, 0, &r);
        memcpy(cpu_model + 16, &r, 16);
        cpuid(0x80000004u, 0, &r);
        memcpy(cpu_model + 32, &r, 16);
        cpu_model[48] = 0;
        for (int i = 0; i < 48; i++) {
            if (cpu_model[i] == 0)
                cpu_model[i] = ' ';
        }
        int end = 47;
        while (end >= 0 && cpu_model[end] == ' ')
            cpu_model[end--] = 0;
        const char *p = cpu_model;
        while (*p == ' ')
            p++;
        memmove(cpu_model, p, strlen(p) + 1);
    } else {
        strlcpy(cpu_model, "unknown", sizeof(cpu_model));
    }

    cpuid(0x80000001u, 0, &r);
    cpu_ext_edx = r.edx;
    cpu_ext_ecx = r.ecx;

    cpuid(7, 0, &r);
    cpu_leaf7_ebx = r.ebx;
}

const char *arch_cpu_vendor(void)
{
    return cpu_vendor;
}

const char *arch_cpu_model(void)
{
    return cpu_model;
}

bool arch_cpu_has(u32 feature_bit)
{
    return (cpu_feature_edx & feature_bit) != 0;
}

u32 arch_cpu_family(void)
{
    return cpu_family;
}

u32 arch_cpu_stepping(void)
{
    return cpu_stepping;
}

u32 arch_cpu_model_id(void)
{
    return cpu_model_num;
}

u32 arch_cpu_leaf7(void)
{
    return cpu_leaf7_ebx;
}

u32 arch_cpu_ext_edx(void)
{
    return cpu_ext_edx;
}

bool arch_cpu_has_nx(void)
{
    return (cpu_ext_edx & (1u << 20)) != 0;
}

bool arch_cpu_has_smep(void)
{
    return (cpu_leaf7_ebx & (1u << 7)) != 0;
}

bool arch_cpu_has_smap(void)
{
    return (cpu_leaf7_ebx & (1u << 20)) != 0;
}

/* Supervisor-mode execution prevention: the kernel only executes its own
 * image and modules (all U/S=0 mappings). SMAP is detected but intentionally
 * not enabled here because several uaccess paths still dereference user
 * virtual addresses directly; enabling it without converting those paths
 * would be unverified hardening. See evidence/E-REPORT.md.
 */
void arch_cpu_enable_fpu(void)
{
    struct cpuid_regs r;
    u64 cr0 = read_cr0();
    u64 cr4 = read_cr4();

    cr0 &= ~(CR0_CD | CR0_NW | CR0_EM | CR0_TS);
    cr0 |= CR0_MP | CR0_NE | CR0_WP;
    write_cr0(cr0);
    cr4 |= CR4_OSFXSR | CR4_OSXMMEXCPT;
    /* Enable XSAVE/AVX state management when the CPU supports it.  Linux
     * binaries built for x86-64-v3 (including modern glibc) select AVX code
     * via CPUID; without CR4.OSXSAVE and XCR0[2] they take #UD. */
    cpuid(1, 0, &r);
    if ((r.ecx & (1u << 26)) && (r.ecx & (1u << 28))) {
        u32 lo = 0, hi = 0;
        u32 leafd_lo = 0, leafd_hi = 0;
        struct cpuid_regs d;

        cr4 |= CR4_OSXSAVE;
        write_cr4(cr4);
        cpuid(0xd, 0, &d);
        leafd_lo = d.eax;
        leafd_hi = d.edx;
        if (leafd_lo & 0x4u) {
            lo = 7u; /* x87 + SSE + AVX (YMM) */
            hi = leafd_hi & 0u;
            __asm__ volatile("xsetbv" : : "a"(lo), "d"(hi), "c"(0u)
                             : "memory");
            fpu_set_xsave(true);
            return;
        }
    }
    write_cr4(cr4);
}

void arch_cpu_enable_smep(void)
{
    u64 cr4;

    if (!arch_cpu_has_smep())
        return;
    cr4 = read_cr4();
    if (!(cr4 & CR4_SMEP))
        write_cr4(cr4 | CR4_SMEP);
}

bool arch_cpu_smep_enabled(void)
{
    return (read_cr4() & CR4_SMEP) != 0;
}

bool arch_cpu_smap_enabled(void)
{
    return (read_cr4() & CR4_SMAP) != 0;
}

void arch_early_init(void)
{
    u64 cr0 = read_cr0();
    u64 cr4 = read_cr4();

    cr0 &= ~(CR0_CD | CR0_NW | CR0_EM);
    cr0 |= CR0_MP | CR0_NE | CR0_WP;
    write_cr0(cr0);

    cr4 |= CR4_OSFXSR | CR4_OSXMMEXCPT | CR4_PAE | CR4_PGE;
    write_cr4(cr4);
    arch_cpu_enable_fpu();
    arch_cpu_enable_smep();
    cpu_pat_enable_wc();
    pr_info("security: smep=%s smap=%s smap-capable=%s\n",
            arch_cpu_smep_enabled() ? "on" : "off",
            arch_cpu_smap_enabled() ? "on" : "off",
            arch_cpu_has_smap() ? "yes" : "no");

    u64 efer = read_msr(MSR_EFER);
    efer |= EFER_LME | EFER_SCE;
    if (arch_cpu_has_nx())
        efer |= EFER_NXE;
    write_msr(MSR_EFER, efer);
}

u32 arch_cpu_count(void)
{
    u32 a, b, c, d;

    cpuid_leaf(0, &a, &b, &c, &d);
    if (a < 1)
        return 1;
    cpuid_leaf(1, &a, &b, &c, &d);
    u32 logical = (b >> 16) & 0xFF;

    return logical ? logical : 1;
}

u64 arch_phys_memory_limit(void)
{
    u32 a, b, c, d;

    cpuid_leaf(0x80000000u, &a, &b, &c, &d);
    if (a >= 0x80000008u) {
        cpuid_leaf(0x80000008u, &a, &b, &c, &d);
        u32 bits = a & 0xFF;

        if (bits >= 32 && bits <= 52)
            return 1ull << bits;
    }
    return 1ull << 40;
}

void arch_halt(void)
{
    for (;;) {
        cli();
        halt();
    }
}

void arch_idle(void)
{
    sti();
    halt();
}
