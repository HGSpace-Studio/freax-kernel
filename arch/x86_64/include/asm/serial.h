#ifndef ASM_SERIAL_H
#define ASM_SERIAL_H

#include <freax/types.h>

void serial_early_init(void);
void serial_write_byte(char c);
void serial_write(const char *buf, usize len);
void serial_write_try(const char *buf, usize len);
void serial_puts(const char *s);
void serial_put_hex(u64 value);
int serial_read_byte(void);
bool serial_has_data(void);
void serial_drain(void);
int serial_peek(void);
int serial_getchar_blocking(void);
void serial_irq_enable(void);
bool serial_is_present(void);

struct serial_stats {
    u64 irq;
    u64 bytes;
    u64 ring_drop;
    u64 overrun;
    u64 frame;
    u64 parity;
    u32 lsr;
    u32 iir;
    u32 fcr;
    u32 ring_used;
    u32 present;
};

void serial_get_stats(struct serial_stats *st);

#endif
