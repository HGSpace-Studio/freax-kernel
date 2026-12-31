#include <freax/types.h>
#include <freax/printk.h>
#include <freax/string.h>
#include <freax/compiler.h>
#include <freax/sched.h>
#include <freax/signal.h>
#include <freax/version.h>
#include <freax/printk.h>
#include <asm/idt.h>
#include <asm/cpu.h>
#include <asm/console.h>
#include <asm/gdt.h>
#include <asm/smp.h>
#include <asm/io.h>
#include <freax/time.h>
extern bool acpi_reset(void);
#include <asm/percpu.h>

extern char _text_start[];
extern char _kernel_end[];
extern char boot_stack[];
extern char boot_stack_top[];

static const char *exception_names[32] = {
    "divide error", "debug", "non-maskable interrupt", "breakpoint",
    "overflow", "bound range exceeded", "invalid opcode", "device not available",
    "double fault", "coprocessor segment overrun", "invalid TSS",
    "segment not present", "stack-segment fault", "general protection fault",
    "page fault", "reserved", "x87 floating point", "alignment check",
    "machine check", "SIMD floating point", "virtualization", "control protection",
    "reserved", "reserved", "reserved", "reserved", "reserved", "reserved",
    "hypervisor injection", "VMM communication", "security", "reserved"
};

static u64 panic_count;

__attribute__((noreturn)) static void halt_forever(void)
{
    for (;;) {
        cli();
        halt();
    }
}

static void print_regs(struct pt_regs *r)
{
    pr_emerg("  RAX=%016lx RBX=%016lx RCX=%016lx RDX=%016lx\n", r->rax, r->rbx,
             r->rcx, r->rdx);
    pr_emerg("  RSI=%016lx RDI=%016lx RBP=%016lx RSP=%016lx\n", r->rsi, r->rdi,
             r->rbp, r->rsp);
    pr_emerg("  R8 =%016lx R9 =%016lx R10=%016lx R11=%016lx\n", r->r8, r->r9,
             r->r10, r->r11);
    pr_emerg("  R12=%016lx R13=%016lx R14=%016lx R15=%016lx\n", r->r12, r->r13,
             r->r14, r->r15);
    pr_emerg("  RIP=%016lx CS=%04lx RFLAGS=%016lx SS=%04lx\n", r->rip, r->cs,
             r->rflags, r->ss);
}

static void unwind(struct pt_regs *regs)
{
    u64 rbp = regs->rbp;
    u64 rip = regs->rip;
    int depth = 0;

    pr_emerg("Call trace:\n");
    pr_emerg("  [<%016lx>] %s+0x0\n", rip, "<exception>");
    while (rbp && depth < 16) {
        u64 *frame = (u64 *)rbp;

        if (rbp < 0xFFFFFFFF80000000ull || rbp >= 0xFFFFFFFFC0000000ull)
            break;
        u64 next_rip = frame[1];
        u64 next_rbp = frame[0];

        if (!next_rip)
            break;
        pr_emerg("  [<%016lx>]\n", next_rip);
        if (next_rbp <= rbp)
            break;
        rbp = next_rbp;
        depth++;
    }
}

static void dump_raw_stack(struct pt_regs *r)
{
    const u64 *sp;

    if (!r || r->cs != 0x08)
        return;
    if (r->rsp < 0xFFFF800000000000ull || r->rsp >= 0xFFFFFFFFC0000000ull)
        return;
    if (r->rsp & 7)
        return;
    sp = (const u64 *)r->rsp;
    pr_emerg("Stack dump:\n");
    for (int i = 0; i < 16; i++)
        pr_emerg("  rsp+%02x: %016lx\n", i * 8, sp[i]);
}

void panic_display(const char *code, const char *reason, const char *detail,
                   struct pt_regs *regs)
{
    char info[1024];
    char codebuf[80];
    const char *raw = (code && code[0]) ? code : "FX-PANIC-9999";

    cli();
    printk_set_panic();
    console_set_colors(0x00F3EEE4, 0x00101418);
    if (!console_brand_banner()) {
        pr_emerg("  FFFFFFF   FFFFFFF  #   #\n");
        pr_emerg("  FF        FF        # #\n");
        pr_emerg("  FFFFF     FFFFFFF    #     F R E A X\n");
        pr_emerg("  FF        FF        # #\n");
        pr_emerg("  FF        FF       #   #   FREE / FREAK / X\n");
    }
    if (strncmp(raw, "kernel ", 7) == 0)
        snprintf(codebuf, sizeof(codebuf), "%s", raw);
    else
        snprintf(codebuf, sizeof(codebuf), "kernel %s", raw);
    console_set_colors(0x00FF6B6B, 0x00101418);
    pr_emerg("\n  Your system has encountered a problem :(\n");
    pr_emerg("  %s\n", codebuf);
    pr_emerg("  Freax kernel panic\n");
    pr_emerg("=========================================================\n");
    pr_emerg("  Reason : %s\n", reason);
    if (detail && detail[0])
        pr_emerg("  Detail : %s\n", detail);
    pr_emerg("  Version: %s (%s)\n", FREAX_VERSION_STRING, FREAX_VERSION_TAG);
    pr_emerg("  Author : %s\n", FREAX_AUTHOR);
    if (regs) {
        print_regs(regs);
        unwind(regs);
        dump_raw_stack(regs);
    }
    pr_emerg("=========================================================\n");
    snprintf(info, sizeof(info),
             "build: %s / %s\nauthor: %s",
             FREAX_VERSION_STRING, FREAX_VERSION_TAG, FREAX_AUTHOR);
    if (regs) {
        usize off = strlen(info);

        snprintf(info + off, sizeof(info) - off,
                 "\nRIP: %016lx  RSP: %016lx  CR2: %016lx\n"
                 "RAX: %016lx  RBX: %016lx  RCX: %016lx  RDX: %016lx\n"
                 "task: kernel  vector: %lu  error: %016lx",
                 regs->rip, regs->rsp, read_cr2(), regs->rax, regs->rbx,
                 regs->rcx, regs->rdx, regs->vector, regs->error);
    }
    if (console_have_fb())
        console_stop_page(codebuf, "Kernel stopped", reason, info);
    panic_count++;
    {
        u64 hz = time_tsc_hz();

        if (hz) {
            u64 start = read_tsc();
            struct {
                u16 limit;
                u64 base;
            } __packed zidt = { 0, 0 };

            pr_emerg("  Auto reboot in 15 seconds (kernel recovery)...\n");
            while (read_tsc() - start < hz * 15ull)
                __asm__ volatile("pause");
            pr_emerg("  Auto reboot now.\n");
            acpi_reset();
            outb(0x64, 0xfe);
            for (u32 i = 0; i < 100000; i++)
                __asm__ volatile("pause");
            __asm__ volatile("lidt %0\n\tint $3" : : "m"(zidt));
        }
    }
    pr_emerg("  System halted. Restart the machine to recover.\n");
}

__attribute__((noreturn)) void panic(const char *fmt, ...)
{
    char buf[512];
    __builtin_va_list ap;

    cli();
    __builtin_va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    __builtin_va_end(ap);
    panic_display("FX-PANIC-9999", buf, NULL, NULL);
    halt_forever();
}

__attribute__((noreturn)) void panic_regs(struct pt_regs *regs, const char *fmt, ...)
{
    char buf[512];
    __builtin_va_list ap;

    __builtin_va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    __builtin_va_end(ap);
    panic_display("FX-CPU-2001", buf, NULL, regs);
    halt_forever();
}

__attribute__((noreturn)) void panic_regs_code(const char *code,
                                               struct pt_regs *regs,
                                               const char *fmt, ...)
{
    char buf[512];
    __builtin_va_list ap;

    cli();
    __builtin_va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    __builtin_va_end(ap);
    panic_display(code, buf, NULL, regs);
    halt_forever();
}

u64 panic_get_count(void)
{
    return panic_count;
}

void exception_dispatch(struct pt_regs *regs)
{
    u64 vec = regs->vector;
    const char *name = vec < 32 ? exception_names[vec] : "unknown";

    if (vec == 2) {
        u32 cpu = percpu_ready() ? percpu_cpu_id() : 0;

        if (smp_nmi_handle(cpu)) {
            char buf[512];
            int n = 0;
            int m;

            m = snprintf(buf, sizeof(buf),
                         "NMIDUMP cpu=%u pid=%d rip=%lx rsp=%lx rbp=%lx rflags=%lx cr2=%lx err=%lx\n",
                         cpu, sched_current() ? sched_current()->pid : -1,
                         (unsigned long)regs->rip, (unsigned long)regs->rsp,
                         (unsigned long)regs->rbp, (unsigned long)regs->rflags,
                         (unsigned long)read_cr2(),
                         (unsigned long)regs->error);
            if (m < 0)
                m = 0;
            n = m < (int)sizeof(buf) ? m : (int)sizeof(buf) - 1;
            m = snprintf(buf + n, sizeof(buf) - (usize)n,
                         "NMIREG rax=%lx rbx=%lx rcx=%lx rdx=%lx rsi=%lx rdi=%lx\n",
                         (unsigned long)regs->rax, (unsigned long)regs->rbx,
                         (unsigned long)regs->rcx, (unsigned long)regs->rdx,
                         (unsigned long)regs->rsi, (unsigned long)regs->rdi);
            if (m > 0) {
                n += m;
                if (n > (int)sizeof(buf) - 1)
                    n = (int)sizeof(buf) - 1;
            }
            {
                u64 *bp = (u64 *)(uintptr_t)regs->rbp;

                for (int f = 0; f < 8; f++) {
                    if (n >= (int)sizeof(buf) - 40)
                        break;
                    if ((u64)(uintptr_t)bp < 0xffff800000000000ull ||
                        (u64)(uintptr_t)bp > 0xfffffffffffffff0ull)
                        break;
                    m = snprintf(buf + n, sizeof(buf) - (usize)n,
                                 "NMIFRM %d %lx\n", f,
                                 (unsigned long)bp[1]);
                    if (m > 0) {
                        n += m;
                        if (n > (int)sizeof(buf) - 1)
                            n = (int)sizeof(buf) - 1;
                    }
                    if (!bp[1] || bp[0] <= (u64)(uintptr_t)bp)
                        break;
                    bp = (u64 *)(uintptr_t)bp[0];
                }
            }
            /* Never index past the stack buffer: snprintf() can return the
             * untruncated length, which used to overflow buf[200] here and
             * corrupt the NMI return frame during a long ATA PIO wait. */
            for (int i = 0; i < n && i < (int)sizeof(buf); i++) {
                int spin = 100000;

                while ((inb(0x3FD) & 0x20) == 0 && --spin)
                    ;
                if (buf[i] == '\n')
                    outb(0x3F8, '\r');
                outb(0x3F8, (u8)buf[i]);
            }
            return;
        }
    }
    if (vec == 14) {
        extern bool mm_handle_fault_at(struct pt_regs *regs, u64 va);
        extern void user_fault_terminate(struct pt_regs *regs, u64 va) __noreturn;
        u64 fault_cr2 = read_cr2();

        if (mm_handle_fault_at(regs, fault_cr2))
            return;
        if ((regs->error & 4) && sched_current() &&
            (sched_current()->flags & TF_USER)) {
            if ((sched_current()->flags & TF_LINUX_ABI) &&
                linux_signal_fault(sched_current(), regs, 14, fault_cr2))
                return;
            user_fault_terminate(regs, fault_cr2);
        }
    }
    if (vec == 1) {
        extern void user_fault_terminate(struct pt_regs *regs, u64 va) __noreturn;
        struct task *t = sched_current();
        bool user = (regs->cs & 3) == 3;

        if (user) {
            regs->rflags &= ~0x100ull;
            if (t && (t->flags & TF_LINUX_ABI) &&
                linux_signal_fault(t, regs, 1, 0))
                return;
            if (t && (t->flags & TF_USER))
                user_fault_terminate(regs, 0);
        } else if (regs->rflags & 0x100ull) {
            regs->rflags &= ~0x100ull;
            printk("debug: cleared kernel TF at rip=%lx\n",
                   (unsigned long)regs->rip);
            return;
        }
    }
    if ((vec == 0 || vec == 3 || vec == 6 || vec == 13 || vec == 16) &&
        sched_current() && (sched_current()->flags & TF_USER)) {
        if ((sched_current()->flags & TF_LINUX_ABI)) {
            if (linux_signal_fault(sched_current(), regs, (int)vec, 0))
                return;
            {
                extern void user_fault_terminate(struct pt_regs *r, u64 va) __noreturn;

                user_fault_terminate(regs, 0);
            }
        }
    }
    cli();
    if (vec == 14) {
        u64 cr2 = read_cr2();
        u64 err = regs->error;
        panic_regs_code("FX-CPU-2002", regs,
                   "page fault at %016lx (%s%s%s) rip=%016lx",
                   cr2,
                   (err & 1) ? "protection" : "not-present",
                   (err & 2) ? " write" : " read",
                   (err & 4) ? " user" : " kernel",
                   regs->rip);
    }
    panic_regs_code(vec == 13 ? "FX-CPU-2018" : "FX-CPU-2001",
                    regs, "exception %lu: %s (error=%lx)", vec, name,
                    regs->error);
}
