/* Linux x86-64 signal frame delivery/return for TF_LINUX_ABI tasks. */
#include <freax/signal.h>
#include <freax/sched.h>
#include <freax/fpu.h>
#include <freax/mm.h>
#include <freax/mm_types.h>
#include <freax/user.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/printk.h>
#include <asm/idt.h>
#include <uapi/freax/syscall.h>

#define LX_FRAME_MAGIC 0x4c5853494746524dull
#define LX_SA_NODEFER  0x40000000ull
#define LX_SA_RESTORER 0x04000000ull
#define LX_SA_SIGINFO  0x00000004ull

struct linux_stack_t {
    u64 sp;
    s32 flags;
    s32 pad;
    u64 size;
};

struct linux_sigcontext {
    u64 gregs[23];
    u64 fpregs;
    u64 reserved[8];
};

/* Kernel x86-64 ucontext layout (304 bytes): uc_sigmask is one 64-bit word
 * in the rt_sigframe ABI; glibc's wider ucontext_t overlays fpstate later. */
struct linux_ucontext {
    u64 uc_flags;
    u64 uc_link;
    struct linux_stack_t uc_stack;
    struct linux_sigcontext uc_mcontext;
    u64 uc_sigmask;
};

struct linux_siginfo {
    s32 si_signo;
    s32 si_errno;
    s32 si_code;
    u32 pad;
    u64 addr;
    u8 rest[104];
};

struct linux_rt_sigframe {
    u64 pretcode;
    struct linux_ucontext uc;
    struct linux_siginfo info;
    u8 pad[16];
    u8 fpstate[1024];
};

_Static_assert(sizeof(struct linux_stack_t) == 24, "stack_t size");
_Static_assert(sizeof(struct linux_sigcontext) == 256, "mcontext size");
_Static_assert(sizeof(struct linux_ucontext) == 304, "ucontext size");
_Static_assert(sizeof(struct linux_siginfo) == 128, "siginfo size");
_Static_assert(sizeof(struct linux_rt_sigframe) == 1480, "sigframe size");

static int linux_fault_signal(int vec, u64 err, int *code)
{
    switch (vec) {
    case 0: /* divide error */
        *code = 1; /* FPE_INTDIV */
        return 8;
    case 1: /* debug / single-step */
        *code = 2; /* TRAP_TRACE */
        return 5;
    case 3: /* breakpoint */
        *code = 1; /* TRAP_BRKPT */
        return 5;
    case 6: /* invalid opcode */
        *code = 2; /* ILL_ILLOPN */
        return 4;
    case 13: /* general protection */
        *code = 2; /* SEGV_ACCERR */
        return 11;
    case 14: /* page fault */
        *code = (err & 1) ? 2 : 1; /* SEGV_ACCERR : SEGV_MAPERR */
        return 11;
    case 16: /* x87 FP */
        *code = 1;
        return 8;
    default:
        return 0;
    }
}

static void linux_fill_gregs(struct linux_ucontext *uc,
                             const struct pt_regs *regs, u64 cr2,
                             int trapno, u64 err)
{
    u64 *g = uc->uc_mcontext.gregs;

    g[0] = regs->r8;
    g[1] = regs->r9;
    g[2] = regs->r10;
    g[3] = regs->r11;
    g[4] = regs->r12;
    g[5] = regs->r13;
    g[6] = regs->r14;
    g[7] = regs->r15;
    g[8] = regs->rdi;
    g[9] = regs->rsi;
    g[10] = regs->rbp;
    g[11] = regs->rbx;
    g[12] = regs->rdx;
    g[13] = regs->rax;
    g[14] = regs->rcx;
    g[15] = regs->rsp;
    g[16] = regs->rip;
    g[17] = regs->rflags;
    g[18] = (regs->cs & 0xffffu) | ((regs->ss & 0xffffu) << 16);
    g[19] = err;
    g[20] = (u64)trapno;
    g[21] = 0;
    g[22] = cr2;
}

static int linux_deliver_one(struct task *t, struct pt_regs *regs, int sig,
                             int si_code, u64 si_addr, int trapno, u64 err,
                             u64 cr2)
{
    struct linux_rt_sigframe *fr;
    u64 handler = t->sig_handler[sig];
    u64 restorer = t->sig_restorer[sig];
    u64 stack;
    u64 frame_addr;
    u64 uc_addr;
    u64 info_addr;
    u64 fp_addr;
    const struct vm_area *vma;

    if (!handler || !restorer || sig <= 0 || sig >= 32)
        return -EFAULT;
    if (t->sig_flags[sig] & FX_SA_ONSTACK) {
        stack = regs->rsp;
        if (t->sig_altstack &&
            (stack < t->sig_altstack ||
             stack >= t->sig_altstack + t->sig_altstack_size))
            stack = t->sig_altstack + t->sig_altstack_size;
    } else {
        stack = regs->rsp;
    }
    /* Linux aligns uc_mcontext so that fpstate is 64-byte aligned and the
     * handler entry RSP % 16 == 8; uc begins at frame_addr + 8. */
    uc_addr = (stack - sizeof(*fr)) & ~63ULL;
    frame_addr = uc_addr - 8;
    if (frame_addr < 4096 || frame_addr >= USER_TOP)
        return -EFAULT;
    mm_lock();
    vma = t->mm ? mm_find_vma(t->mm, frame_addr) : NULL;
    if (!vma || !(vma->flags & VM_USER) || !(vma->flags & VM_WRITE) ||
        frame_addr + sizeof(*fr) > vma->end) {
        mm_unlock();
        return -EFAULT;
    }
    mm_unlock();
    fr = kmalloc(sizeof(*fr));
    if (!fr)
        return -ENOMEM;
    memset(fr, 0, sizeof(*fr));
    fr->pretcode = restorer;
    uc_addr = frame_addr + (u64)((u8 *)&fr->uc - (u8 *)fr);
    info_addr = frame_addr + (u64)((u8 *)&fr->info - (u8 *)fr);
    fp_addr = frame_addr + (u64)((u8 *)fr->fpstate - (u8 *)fr);
    fr->uc.uc_flags = 0;
    fr->uc.uc_link = 0;
    if (t->sig_altstack) {
        fr->uc.uc_stack.sp = t->sig_altstack;
        fr->uc.uc_stack.flags = 0;
        fr->uc.uc_stack.size = t->sig_altstack_size;
    }
    linux_fill_gregs(&fr->uc, regs, cr2, trapno, err);
    fpu_save_current(t);
    memcpy(fr->fpstate, t->fpu_state, FX_FPU_STATE_SIZE);
    fr->uc.uc_mcontext.fpregs = fp_addr;
    fr->uc.uc_mcontext.reserved[0] = LX_FRAME_MAGIC;
    fr->uc.uc_sigmask = (u64)t->sig_blocked;
    fr->info.si_signo = sig;
    fr->info.si_errno = 0;
    fr->info.si_code = si_code;
    fr->info.addr = si_addr;
    if (copy_to_user((void *)(uintptr_t)frame_addr, fr,
                     sizeof(*fr)) != 0) {
        kfree(fr);
        return -EFAULT;
    }
    kfree(fr);

    t->sig_pending &= ~(1u << (sig - 1));
    t->sig_blocked |= (u32)(t->sig_mask[sig] & 0x7fffffffu);
    if (!(t->sig_flags[sig] & LX_SA_NODEFER))
        t->sig_blocked |= (1u << (sig - 1));
    regs->rdi = (u64)sig;
    regs->rsi = info_addr;
    regs->rdx = uc_addr;
    regs->rax = 0;
    regs->rip = handler;
    regs->rsp = frame_addr;
    (void)LX_SA_RESTORER;
    (void)LX_SA_SIGINFO;
    return 0;
}

int linux_signal_deliver_pending(struct task *t, struct pt_regs *regs)
{
    u32 pending;
    int sig = 0;

    if (!t || !regs || !(t->flags & TF_USER))
        return 0;
    pending = t->sig_pending & ~t->sig_blocked;
    for (int i = 1; i < 32; i++) {
        if ((pending & (1u << (i - 1))) && t->sig_handler[i]) {
            sig = i;
            break;
        }
    }
    if (!sig)
        return 0;
    return linux_deliver_one(t, regs, sig, 0 /* SI_USER */, 0, 0, 0, 0);
}

int linux_signal_fault(struct task *t, struct pt_regs *regs, int vec, u64 cr2)
{
    int code = 1;
    int sig;

    if (!t || !regs || !(t->flags & TF_USER) || !(t->flags & TF_LINUX_ABI))
        return 0;
    sig = linux_fault_signal(vec, regs->error, &code);
    if (!sig || !t->sig_handler[sig])
        return 0;
    return linux_deliver_one(t, regs, sig, code, cr2, vec, regs->error, cr2) == 0;
}

int linux_signal_return(struct task *t, struct pt_regs *regs)
{
    struct linux_ucontext *uc;
    u64 uc_addr;
    u64 fp_addr = 0;
    u64 oldmask;
    u64 *g;

    if (!t || !regs || regs->rsp < 4096 || regs->rsp >= USER_TOP)
        return -EINVAL;
    uc_addr = regs->rsp;
    uc = kmalloc(sizeof(*uc));
    if (!uc)
        return -ENOMEM;
    if (copy_from_user(uc, (const void *)(uintptr_t)uc_addr,
                       sizeof(*uc)) != 0) {
        kfree(uc);
        return -EFAULT;
    }
    if (uc->uc_mcontext.reserved[0] != LX_FRAME_MAGIC) {
        kfree(uc);
        return -EINVAL;
    }
    fp_addr = uc->uc_mcontext.fpregs;
    oldmask = uc->uc_sigmask;
    g = uc->uc_mcontext.gregs;
    regs->r8 = g[0];
    regs->r9 = g[1];
    regs->r10 = g[2];
    regs->r11 = g[3];
    regs->r12 = g[4];
    regs->r13 = g[5];
    regs->r14 = g[6];
    regs->r15 = g[7];
    regs->rdi = g[8];
    regs->rsi = g[9];
    regs->rbp = g[10];
    regs->rbx = g[11];
    regs->rdx = g[12];
    regs->rax = g[13];
    regs->rcx = g[14];
    regs->rsp = g[15];
    regs->rip = g[16];
    regs->rflags = g[17];
    t->sig_blocked = (u32)oldmask;
    t->sig_blocked &= ~(1u << (FX_SIGKILL - 1));
    if (fp_addr && copy_from_user(t->fpu_state, (const void *)(uintptr_t)fp_addr,
                                  FX_FPU_STATE_SIZE) == 0) {
        t->fpu_initialized = true;
        fpu_restore_current(t);
    }
    kfree(uc);
    return 0;
}
