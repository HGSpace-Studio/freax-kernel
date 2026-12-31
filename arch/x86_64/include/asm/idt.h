#ifndef ASM_IDT_H
#define ASM_IDT_H

#include <freax/types.h>
#include <freax/compiler.h>
#include <asm/gdt.h>

#define IDT_ENTRIES 256

#define IRQ_BASE 32
#define IRQ_TIMER 0
#define IRQ_KEYBOARD 1
#define IRQ_COM1 4
#define IRQ_COM2 3
#define IRQ_ATA_PRIMARY 14
#define IRQ_ATA_SECONDARY 15

struct idt_gate {
    u16 offset_low;
    u16 selector;
    u8 ist;
    u8 type_attr;
    u16 offset_mid;
    u32 offset_high;
    u32 zero;
} __packed;

/* 契约：字段顺序必须与 isr.S 的压栈顺序一致，且 rsp/cs/rflags/ss 仅在特权级
 * 变化（用户态 -> 内核态）时由 CPU 压入；内核态异常时这两个字段为无效值。
 */
struct pt_regs {
    u64 r15;
    u64 r14;
    u64 r13;
    u64 r12;
    u64 r11;
    u64 r10;
    u64 r9;
    u64 r8;
    u64 rbp;
    u64 rdi;
    u64 rsi;
    u64 rdx;
    u64 rcx;
    u64 rbx;
    u64 rax;
    u64 vector;
    u64 error;
    u64 rip;
    u64 cs;
    u64 rflags;
    u64 rsp;
    u64 ss;
};

typedef void (*irq_handler_t)(struct pt_regs *regs, void *data);

void idt_init(void);
void idt_get_desc(struct desc_ptr *out);
void idt_set_gate(u32 vector, u64 handler, u8 ist, u8 dpl);
int irq_request(u32 irq, irq_handler_t handler, void *data, const char *name);
int irq_request_local(u32 vector, irq_handler_t handler, void *data, const char *name);
void irq_free(u32 irq);
void irq_enable(u32 irq);
void irq_disable(u32 irq);
void irq_dispatch(struct pt_regs *regs);
void irq_eoi(u32 irq);
u64 irq_count(u32 irq);
u64 irq_count_local(u32 vector);
void idt_set_apic_mode(bool on);

#endif
