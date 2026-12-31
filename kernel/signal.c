#include <freax/signal.h>
#include <freax/sched.h>
#include <freax/fpu.h>
#include <freax/mm.h>
#include <freax/mm_types.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/printk.h>
#include <asm/idt.h>
#include <uapi/freax/syscall.h>

#define SIGFRAME_MAGIC 0x465853494746524dull

struct signal_frame {
    u64 magic;
    struct pt_regs regs;
    u8 fpu[FX_FPU_STATE_SIZE] __attribute__((aligned(64)));
    u64 sig;
    u64 mask;
};

bool signal_has_handler(const struct task *t, int sig)
{
    return t && sig > 0 && sig < 64 && t->sig_handler[sig] != 0;
}

int signal_deliver(struct task *t, struct pt_regs *regs)
{
    struct signal_frame frame;
    u32 pending;
    int sig = 0;
    u64 stack;
    u64 base;
    u64 restorer;

    if (!t || !regs || !(t->flags & TF_USER))
        return 0;
    if (t->flags & TF_LINUX_ABI)
        return linux_signal_deliver_pending(t, regs);
    pending = t->sig_pending & ~t->sig_blocked;
    for (int i = 1; i < 32; i++) {
        if ((pending & (1u << (i - 1))) && t->sig_handler[i]) {
            sig = i;
            break;
        }
    }
    if (!sig)
        return 0;
    fpu_save_current(t);
    memset(&frame, 0, sizeof(frame));
    frame.magic = SIGFRAME_MAGIC;
    frame.regs = *regs;
    memcpy(frame.fpu, t->fpu_state, sizeof(frame.fpu));
    frame.sig = (u64)sig;
    frame.mask = t->sig_blocked;
    stack = regs->rsp;
    if ((t->sig_flags[sig] & FX_SA_ONSTACK) && t->sig_altstack &&
        (stack < t->sig_altstack || stack >= t->sig_altstack + t->sig_altstack_size))
        stack = t->sig_altstack + t->sig_altstack_size;
    base = (stack - sizeof(frame) - 8) & ~15ull;
    const struct vm_area *vma;
    int bad;

    mm_lock();
    vma = t->mm ? mm_find_vma(t->mm, base) : NULL;
    bad = !vma || base >= stack || !(vma->flags & VM_WRITE) ||
          base + sizeof(frame) + 8 > vma->end;
    mm_unlock();
    if (bad)
        return -EFAULT;
    restorer = t->sig_restorer[sig];
    if (!restorer)
        return -EFAULT;
    if (copy_to_user((void *)(uintptr_t)base, &restorer, sizeof(restorer)) != 0)
        return -EFAULT;
    if (copy_to_user((void *)(uintptr_t)(base + 8), &frame, sizeof(frame)) != 0)
        return -EFAULT;
    t->sig_pending &= ~(1u << (sig - 1));
    regs->rsp = base;
    regs->rip = t->sig_handler[sig];
    regs->rdi = (u64)sig;
    regs->rax = 0;
    return 1;
}

int signal_return(struct task *t, struct pt_regs *regs)
{
    struct signal_frame frame;
    u64 base;

    if (!t || !regs || regs->rsp < 16)
        return -EINVAL;
    base = regs->rsp;
    if (copy_from_user(&frame, (const void *)(uintptr_t)base, sizeof(frame)) != 0)
        return -EFAULT;
    if (frame.magic != SIGFRAME_MAGIC || frame.sig == 0 || frame.sig >= 32)
        return -EINVAL;
    *regs = frame.regs;
    t->sig_blocked = (u32)frame.mask;
    memcpy(t->fpu_state, frame.fpu, sizeof(frame.fpu));
    t->fpu_initialized = true;
    fpu_restore_current(t);
    return 0;
}

int signal_action(struct task *t, int sig, const struct freax_sigaction *act,
                  struct freax_sigaction *old)
{
    struct freax_sigaction value;

    if (!t || sig <= 0 || sig >= 32 || sig == FX_SIGKILL)
        return -EINVAL;
    if (old) {
        old->handler = t->sig_handler[sig];
        old->restorer = t->sig_restorer[sig];
        old->mask = 0;
        old->flags = t->sig_flags[sig];
    }
    if (!act)
        return 0;
    if (copy_from_user(&value, act, sizeof(value)) != 0)
        return -EFAULT;
    t->sig_handler[sig] = value.handler;
    t->sig_restorer[sig] = value.restorer;
    t->sig_flags[sig] = value.flags;
    return 0;
}

int signal_procmask(struct task *t, int how, const u32 *set, u32 *old)
{
    u32 value = 0;

    if (!t)
        return -EINVAL;
    if (old && copy_to_user(old, &t->sig_blocked, sizeof(t->sig_blocked)) != 0)
        return -EFAULT;
    if (!set)
        return 0;
    if (copy_from_user(&value, set, sizeof(value)) != 0)
        return -EFAULT;
    value &= ~((1u << (FX_SIGKILL - 1)));
    if (how == FX_SIG_BLOCK)
        t->sig_blocked |= value;
    else if (how == FX_SIG_UNBLOCK)
        t->sig_blocked &= ~value;
    else if (how == FX_SIG_SETMASK)
        t->sig_blocked = value;
    else
        return -EINVAL;
    return 0;
}

int signal_altstack(struct task *t, const struct freax_stack *stack,
                    struct freax_stack *old)
{
    struct freax_stack value;

    if (!t)
        return -EINVAL;
    if (old) {
        old->sp = t->sig_altstack;
        old->size = t->sig_altstack_size;
        old->flags = t->sig_altstack_flags;
    }
    if (!stack)
        return 0;
    if (copy_from_user(&value, stack, sizeof(value)) != 0)
        return -EFAULT;
    if (value.flags == FX_SS_DISABLE) {
        t->sig_altstack = 0;
        t->sig_altstack_size = 0;
        t->sig_altstack_flags = FX_SS_DISABLE;
    } else {
        t->sig_altstack = value.sp;
        t->sig_altstack_size = value.size;
        t->sig_altstack_flags = 0;
    }
    return 0;
}
