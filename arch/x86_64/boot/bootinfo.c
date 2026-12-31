#include <freax/types.h>
#include <freax/compiler.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/version.h>
#include <asm/io.h>
#include <asm/cpu.h>
#include <asm/pgtable.h>
#include <asm/serial.h>
#include <boot.h>

struct boot_state {
    u64   phys;
    u32   size;
    bool  valid;
    u32   tag_count;
    u32   firmware;
    u64   flags;
    u64   loader_version;
};

static struct boot_state bs;
static struct freax_boot_info header_copy;

static u32 boot_checksum(const void *base, u32 size)
{
    const u32 *p = base;
    u32 sum = 0;

    for (u32 i = 0; i < size / 4; i++)
        sum += p[i];
    return sum;
}

static void boot_fail(const char *what, u64 actual, u64 expected)
{
    serial_early_init();
    serial_puts("Freax: boot info validation failed: ");
    serial_puts(what);
    serial_puts(" actual=");
    serial_put_hex(actual);
    serial_puts(" expected=");
    serial_put_hex(expected);
    serial_puts("\r\nFreax: system halted\r\n");
}

int boot_validate(u64 info_phys)
{
    const struct freax_boot_info *info = __va(info_phys);
    static const char expect[8] = { 'F', 'R', 'E', 'A', 'X', 'B', 'O', 'T' };

    serial_early_init();
    for (int i = 0; i < 8; i++) {
        if (info->magic[i] != expect[i]) {
            boot_fail("magic", (u8)info->magic[0], (u8)expect[0]);
            return -1;
        }
    }
    if (info->abi_version >> 16 != FREAX_BOOT_ABI_VERSION >> 16) {
        boot_fail("abi_version", info->abi_version, FREAX_BOOT_ABI_VERSION);
        return -2;
    }
    if (info->header_size != sizeof(struct freax_boot_info)) {
        boot_fail("header_size", info->header_size, sizeof(struct freax_boot_info));
        return -3;
    }
    if (info->total_size < info->header_size || info->total_size > (8u << 20) ||
        (info->total_size & 7) != 0) {
        boot_fail("total_size", info->total_size, 0);
        return -4;
    }
    u32 sum = boot_checksum(info, info->total_size);

    if (sum != 0) {
        boot_fail("checksum", sum, 0);
        return -5;
    }

    header_copy = *info;
    bs.phys = info_phys;
    bs.size = info->total_size;
    bs.tag_count = info->tag_count;
    bs.firmware = info->firmware;
    bs.flags = info->flags;
    bs.loader_version = info->bootloader_version;
    bs.valid = true;
    return 0;
}

struct freax_boot_info *boot_info(void)
{
    return bs.valid ? &header_copy : NULL;
}

const struct freax_tag *boot_next_tag(const struct freax_tag *tag)
{
    u64 offset = (u64)(uintptr_t)tag - __pa((void *)(uintptr_t)0);

    (void)offset;
    return (const struct freax_tag *)((const char *)tag + ALIGN(tag->size, 8));
}

const void *boot_find_tag(u32 type)
{
    const char *base;
    u32 offset;

    if (!bs.valid)
        return NULL;
    base = __va(bs.phys);
    offset = header_copy.header_size;
    while (offset + sizeof(struct freax_tag) <= header_copy.total_size) {
        const struct freax_tag *tag = (const struct freax_tag *)(base + offset);

        if (tag->size < sizeof(struct freax_tag) || offset + tag->size > header_copy.total_size)
            return NULL;
        if (tag->type == FREAX_TAG_END)
            return NULL;
        if (tag->type == type)
            return tag;
        offset += ALIGN(tag->size, 8);
    }
    return NULL;
}

const char *boot_cmdline(void)
{
    const struct freax_tag_cmdline *tag = boot_find_tag(FREAX_TAG_CMDLINE);

    return tag ? tag->string : "";
}

u32 boot_tag_count(void)
{
    return bs.valid ? bs.tag_count : 0;
}

u32 boot_firmware(void)
{
    return bs.valid ? bs.firmware : FREAX_FIRMWARE_UNKNOWN;
}

const char *boot_loader_name(void)
{
    const struct freax_tag_str *tag = boot_find_tag(FREAX_TAG_LOADER_NAME);

    if (!tag || tag->tag.size <= sizeof(struct freax_tag))
        return "unknown";
    return tag->string;
}

bool boot_flag(u64 flag)
{
    return bs.valid && (bs.flags & flag) != 0;
}

u64 boot_info_phys(void)
{
    return bs.phys;
}

u32 boot_info_size(void)
{
    return bs.size;
}

void boot_relocate(u64 info_phys)
{
    (void)info_phys;
    pr_debug("boot: abi=%x size=%u tags=%u fw=%u\n", header_copy.abi_version,
             header_copy.total_size, header_copy.tag_count, header_copy.firmware);
}
