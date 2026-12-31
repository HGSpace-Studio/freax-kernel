#ifndef ASM_PERCPU_H
#define ASM_PERCPU_H

#include <freax/types.h>

#define PERCPU_MAX_CPUS 64
#define PERCPU_HEADER_OFFSET 32
#define PERCPU_OFF_SYSCALL_RSP    16
#define PERCPU_OFF_SYSCALL_KSTACK 24

#define DEFINE_PER_CPU(type, name) __section(".percpu") type name
#define DECLARE_PER_CPU(type, name) extern type name

extern char __percpu_start[];
extern char __percpu_end[];

#define PERCPU_OFFSET(var) \
    (PERCPU_HEADER_OFFSET + (u64)(uintptr_t)&(var) - (u64)(uintptr_t)__percpu_start)

bool percpu_ready(void);
void percpu_init(void);
void percpu_cpu_start(u32 cpu);
u32 percpu_cpu_id(void);
u32 percpu_cpu_count(void);
u64 percpu_base(u32 cpu);
u64 percpu_area_size(void);

static inline u64 percpu_this(void)
{
    u64 v;

    __asm__ volatile("movq %%gs:0, %0" : "=r"(v));
    return v;
}

#define this_cpu_ptr(var) \
    ((__typeof__(var) *)(uintptr_t)(percpu_this() + PERCPU_OFFSET(var)))
#define raw_cpu_ptr(var) this_cpu_ptr(var)
#define per_cpu_ptr(var, cpu) \
    ((__typeof__(var) *)(uintptr_t)(percpu_base(cpu) + PERCPU_OFFSET(var)))

#endif
