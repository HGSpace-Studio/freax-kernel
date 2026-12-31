#include <freax/types.h>
#include <freax/string.h>
#include <asm/io.h>
#include <asm/serial.h>
#include <asm/idt.h>
#include <freax/sched.h>
#include <freax/tty.h>
#include <freax/printk.h>
#include <freax/panic.h>
#include <freax/spinlock.h>

#define COM1 0x3F8
#define UART_LSR 5
#define UART_LSR_THRE 0x20
#define UART_LSR_DR 0x01

static bool serial_present;
static struct spinlock serial_tx_lock = { .name = "serial-tx" };
static struct spinlock serial_rx_lock = { .name = "serial-rx" };
static char rx_buf[16384];
static u32 rx_head;
static u32 rx_tail;
static struct serial_stats stats;
#define SERIAL_FCR 0xC7

static void serial_irq(struct pt_regs *regs, void *data)
{
    bool got = false;
    u32 lsr;
    u64 flags;

    (void)regs;
    (void)data;
    flags = spin_lock_irqsave(&serial_rx_lock);
    stats.irq++;
    lsr = inb(COM1 + UART_LSR);
    stats.lsr = lsr;
    if (lsr & 0x02)
        stats.overrun++;
    if (lsr & 0x08)
        stats.frame++;
    if (lsr & 0x04)
        stats.parity++;
    while (lsr & UART_LSR_DR) {
        char c = (char)inb(COM1);
        u32 next = (rx_head + 1) % sizeof(rx_buf);

        got = true;
        stats.bytes++;
        if (next != rx_tail) {
            rx_buf[rx_head] = c;
            rx_head = next;
        } else {
            stats.ring_drop++;
        }
        lsr = inb(COM1 + UART_LSR);
    }
    stats.lsr = lsr;
    if (lsr & 0x02)
        stats.overrun++;
    stats.iir = inb(COM1 + 2);
    spin_unlock_irqrestore(&serial_rx_lock, flags);
    if (got)
        console_input_wake();
}
void serial_irq_enable(void)
{
    if (!serial_present)
        return;
    irq_request(IRQ_COM1, serial_irq, NULL, "serial");
    outb(COM1 + 1, 0x01);
}

static bool uart_probe(void)
{
    outb(COM1 + 7, 0xAE);
    if (inb(COM1 + 7) != 0xAE)
        return false;
    outb(COM1 + 7, 0x5A);
    return inb(COM1 + 7) == 0x5A;
}

void serial_early_init(void)
{
    if (!uart_probe()) {
        serial_present = false;
        return;
    }
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x01);
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);
    outb(COM1 + 2, SERIAL_FCR);
    outb(COM1 + 4, 0x0B);
    serial_present = true;
}

/* 契约（硬件时序）：写入 THR 前必须等待 LSR.THRE=1，否则字节被丢弃；
 * 自旋上限 100000 次，超时直接返回，避免无串口时启动卡死。
 * 初始化顺序固定为：关中断 -> 设 DLAB -> 波特率低/高 -> 8N1 -> FIFO -> MODEM。
 */
void serial_write_byte(char c)
{
    int spin = 100000;

    if (!serial_present)
        return;
    while ((inb(COM1 + UART_LSR) & UART_LSR_THRE) == 0) {
        if (--spin == 0)
            return;
    }
    outb(COM1, (u8)c);
}

static void serial_write_raw(const char *buf, usize len)
{
    for (usize i = 0; i < len; i++) {
        if (buf[i] == '\n')
            serial_write_byte('\r');
        serial_write_byte(buf[i]);
    }
}

void serial_write(const char *buf, usize len)
{
    u64 flags;

    if (!serial_present)
        return;
    flags = spin_lock_irqsave(&serial_tx_lock);
    serial_write_raw(buf, len);
    spin_unlock_irqrestore(&serial_tx_lock, flags);
}

void serial_write_try(const char *buf, usize len)
{
    serial_write(buf, len);
}

void serial_puts(const char *s)
{
    serial_write(s, strlen(s));
}

void serial_put_hex(u64 value)
{
    static const char digits[] = "0123456789abcdef";
    char buf[19];
    int i = 18;

    buf[18] = 0;
    if (value == 0) {
        serial_puts("0x0");
        return;
    }
    while (value && i > 0) {
        buf[--i] = digits[value & 0xF];
        value >>= 4;
    }
    serial_puts("0x");
    serial_puts(&buf[i]);
}

void serial_drain(void)
{
    u64 flags;

    if (!serial_present)
        return;
    flags = spin_lock_irqsave(&serial_rx_lock);
    while (inb(COM1 + UART_LSR) & UART_LSR_DR) {
        char c = (char)inb(COM1);
        u32 next = (rx_head + 1) % sizeof(rx_buf);

        if (next != rx_tail) {
            rx_buf[rx_head] = c;
            rx_head = next;
            stats.bytes++;
        } else {
            stats.ring_drop++;
        }
    }
    spin_unlock_irqrestore(&serial_rx_lock, flags);
}

int serial_peek(void)
{
    u64 flags;
    int ret = -1;

    serial_drain();
    flags = spin_lock_irqsave(&serial_rx_lock);
    if (rx_head != rx_tail)
        ret = (int)(unsigned char)rx_buf[rx_tail];
    spin_unlock_irqrestore(&serial_rx_lock, flags);
    return ret;
}

bool serial_has_data(void)
{
    bool ret = false;
    u64 flags;

    if (!serial_present)
        return false;
    flags = spin_lock_irqsave(&serial_rx_lock);
    if (rx_head != rx_tail)
        ret = true;
    spin_unlock_irqrestore(&serial_rx_lock, flags);
    if (ret)
        return true;
    return (inb(COM1 + UART_LSR) & UART_LSR_DR) != 0;
}

int serial_read_byte(void)
{
    u64 flags;
    int ret = -1;

    if (!serial_present)
        return -1;
    flags = spin_lock_irqsave(&serial_rx_lock);
    if (rx_head != rx_tail) {
        char c = rx_buf[rx_tail];

        rx_tail = (rx_tail + 1) % sizeof(rx_buf);
        ret = (int)(u8)c;
    } else if ((inb(COM1 + UART_LSR) & UART_LSR_DR) != 0) {
        stats.bytes++;
        ret = inb(COM1);
    }
    spin_unlock_irqrestore(&serial_rx_lock, flags);
    return ret;
}

int serial_getchar_blocking(void)
{
    for (;;) {
        int c = serial_read_byte();

        if (c >= 0)
            return c;
        if (sched_current() == NULL)
            panic("serial: no current task");
        sched_sleep_ms(1);
    }
}


bool serial_is_present(void)
{
    return serial_present;
}

void serial_get_stats(struct serial_stats *st)
{
    if (!st)
        return;
    *st = stats;
    st->fcr = SERIAL_FCR;
    st->present = serial_present ? 1 : 0;
    st->ring_used = (rx_head + sizeof(rx_buf) - rx_tail) % sizeof(rx_buf);
}
