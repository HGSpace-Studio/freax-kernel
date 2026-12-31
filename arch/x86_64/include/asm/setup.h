#ifndef ASM_SETUP_H
#define ASM_SETUP_H

#include <freax/types.h>

void arch_early_init(void);
void arch_cpu_init(void);
void arch_init_interrupts(void);
u32 arch_cpu_count(void);
u64 arch_phys_memory_limit(void);
const char *arch_cpu_vendor(void);
const char *arch_cpu_model(void);
bool arch_cpu_has(u32 feature_bit);
bool arch_cpu_has_nx(void);
bool arch_cpu_has_smep(void);
bool arch_cpu_has_smap(void);
void arch_cpu_enable_smep(void);
void arch_cpu_enable_fpu(void);
bool arch_cpu_smep_enabled(void);
bool arch_cpu_smap_enabled(void);
void arch_halt(void) __attribute__((noreturn));
void arch_idle(void);

#define CPUID_FEATURE_APIC   (1u << 9)
#define CPUID_FEATURE_MSR    (1u << 5)
#define CPUID_FEATURE_TSC    (1u << 4)
#define CPUID_FEATURE_PAE    (1u << 6)
#define CPUID_FEATURE_PGE    (1u << 13)
#define CPUID_FEATURE_NX     (1u << 20)
#define CPUID_FEATURE_SMEP   (1u << 7)
#define CPUID_FEATURE_SMAP   (1u << 20)
#define CPUID_FEATURE_SSE    (1u << 25)
#define CPUID_FEATURE_SSE2   (1u << 26)
#define CPUID_FEATURE_XSAVE  (1u << 26)

#endif
