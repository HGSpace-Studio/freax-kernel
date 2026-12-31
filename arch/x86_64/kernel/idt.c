#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/compiler.h>
#include <asm/idt.h>
#include <asm/gdt.h>
#include <asm/cpu.h>
#include <asm/io.h>
#include <asm/apic.h>
#include <asm/smp.h>

#define PIC1_CMD  0x20
#define PIC1_DATA 0x21
#define PIC2_CMD  0xA0
#define PIC2_DATA 0xA1
#define PIC_EOI   0x20

#define MAX_IRQ 16
#define LOCAL_VECTOR_BASE  APIC_TIMER_VECTOR
#define LOCAL_VECTOR_COUNT 8

struct irq_desc {
    irq_handler_t handler;
    void *data;
    const char *name;
    u64 count;
};

static struct idt_gate idt[IDT_ENTRIES] __aligned(16);
static struct desc_ptr idtr;
static struct irq_desc irq_table[MAX_IRQ];
static struct irq_desc local_table[LOCAL_VECTOR_COUNT];
static bool apic_mode;

extern u64 isr_table[];
extern void isr255(void);
extern void isr65(void);

void idt_get_desc(struct desc_ptr *out)
{
    *out = idtr;
}

void idt_set_gate(u32 vector, u64 handler, u8 ist, u8 dpl)
{
    idt[vector].offset_low = (u16)(handler & 0xFFFF);
    idt[vector].selector = KERNEL_CS;
    idt[vector].ist = ist & 0x7;
    idt[vector].type_attr = (u8)(0x8E | ((dpl & 3) << 5));
    idt[vector].offset_mid = (u16)((handler >> 16) & 0xFFFF);
    idt[vector].offset_high = (u32)(handler >> 32);
    idt[vector].zero = 0;
}

/* 契约（硬件时序）：8259A 初始化必须按 ICW1 -> ICW2/ICW2 -> ICW3/ICW3 -> ICW4
 * 的顺序写入，两片之间用 io_delay 分隔；重映射后先全部屏蔽，由 irq_enable 逐条放行，
 * 避免初始化期间出现未注册向量的中断。
 */
static void pic_remap(void)
{
    outb(PIC1_CMD, 0x11);
    outb(PIC2_CMD, 0x11);
    outb(PIC1_DATA, IRQ_BASE);
    outb(PIC2_DATA, IRQ_BASE + 8);
    outb(PIC1_DATA, 0x04);
    outb(PIC2_DATA, 0x02);
    outb(PIC1_DATA, 0x01);
    outb(PIC2_DATA, 0x01);
    outb(PIC1_DATA, 0xFF);
    outb(PIC2_DATA, 0xFF);
}

void idt_init(void)
{
    memset(idt, 0, sizeof(idt));
    for (u32 i = 0; i < 48; i++)
        idt_set_gate(i, isr_table[i], 0, 0);
    idt_set_gate(255, (u64)(uintptr_t)isr255, 0, 0);
    idt_set_gate(APIC_TLB_VECTOR, (u64)(uintptr_t)isr65, 0, 0);
    idtr.limit = sizeof(idt) - 1;
    idtr.base = (u64)(uintptr_t)idt;
    pic_remap();
    lidt(&idtr);
}

int irq_request(u32 irq, irq_handler_t handler, void *data, const char *name)
{
    if (irq >= MAX_IRQ)
        return -1;
    if (irq_table[irq].handler)
        return -2;
    irq_table[irq].handler = handler;
    irq_table[irq].data = data;
    irq_table[irq].name = name;
    irq_enable(irq);
    return 0;
}

void irq_free(u32 irq)
{
    if (irq >= MAX_IRQ)
        return;
    irq_disable(irq);
    irq_table[irq].handler = NULL;
    irq_table[irq].data = NULL;
    irq_table[irq].name = NULL;
}

void irq_enable(u32 irq)
{
    u16 port;
    u8 mask;

    if (irq >= MAX_IRQ)
        return;
    if (apic_mode) {
        apic_irq_enable(irq);
        return;
    }
    port = irq < 8 ? PIC1_DATA : PIC2_DATA;
    mask = inb(port);
    mask &= (u8)~(1u << (irq & 7));
    outb(port, mask);
}

void irq_disable(u32 irq)
{
    u16 port;
    u8 mask;

    if (irq >= MAX_IRQ)
        return;
    if (apic_mode) {
        apic_irq_disable(irq);
        return;
    }
    port = irq < 8 ? PIC1_DATA : PIC2_DATA;
    mask = inb(port);
    mask |= (u8)(1u << (irq & 7));
    outb(port, mask);
}

void irq_eoi(u32 irq)
{
    if (apic_mode) {
        apic_eoi();
        return;
    }
    if (irq >= 8)
        outb(PIC2_CMD, PIC_EOI);
    outb(PIC1_CMD, PIC_EOI);
}

void idt_set_apic_mode(bool on)
{
    apic_mode = on;
}

int irq_request_local(u32 vector, irq_handler_t handler, void *data, const char *name)
{
    if (vector < LOCAL_VECTOR_BASE || vector >= LOCAL_VECTOR_BASE + LOCAL_VECTOR_COUNT)
        return -1;
    u32 idx = vector - LOCAL_VECTOR_BASE;

    if (local_table[idx].handler)
        return -2;
    local_table[idx].handler = handler;
    local_table[idx].data = data;
    local_table[idx].name = name;
    return 0;
}

u64 irq_count_local(u32 vector)
{
    if (vector < LOCAL_VECTOR_BASE || vector >= LOCAL_VECTOR_BASE + LOCAL_VECTOR_COUNT)
        return 0;
    return local_table[vector - LOCAL_VECTOR_BASE].count;
}

u64 irq_count(u32 irq)
{
    if (irq >= MAX_IRQ)
        return 0;
    return irq_table[irq].count;
}

extern void exception_dispatch(struct pt_regs *regs);
extern void irq_timer_tick(struct pt_regs *regs);
extern void panic(const char *fmt, ...) __attribute__((noreturn));

void irq_dispatch(struct pt_regs *regs)
{
    u64 vec = regs->vector;

    if (vec < 32) {
        exception_dispatch(regs);
        return;
    }
    if (vec >= IRQ_BASE && vec < IRQ_BASE + MAX_IRQ) {
        u32 irq = (u32)(vec - IRQ_BASE);

        if (!apic_mode && irq == 7 && (inb(PIC1_CMD) & 0x80) == 0)
            return;
        irq_table[irq].count++;
        if (irq_table[irq].handler)
            irq_table[irq].handler(regs, irq_table[irq].data);
        irq_eoi(irq);
        return;
    }
    if (vec == APIC_TLB_VECTOR) {
        smp_tlb_ipi();
        apic_eoi();
        return;
    }
    if (vec >= LOCAL_VECTOR_BASE && vec < LOCAL_VECTOR_BASE + LOCAL_VECTOR_COUNT) {
        u32 idx = (u32)(vec - LOCAL_VECTOR_BASE);

        local_table[idx].count++;
        if (local_table[idx].handler)
            local_table[idx].handler(regs, local_table[idx].data);
        apic_eoi();
        return;
    }
    if (vec == 255)
        return;
    panic("unexpected interrupt vector %u", (u32)vec);
}
