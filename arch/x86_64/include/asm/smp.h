#ifndef ASM_SMP_H
#define ASM_SMP_H

#include <freax/types.h>

extern void (*smp_ap_hook)(u32 cpu);

void smp_boot(void);
u32 smp_cpus_online(void);
u64 smp_tlb_confirmed_count(void);
void smp_tlb_get_stats(u64 *retries, u64 *slow, u64 *timeouts);
void smp_tlb_flush(u64 va, u64 pa, u32 pages);
void smp_tlb_flush_user(u64 pml4, u64 va, u32 pages);
void smp_tlb_poll(void);
void smp_tlb_flush_mm(u64 pml4);
void smp_tlb_ipi(void);
void smp_note_tick(u64 rip);
u64 smp_tick_age_us(u32 cpu);
u64 smp_dbg_rip(u32 cpu);
void smp_nmi_dump_cpu(u32 cpu);
bool smp_nmi_handle(u32 cpu);

#endif
