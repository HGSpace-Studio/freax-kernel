/* 契约（SYSCALL 栈与寄存器）：
 * 1. 用户态约定：rax=号，rdi/rsi/rdx/r10/r8/r9=参数，syscall 指令把返回地址
 *    放进 rcx、把 rflags 放进 r11；r11 的 IF 由 FMASK 强制清零，栈不切换。
 * 2. 入口先 swapgs，把用户 rsp 存入全局槽 syscall_user_rsp，再无条件切到
 *    syscall_kstack。syscall_kstack 由每次返回用户态前的 C 路径写入，因此
 *    只能承载一个用户任务；多任务并行需要改成每 CPU 或每任务的入口栈。
 * 3. 压栈后栈顶指向 struct pt_regs 的 r15，字段顺序与 asm/idt.h、isr.S
 *    完全一致：ss,rsp,rflags,cs,rip,error,vector,rax,...,r15。于是定时器
 *    中断可以在系统调用内部抢占，压出的帧与 iretq 帧同构，返回路径不必特判。
 * 4. 分派返回值只认帧里的 rax 槽：C 侧写 regs->rax，出口按同一顺序弹回。
 *    syscall_prepare_return 必须在弹回用户寄存器之前调用，否则 C 调用会破坏
 *    rdi/rsi/rdx/r8-r11 等 caller-saved 用户寄存器。
 * 5. 出口统一用 iretq 而不是 sysretq：本 GDT 中用户代码段索引 4、用户数据段索引 5，
 *    不满足 SYSRET 要求的 CS+8==SS；iretq 同时让抢占后的返回路径只有一条。
 * 6. 用户选择子必须带 RPL=3（代码 0x23、数据 0x2b）：iretq/远跳转要求新 CS 的
 *    RPL 等于新 CPL，裸 0x20/0x28 会在返回 ring3 时触发 #GP。
 */
    .text

    .set GDT_USER_CODE64, 0x23
    .set GDT_USER_DATA64, 0x2b
    .set USER_RFLAGS_IF, 0x202
    .set SYSCALL_VECTOR, 0x80

    .global syscall_entry
    .type syscall_entry, @function
syscall_entry:
    swapgs
    movq %rsp, %gs:16
    movq %gs:24, %rsp
    pushq $GDT_USER_DATA64
    pushq %gs:16
    pushq %r11
    pushq $GDT_USER_CODE64
    pushq %rcx
    pushq $0
    pushq $SYSCALL_VECTOR
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    cld
    movq %rsp, %rdi
    sti
    callq syscall_dispatch
    callq syscall_prepare_return
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rbp
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    addq $16, %rsp
    cli
    swapgs
    iretq
    .size syscall_entry, .-syscall_entry

    .global user_enter_ring3
    .type user_enter_ring3, @function
user_enter_ring3:
    movw $GDT_USER_DATA64, %ax
    movw %ax, %ds
    movw %ax, %es
    pushq $GDT_USER_DATA64
    pushq %rsi
    pushq $USER_RFLAGS_IF
    pushq $GDT_USER_CODE64
    pushq %rdi
    cli
    swapgs
    iretq
    .size user_enter_ring3, .-user_enter_ring3

    .global user_enter_ring3_regs
    .type user_enter_ring3_regs, @function
user_enter_ring3_regs:
    movq %rdi, %rax
    pushq 168(%rax)
    pushq 160(%rax)
    pushq 152(%rax)
    pushq 144(%rax)
    pushq 136(%rax)
    movw $GDT_USER_DATA64, %dx
    movw %dx, %ds
    movw %dx, %es
    movq 0(%rax), %r15
    movq 8(%rax), %r14
    movq 16(%rax), %r13
    movq 24(%rax), %r12
    movq 32(%rax), %r11
    movq 40(%rax), %r10
    movq 48(%rax), %r9
    movq 56(%rax), %r8
    movq 64(%rax), %rbp
    movq 72(%rax), %rdi
    movq 80(%rax), %rsi
    movq 88(%rax), %rdx
    movq 96(%rax), %rcx
    movq 104(%rax), %rbx
    movq 112(%rax), %rax
    cli
    swapgs
    iretq
    .size user_enter_ring3_regs, .-user_enter_ring3_regs
