    .code16
    .section .text, "ax"
    .globl tramp_start
tramp_start:
    cli
    cld
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    lgdt 0x1000
    movl %cr0, %eax
    orl $0x00000001, %eax
    movl %eax, %cr0
    ljmpl $0x08, $tramp_pm32

    .code32
tramp_pm32:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs
    movl $0x21000, %esp
    xorl %ebp, %ebp
    movl $0x22000, %eax
    movl %eax, %cr3
    movl %cr4, %eax
    orl $0x00000020, %eax
    movl %eax, %cr4
    movl $0xC0000080, %ecx
    rdmsr
    orl $0x00000900, %eax
    wrmsr
    movl %cr0, %eax
    orl $0x80010000, %eax
    movl %eax, %cr0
    ljmpl $0x18, $tramp_lm64

    .code64
tramp_lm64:
    movq tramp_high_ptr(%rip), %rax
    jmpq *%rax

tramp_high:
    movq tramp_cr3_kernel(%rip), %rax
    movq %rax, %cr3
    movq tramp_stack_ptr(%rip), %rsp
    lgdt tramp_kgdt_desc(%rip)
    pushq $0x08
    leaq tramp_cs(%rip), %rax
    pushq %rax
    lretq

tramp_cs:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs
    lidt tramp_kidt_desc(%rip)
    movq tramp_cpu_ptr(%rip), %rdi
    movq tramp_token_ptr(%rip), %rsi
    movq tramp_entry_ptr(%rip), %rax
    callq *%rax
1:
    cli
    hlt
    jmp 1b

    .balign 8
    .globl tramp_cr3_kernel
tramp_cr3_kernel:
    .quad 0
    .globl tramp_high_ptr
tramp_high_ptr:
    .quad 0
    .globl tramp_stack_ptr
tramp_stack_ptr:
    .quad 0
    .globl tramp_entry_ptr
tramp_entry_ptr:
    .quad 0
    .globl tramp_cpu_ptr
tramp_cpu_ptr:
    .quad 0
    .globl tramp_token_ptr
tramp_token_ptr:
    .quad 0
    .globl tramp_kgdt_desc
tramp_kgdt_desc:
    .word 0
    .quad 0
    .globl tramp_kidt_desc
tramp_kidt_desc:
    .word 0
    .quad 0

    .balign 8
    .globl tramp_gdt
tramp_gdt:
    .quad 0x0000000000000000
    .quad 0x00CF9A000000FFFF
    .quad 0x00CF92000000FFFF
    .quad 0x00AF9A000000FFFF
gdt_end:

    .balign 8
    .globl tramp_end
tramp_end:
