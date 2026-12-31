OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)
ENTRY(_start)

KERNEL_VMA = 0xFFFFFFFF80000000;

SECTIONS
{
    . = KERNEL_VMA + 0x200000;
    _kernel_start = .;

    .text : AT(ADDR(.text) - KERNEL_VMA)
    {
        _text_start = .;
        KEEP(*(.text.boot))
        *(.text .text.*)
        . = ALIGN(4096);
        _text_end = .;
    }

    .freax.image : AT(ADDR(.freax.image) - KERNEL_VMA)
    {
        KEEP(*(.freax.image))
    }

    .rodata : AT(ADDR(.rodata) - KERNEL_VMA)
    {
        _rodata_start = .;
        *(.rodata .rodata.*)
        . = ALIGN(4096);
        _rodata_end = .;
    }

    .data : AT(ADDR(.data) - KERNEL_VMA)
    {
        _data_start = .;
        *(.data .data.*)
        . = ALIGN(4096);
        _data_end = .;
    }

    .percpu : AT(ADDR(.percpu) - KERNEL_VMA)
    {
        __percpu_start = .;
        *(.percpu .percpu.*)
        . = ALIGN(8);
        __percpu_end = .;
    }

    .bss : AT(ADDR(.bss) - KERNEL_VMA)
    {
        _bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4096);
        _bss_end = .;
    }

    . = ALIGN(4096);
    _kernel_end = .;

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}

kernel_phys_base = 0x200000;
kernel_size = _kernel_end - _kernel_start;
