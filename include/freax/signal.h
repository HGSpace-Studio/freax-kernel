#ifndef FREAX_SIGNAL_H
#define FREAX_SIGNAL_H

#include <freax/types.h>

struct task;
struct pt_regs;
struct freax_sigaction;
struct freax_stack;

bool signal_has_handler(const struct task *t, int sig);
int signal_deliver(struct task *t, struct pt_regs *regs);
int signal_return(struct task *t, struct pt_regs *regs);
int signal_action(struct task *t, int sig, const struct freax_sigaction *act,
                  struct freax_sigaction *old);
int signal_procmask(struct task *t, int how, const u32 *set, u32 *old);
int signal_altstack(struct task *t, const struct freax_stack *stack,
                    struct freax_stack *old);
int linux_signal_deliver_pending(struct task *t, struct pt_regs *regs);
int linux_signal_fault(struct task *t, struct pt_regs *regs, int vec, u64 cr2);
int linux_signal_return(struct task *t, struct pt_regs *regs);

#endif
