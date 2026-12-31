#ifndef ASM_GDT_H
#define ASM_GDT_H

#include <freax/types.h>
#include <freax/compiler.h>

#define GDT_KERNEL_CODE  0x08
#define GDT_KERNEL_DATA  0x10
#define GDT_USER_DATA32  0x18
#define GDT_USER_CODE64  0x20
#define GDT_USER_DATA64  0x28
#define GDT_TSS          0x30

#define KERNEL_CS GDT_KERNEL_CODE
#define KERNEL_DS GDT_KERNEL_DATA

struct tss64 {
    u32 reserved0;
    u64 rsp0;
    u64 rsp1;
    u64 rsp2;
    u64 reserved1;
    u64 ist[7];
    u64 reserved2;
    u16 reserved3;
    u16 iomap_base;
} __packed;

struct desc_ptr {
    u16 limit;
    u64 base;
} __packed;

void gdt_init(void);
void gdt_init_cpu(u32 cpu);
void gdt_get_desc(struct desc_ptr *out);
void gdt_set_kernel_stack(u64 rsp0);
struct tss64 *gdt_tss(void);

#endif
