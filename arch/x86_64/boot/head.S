/* 契约（交接状态）：引导器保证 RDI = boot_info 物理地址、RFLAGS.IF=0、DF=0、
 * CR0.PE=PG=WP=1、CR4.PAE=OSFXSR=OSXMMEXCPT=1、EFER.LME=LMA=NXE=SCE=1，
 * CR3 指向“直接映射 + 内核高位 + 低 4 GiB 恒等映射”的页表，RSP 为可用栈顶。
 * 本入口在清 BSS 之后才切换到内核自有栈，此前不得调用依赖 .bss 的函数。
 */
    .section .text.boot, "ax"
    .code64
    .global _start
    .extern kmain
    .extern _bss_start
    .extern _bss_end
    .extern boot_stack_top

_start:
    cli
    cld
    movq %rdi, %r15
    rdtsc
    shlq $32, %rdx
    orq %rdx, %rax
    movq %rax, boot_tsc_entry(%rip)
    call boot_clear_bss
    leaq boot_stack_top(%rip), %rsp
    xorq %rbp, %rbp
    movq %r15, %rdi
    call boot_validate
    testl %eax, %eax
    jnz .Lhalt
    movq %r15, %rdi
    call boot_relocate
    movq %r15, %rdi
    call kmain
.Lhalt:
    cli
.Lhalt_loop:
    hlt
    jmp .Lhalt_loop

    .type boot_clear_bss, @function
boot_clear_bss:
    pushq %rdi
    pushq %rsi
    pushq %rcx
    leaq _bss_start(%rip), %rdi
    leaq _bss_end(%rip), %rcx
    subq %rdi, %rcx
    shrq $3, %rcx
    xorq %rax, %rax
    rep stosq
    popq %rcx
    popq %rsi
    popq %rdi
    ret
    .size boot_clear_bss, .-boot_clear_bss

    .section .data
    .align 8
    .global boot_tsc_entry
boot_tsc_entry:
    .quad 0
