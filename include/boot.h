#ifndef FREAX_BOOT_H
#define FREAX_BOOT_H

#define FREAX_BOOT_ABI_VERSION 0x00010000u

#define FREAX_BOOT_MAGIC        "FREAXBOT"
#define FREAX_IMAGE_MAGIC       "FREAXIMG"

#define FREAX_TAG_END           1
#define FREAX_TAG_CMDLINE       2
#define FREAX_TAG_MEMORY_MAP    3
#define FREAX_TAG_EFI_MEMORY_MAP 4
#define FREAX_TAG_FRAMEBUFFER   5
#define FREAX_TAG_ACPI_RSDP     6
#define FREAX_TAG_SMBIOS        7
#define FREAX_TAG_INITRD        8
#define FREAX_TAG_KERNEL_IMAGE  9
#define FREAX_TAG_BOOT_DEVICE   10
#define FREAX_TAG_ENTROPY_SEED  11
#define FREAX_TAG_EFI_SYSTEM    12
#define FREAX_TAG_LOADER_NAME   13
#define FREAX_TAG_VIDEO_MODES   14

#define FREAX_MMAP_AVAILABLE    1
#define FREAX_MMAP_RESERVED     2
#define FREAX_MMAP_ACPI_RECLAIM 3
#define FREAX_MMAP_ACPI_NVS     4
#define FREAX_MMAP_BAD          5
#define FREAX_MMAP_BOOTLOADER   6

#define FREAX_FLAG_INITRD_UNPACKED   (1ull << 0)
#define FREAX_FLAG_FRAMEBUFFER       (1ull << 1)
#define FREAX_FLAG_SERIAL_READY      (1ull << 2)
#define FREAX_FLAG_EFI_RUNTIME       (1ull << 3)
#define FREAX_FLAG_INTERRUPTS_OFF    (1ull << 4)
#define FREAX_FLAG_IMAGE_VERIFIED    (1ull << 5)

#define FREAX_FIRMWARE_UNKNOWN  0
#define FREAX_FIRMWARE_BIOS     1
#define FREAX_FIRMWARE_UEFI     2

#ifndef __ASSEMBLER__

#include <stdint.h>

/* 契约：本文件是内核与引导器的唯一 ABI 来源，字段顺序、宽度、对齐均不可改动。
 * struct freax_boot_info 固定 48 字节；每个 tag 头部 8 字节且 size 含头部；
 * 整个结构（含 tag 流）按 u32 累加必须为 0，引导器写入负和，内核校验。
 * magic 使用字节串而非整数，避免字节序歧义。升级不兼容改动时必须进 ABI 大版本。
 */
struct freax_boot_info {
    char     magic[8];
    uint32_t abi_version;
    uint32_t total_size;
    uint32_t header_size;
    uint32_t checksum;
    uint64_t flags;
    uint64_t bootloader_version;
    uint32_t tag_count;
    uint32_t firmware;
};

struct freax_tag {
    uint32_t type;
    uint32_t size;
};

/* 契约：内存图条目 24 字节，按 base 升序或无序均可，内核负责求交与溢出检查。
 * type=6 表示引导器占用，内核初始化后可选释放；不得把 type=1 之外区间交给 buddy。
 */
struct freax_mmap_entry {
    uint64_t base;
    uint64_t length;
    uint32_t type;
    uint32_t attr;
};

/* 契约：像素位域由引导器给出，内核不得假设 RGB888；type=1 表示 EGA 文本模式，
 * 此时 addr 指向 0xB8000 文本缓冲。结构体固定 40 字节、8 字节对齐。
 */
struct freax_framebuffer {
    uint64_t addr;
    uint64_t size;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint8_t  bpp;
    uint8_t  red_pos;
    uint8_t  red_size;
    uint8_t  green_pos;
    uint8_t  green_size;
    uint8_t  blue_pos;
    uint8_t  blue_size;
    uint8_t  res_pos;
    uint8_t  res_size;
    uint8_t  type;
    uint8_t  pad[2];
};

struct freax_tag_cmdline {
    struct freax_tag tag;
    char   string[];
};

struct freax_tag_mmap {
    struct freax_tag       tag;
    uint32_t               entry_count;
    uint32_t               entry_size;
    struct freax_mmap_entry entries[];
};

struct freax_tag_framebuffer {
    struct freax_tag        tag;
    struct freax_framebuffer fb;
};

struct freax_tag_u64 {
    struct freax_tag tag;
    uint64_t         value;
};

struct freax_tag_range {
    struct freax_tag tag;
    uint64_t         addr;
    uint64_t         length;
};

struct freax_tag_str {
    struct freax_tag tag;
    char             string[];
};

/* 契约：.freax.image 段内容，8 字节对齐，size 固定 48 字节。
 * abi_version 高于引导器支持版本时引导器必须拒绝启动。
 */
struct freax_image_header {
    char     magic[8];
    uint32_t header_version;
    uint32_t abi_version;
    uint64_t entry;
    uint64_t preferred_phys;
    uint64_t align;
    uint32_t flags;
    uint32_t reserved;
};

#define FREAX_IMAGE_FLAG_HIGH_HALF  (1u << 0)
#define FREAX_IMAGE_FLAG_IDENTITY   (1u << 1)

#define FREAX_PHYS_DIRECT_BASE  0xFFFF800000000000ull
#define FREAX_KERNEL_VMA        0xFFFFFFFF80000000ull

#endif

#endif
