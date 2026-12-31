#ifndef ASM_CPU_H
#define ASM_CPU_H

#include <freax/types.h>
#include <freax/irqsoff.h>

struct cpuid_regs {
    u32 eax;
    u32 ebx;
    u32 ecx;
    u32 edx;
};

static inline void cpuid(u32 leaf, u32 subleaf, struct cpuid_regs *out)
{
    __asm__ volatile("cpuid"
                     : "=a"(out->eax), "=b"(out->ebx), "=c"(out->ecx), "=d"(out->edx)
                     : "a"(leaf), "c"(subleaf));
}

static inline u64 read_cr0(void)
{
    u64 v;
    __asm__ volatile("mov %%cr0, %0" : "=r"(v));
    return v;
}

static inline void write_cr0(u64 v)
{
    __asm__ volatile("mov %0, %%cr0" : : "r"(v) : "memory");
}

static inline u64 read_cr2(void)
{
    u64 v;
    __asm__ volatile("mov %%cr2, %0" : "=r"(v));
    return v;
}

static inline u64 read_cr3(void)
{
    u64 v;
    __asm__ volatile("mov %%cr3, %0" : "=r"(v));
    return v;
}

static inline void write_cr3(u64 v)
{
    __asm__ volatile("mov %0, %%cr3" : : "r"(v) : "memory");
}

static inline u64 read_cr4(void)
{
    u64 v;
    __asm__ volatile("mov %%cr4, %0" : "=r"(v));
    return v;
}

static inline void write_cr4(u64 v)
{
    __asm__ volatile("mov %0, %%cr4" : : "r"(v) : "memory");
}

#define CR0_PE  (1ull << 0)
#define CR0_MP  (1ull << 1)
#define CR0_EM  (1ull << 2)
#define CR0_TS  (1ull << 3)
#define CR0_ET  (1ull << 4)
#define CR0_NE  (1ull << 5)
#define CR0_WP  (1ull << 16)
#define CR0_NW  (1ull << 29)
#define CR0_CD  (1ull << 30)
#define CR0_PG  (1ull << 31)

#define CR4_PAE    (1ull << 5)
#define CR4_PGE    (1ull << 7)
#define CR4_OSFXSR (1ull << 9)
#define CR4_OSXMMEXCPT (1ull << 10)
#define CR4_FSGSBASE (1ull << 16)
#define CR4_OSXSAVE (1ull << 18)
#define CR4_SMEP   (1ull << 20)
#define CR4_SMAP   (1ull << 21)

#define EFER_SCE  (1ull << 0)
#define EFER_LME  (1ull << 8)
#define EFER_LMA  (1ull << 10)
#define EFER_NXE  (1ull << 11)
#define EFER_SVME (1ull << 12)

#define MSR_EFER   0xC0000080u
#define MSR_STAR   0xC0000081u
#define MSR_LSTAR  0xC0000082u
#define MSR_FMASK  0xC0000084u
#define MSR_FS_BASE 0xC0000100u
#define MSR_GS_BASE 0xC0000101u
#define MSR_KERNEL_GS_BASE 0xC0000102u
#define MSR_APIC_BASE 0x1Bu
#define MSR_TSC      0x10u
#define MSR_PAT      0x277u

static inline u64 read_msr(u32 msr)
{
    u32 lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((u64)hi << 32) | lo;
}

static inline void write_msr(u32 msr, u64 value)
{
    __asm__ volatile("wrmsr"
                     :
                     : "c"(msr), "a"((u32)value), "d"((u32)(value >> 32))
                     : "memory");
}

/* Program PAT entry 4 as write-combining so framebuffer VRAM can be mapped
 * WC on 2 MiB pages without forcing every pixel write uncached. */
static inline void cpu_pat_enable_wc(void)
{
    u64 pat = read_msr(MSR_PAT);

    pat = (pat & ~(0xffull << 32)) | (0x01ull << 32);
    write_msr(MSR_PAT, pat);
}

static inline u64 read_tsc(void)
{
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((u64)hi << 32) | lo;
}

static inline void cpuid_leaf(u32 leaf, u32 *a, u32 *b, u32 *c, u32 *d)
{
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(0));
}

static inline void cpu_relax(void)
{
    __asm__ volatile("pause" ::: "memory");
}

static inline void halt(void)
{
    __asm__ volatile("hlt" ::: "memory");
}

static inline void cli(void)
{
    __asm__ volatile("cli" ::: "memory");
}

static inline void sti(void)
{
    __asm__ volatile("sti" ::: "memory");
}

static inline bool irqs_enabled(void)
{
    u64 f;

    __asm__ volatile("pushfq; pop %0" : "=r"(f));
    return (f & 0x200ull) != 0;
}

static inline u64 irq_save(void)
{
    u64 flags;

    __asm__ volatile("pushfq; pop %0" : "=r"(flags) : : "memory");
    if (irqsoff_active && (flags & 0x200ull))
        irqsoff_begin();
    __asm__ volatile("cli" ::: "memory");
    return flags;
}

static inline void irq_restore(u64 flags)
{
    __asm__ volatile("push %0; popfq" : : "r"(flags) : "memory", "cc");
    if (irqsoff_active && (flags & 0x200ull))
        irqsoff_end();
}

static inline void invlpg(u64 addr)
{
    __asm__ volatile("invlpg (%0)" : : "r"(addr) : "memory");
}

static inline void wbinvd(void)
{
    __asm__ volatile("wbinvd" ::: "memory");
}

static inline void lgdt(void *desc)
{
    __asm__ volatile("lgdt (%0)" : : "r"(desc) : "memory");
}

static inline void lidt(void *desc)
{
    __asm__ volatile("lidt (%0)" : : "r"(desc) : "memory");
}

static inline u16 read_cs(void)
{
    u16 v;
    __asm__ volatile("mov %%cs, %0" : "=r"(v));
    return v;
}

static inline u16 read_ds(void)
{
    u16 v;
    __asm__ volatile("mov %%ds, %0" : "=r"(v));
    return v;
}

static inline u16 read_ss(void)
{
    u16 v;
    __asm__ volatile("mov %%ss, %0" : "=r"(v));
    return v;
}

static inline void load_ds(u16 v)
{
    __asm__ volatile("mov %0, %%ds" : : "r"(v));
}

static inline void load_es(u16 v)
{
    __asm__ volatile("mov %0, %%es" : : "r"(v));
}

static inline void load_ss(u16 v)
{
    __asm__ volatile("mov %0, %%ss" : : "r"(v));
}

static inline void load_fs(u16 v)
{
    __asm__ volatile("mov %0, %%fs" : : "r"(v));
}

static inline void load_gs(u16 v)
{
    __asm__ volatile("mov %0, %%gs" : : "r"(v));
}

static inline u32 read_apic_id(void)
{
    u32 a, b, c, d;
    cpuid_leaf(1, &a, &b, &c, &d);
    return b >> 24;
}

static inline void swapgs(void)
{
    __asm__ volatile("swapgs" ::: "memory");
}

static inline void ltr(u16 sel)
{
    __asm__ volatile("ltr %0" : : "r"(sel));
}

#endif
