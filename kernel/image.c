#include <freax/types.h>
#include <freax/compiler.h>
#include <boot.h>

const struct freax_image_header freax_image_header
    __attribute__((section(".freax.image"), used, aligned(8))) = {
    .magic = { 'F', 'R', 'E', 'A', 'X', 'I', 'M', 'G' },
    .header_version = 1,
    .abi_version = FREAX_BOOT_ABI_VERSION,
    .entry = 0,
    .preferred_phys = 0x200000,
    .align = 0x200000,
    .flags = FREAX_IMAGE_FLAG_HIGH_HALF | FREAX_IMAGE_FLAG_IDENTITY,
    .reserved = 0,
};
