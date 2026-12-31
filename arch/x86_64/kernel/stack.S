    .section .bss.stack, "aw", @nobits
    .align 16
    .global boot_stack
boot_stack:
    .skip 65536
    .global boot_stack_top
boot_stack_top:
    .size boot_stack, boot_stack_top - boot_stack
