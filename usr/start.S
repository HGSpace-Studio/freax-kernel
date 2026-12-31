    .text

    .global _user_start
    .type _user_start, @function
_user_start:
    xorl %ebp, %ebp
    movq (%rsp), %rdi
    leaq 8(%rsp), %rsi
    andq $-16, %rsp
    callq user_main
    xorl %edi, %edi
    movl $0x301, %eax
    syscall
1:
    hlt
    jmp 1b
    .size _user_start, .-_user_start
