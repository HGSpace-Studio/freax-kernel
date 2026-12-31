    .text
    .global sched_switch
    .type sched_switch, @function
sched_switch:
    pushfq
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, (%rdi)
    movq (%rsi), %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    popfq
    ret
    .size sched_switch, .-sched_switch

    .global kthread_trampoline
    .type kthread_trampoline, @function
    .extern kthread_exit
    .extern sched_trampoline_enter
kthread_trampoline:
    callq sched_trampoline_enter
    movq %r12, %rdi
    callq *%rbx
    callq kthread_exit
    hlt
    .size kthread_trampoline, .-kthread_trampoline