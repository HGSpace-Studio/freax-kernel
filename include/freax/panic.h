#ifndef FREAX_PANIC_H
#define FREAX_PANIC_H

#include <freax/types.h>
#include <asm/idt.h>

void panic(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
void panic_regs(struct pt_regs *regs, const char *fmt, ...)
    __attribute__((noreturn, format(printf, 2, 3)));
void panic_display(const char *code, const char *reason, const char *detail,
                   struct pt_regs *regs);
void panic_regs_code(const char *code, struct pt_regs *regs, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
u64 panic_get_count(void);

#define BUG_ON(cond)                                                       \
    do {                                                                   \
        if (unlikely(cond))                                                \
            panic("BUG at %s:%d: %s", __FILE__, __LINE__, #cond);          \
    } while (0)

#endif
