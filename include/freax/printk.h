#ifndef FREAX_PRINTK_H
#define FREAX_PRINTK_H

#include <freax/types.h>
#include <freax/compiler.h>
#include <freax/list.h>
#include <freax/spinlock.h>

#define LOGLEVEL_EMERG   0
#define LOGLEVEL_ALERT   1
#define LOGLEVEL_CRIT    2
#define LOGLEVEL_ERR     3
#define LOGLEVEL_WARN    4
#define LOGLEVEL_NOTICE  5
#define LOGLEVEL_INFO    6
#define LOGLEVEL_DEBUG   7

#define KERN_EMERG  "<0>"
#define KERN_ALERT  "<1>"
#define KERN_CRIT   "<2>"
#define KERN_ERR    "<3>"
#define KERN_WARN   "<4>"
#define KERN_NOTICE "<5>"
#define KERN_INFO   "<6>"
#define KERN_DEBUG  "<7>"

struct console {
    struct list_head node;
    struct spinlock lock;
    const char *name;
    void (*write)(struct console *con, const char *buf, usize len);
    void (*clear)(struct console *con);
    int level;
    bool enabled;
};

void console_register(struct console *con);
void console_unregister(struct console *con);
void printk_set_level(int level);
int printk_get_level(void);

int printk(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void console_kmsg_bump(void);
u64 console_kmsg_generation(void);
int pr_cont(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#define pr_emerg(fmt, ...)  printk(KERN_EMERG fmt, ##__VA_ARGS__)
#define pr_alert(fmt, ...)  printk(KERN_ALERT fmt, ##__VA_ARGS__)
#define pr_crit(fmt, ...)   printk(KERN_CRIT fmt, ##__VA_ARGS__)
#define pr_err(fmt, ...)    printk(KERN_ERR fmt, ##__VA_ARGS__)
#define pr_warn(fmt, ...)   printk(KERN_WARN fmt, ##__VA_ARGS__)
#define pr_notice(fmt, ...) printk(KERN_NOTICE fmt, ##__VA_ARGS__)
#define pr_info(fmt, ...)   printk(KERN_INFO fmt, ##__VA_ARGS__)
#define pr_debug(fmt, ...)  printk(KERN_DEBUG fmt, ##__VA_ARGS__)

usize printk_ring_read(char *dst, usize len);
usize printk_ring_peek(char *dst, usize len);
u64 printk_dropped_bytes(void);
u64 printk_dropped_console(void);
u64 printk_max_irqoff_ns(void);
void printk_set_panic(void);

#endif
