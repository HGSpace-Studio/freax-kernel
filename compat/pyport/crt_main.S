    .text
    .global _start
    .type _start, @function
_start:
    xorl %ebp, %ebp
    movq (%rsp), %rdi
    leaq 8(%rsp), %rsi
    andq $-16, %rsp
    callq main
    movl %eax, %edi
    movl $0x301, %eax
    syscall
1:
    hlt
    jmp 1b
    .size _start, .-_start
