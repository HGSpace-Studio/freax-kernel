#ifndef FREAX_SYSCALL_H
#define FREAX_SYSCALL_H

#include <freax/types.h>
#include <uapi/freax/syscall.h>

struct pt_regs;

/* 契约（分派与返回）：syscall_dispatch 的唯一返回值出口是 regs->rax；入口汇编
 * 恢复寄存器时从帧里的 rax 槽取返回值，而不是取 %rax。因此分派函数必须先写
 * regs->rax 再返回，任何直接返回 long 的路径都不得跳过该写回。
 */
#define SYSCALL_VECTOR 0x80

void syscall_init(void);
long syscall_dispatch(struct pt_regs *regs);
void syscall_prepare_return(void);
void syscall_set_user_context(u64 kstack_top);

void machine_poweroff(void);
void machine_restart(void);

#endif
