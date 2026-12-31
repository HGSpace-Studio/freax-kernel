    .text
    .global gdt_flush
    .type gdt_flush, @function
gdt_flush:
    movq %rdi, %rax
    movq %rsi, %rdx
    movw %dx, %ds
    movw %dx, %es
    movw %dx, %ss
    movw %dx, %fs
    movw %dx, %gs
    popq %rcx
    pushq %rax
    pushq %rcx
    lretq
    .size gdt_flush, .-gdt_flush
