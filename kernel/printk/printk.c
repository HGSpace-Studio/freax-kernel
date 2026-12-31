#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/compiler.h>
#include <freax/list.h>
#include <freax/time.h>
#include <freax/spinlock.h>
#include <freax/sched.h>
#include <asm/cpu.h>

#define PRINTK_BUF_SIZE   1024
#define RING_SIZE         CONFIG_PRINTK_RING_SIZE
#define MAX_CONSOLES      8

/* 契约（锁）：pr.lock 只保护环形缓冲与控制台链表快照，持锁期间关闭本地中断，
 * 不得在其中调用控制台写；控制台输出在锁外进行，各 console 自带锁并用 trylock
 * 串行化，抢占失败即丢弃该报文并计数（dropped_console），避免 IRQ 重入死锁。
 * panic 路径置 in_panic 后完全绕过锁，只写控制台、不再写环形缓冲。
 */
struct printk_state {
    struct list_head consoles;
    struct spinlock lock;
    int level;
    bool cont;
    u64 total;
    u64 dropped_bytes;
    u64 dropped_console;
    u64 max_irqoff_ns;
    char ring[RING_SIZE];
    usize ring_head;
    usize ring_tail;
};

static volatile int in_panic;

static struct printk_state pr = {
    .consoles = LIST_HEAD_INIT(pr.consoles),
    .lock = SPINLOCK_INITIALIZER("printk"),
    .level = LOGLEVEL_INFO,
};

void printk_set_panic(void)
{
    in_panic = 1;
}

void console_register(struct console *con)
{
    u64 flags = spin_lock_irqsave(&pr.lock);

    con->enabled = true;
    spin_init(&con->lock, con->name);
    list_add_tail(&con->node, &pr.consoles);
    spin_unlock_irqrestore(&pr.lock, flags);
}

void console_unregister(struct console *con)
{
    u64 flags = spin_lock_irqsave(&pr.lock);

    con->enabled = false;
    list_del_init(&con->node);
    spin_unlock_irqrestore(&pr.lock, flags);
}

void printk_set_level(int level)
{
    if (level < 0)
        level = 0;
    if (level > 7)
        level = 7;
    pr.level = level;
}

int printk_get_level(void)
{
    return pr.level;
}

static void ring_push(const char *buf, usize len)
{
    for (usize i = 0; i < len; i++) {
        usize next = (pr.ring_head + 1) % RING_SIZE;

        if (next == pr.ring_tail) {
            pr.ring_tail = (pr.ring_tail + 1) % RING_SIZE;
            pr.dropped_bytes++;
        }
        pr.ring[pr.ring_head] = buf[i];
        pr.ring_head = next;
    }
}

usize printk_ring_read(char *dst, usize len)
{
    usize n = 0;
    u64 flags = spin_lock_irqsave(&pr.lock);

    while (pr.ring_tail != pr.ring_head && n < len) {
        dst[n++] = pr.ring[pr.ring_tail];
        pr.ring_tail = (pr.ring_tail + 1) % RING_SIZE;
    }
    spin_unlock_irqrestore(&pr.lock, flags);
    return n;
}

usize printk_ring_peek(char *dst, usize len)
{
    usize n = 0;
    u32 tail;
    u64 flags = spin_lock_irqsave(&pr.lock);

    tail = pr.ring_tail;
    while (tail != pr.ring_head && n < len) {
        dst[n++] = pr.ring[tail];
        tail = (tail + 1) % RING_SIZE;
    }
    spin_unlock_irqrestore(&pr.lock, flags);
    return n;
}

u64 printk_dropped_bytes(void)
{
    return pr.dropped_bytes;
}

u64 printk_dropped_console(void)
{
    return pr.dropped_console;
}

u64 printk_max_irqoff_ns(void)
{
    return pr.max_irqoff_ns;
}

static usize snapshot_consoles(struct console **out, int level)
{
    usize n = 0;
    struct console *con;

    list_for_each_entry(con, &pr.consoles, node) {
        if (con->enabled && level <= con->level && n < MAX_CONSOLES)
            out[n++] = con;
    }
    return n;
}

static void console_emit(struct console *con, const char *buf, usize len)
{
    if (in_panic) {
        con->write(con, buf, len);
        return;
    }
    preempt_disable();
    if (!spin_trylock(&con->lock)) {
        pr.dropped_console++;
        preempt_enable();
        return;
    }
    con->write(con, buf, len);
    spin_unlock(&con->lock);
    preempt_enable();
}

static usize fmt_prefix(char *buf, int level, bool cont)
{
    if (cont || in_panic)
        return 0;
    usize n = 0;
    u64 ms = time_uptime_ms();

    buf[n++] = '<';
    buf[n++] = (char)('0' + level);
    buf[n++] = '>';
    buf[n++] = '[';
    buf[n++] = (char)('0' + (ms / 100000) % 10);
    buf[n++] = (char)('0' + (ms / 10000) % 10);
    buf[n++] = (char)('0' + (ms / 1000) % 10);
    buf[n++] = '.';
    buf[n++] = (char)('0' + (ms / 100) % 10);
    buf[n++] = (char)('0' + (ms / 10) % 10);
    buf[n++] = (char)('0' + ms % 10);
    buf[n++] = ']';
    buf[n++] = ' ';
    return n;
}

static u64 console_kmsg_gen;

void console_kmsg_bump(void)
{
    console_kmsg_gen++;
}

u64 console_kmsg_generation(void)
{
    return console_kmsg_gen;
}

static void printk_emit(const char *buf, usize len, int level)
{
    struct console *targets[MAX_CONSOLES];
    usize count;
    u64 t0 = 0;
    u64 t1;
    u64 flags;

    if (in_panic) {
        struct console *con;

        list_for_each_entry(con, &pr.consoles, node) {
            if (con->enabled && level <= con->level)
                console_emit(con, buf, len);
        }
        return;
    }

    t0 = read_tsc();
    flags = spin_lock_irqsave(&pr.lock);
    ring_push(buf, len);
    pr.total += len;
    count = level <= pr.level ? snapshot_consoles(targets, level) : 0;
    spin_unlock_irqrestore(&pr.lock, flags);
    t1 = read_tsc();

    u64 hz = time_tsc_hz();

    if (hz >= 1000000ull) {
        u64 ns = (t1 - t0) / (hz / 1000000ull);

        if (ns > pr.max_irqoff_ns)
            pr.max_irqoff_ns = ns;
    }
    for (usize i = 0; i < count; i++)
        console_emit(targets[i], buf, len);
    if (count)
        console_kmsg_bump();
}

int printk(const char *fmt, ...)
{
    char buf[PRINTK_BUF_SIZE];
    __builtin_va_list ap;
    int level = pr.level;
    const char *f = fmt;
    usize pos;
    int n;

    if (f[0] == '<' && f[1] >= '0' && f[1] <= '7' && f[2] == '>') {
        level = f[1] - '0';
        f += 3;
    }

    __builtin_va_start(ap, fmt);
    pos = fmt_prefix(buf, level, false);
    n = vsnprintf(buf + pos, sizeof(buf) - pos - 1, f, ap);
    __builtin_va_end(ap);
    if (n < 0)
        n = 0;
    usize len = pos + (usize)n;
    if (len >= sizeof(buf))
        len = sizeof(buf) - 1;
    if (level == LOGLEVEL_DEBUG && pr.level < LOGLEVEL_DEBUG)
        return n;
    printk_emit(buf, len, level);
    return n;
}

int pr_cont(const char *fmt, ...)
{
    char buf[PRINTK_BUF_SIZE];
    __builtin_va_list ap;
    int n;

    __builtin_va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    __builtin_va_end(ap);
    if (n < 0)
        n = 0;
    usize len = (usize)n;
    if (len >= sizeof(buf))
        len = sizeof(buf) - 1;
    printk_emit(buf, len, pr.level);
    return n;
}