#ifndef ASM_BOOT_H
#define ASM_BOOT_H

#include <freax/types.h>
#include <boot.h>

int boot_validate(u64 info_phys);
void boot_relocate(u64 info_phys);
struct freax_boot_info *boot_info(void);
const void *boot_find_tag(u32 type);
const char *boot_cmdline(void);
const char *boot_loader_name(void);
u32 boot_tag_count(void);
u32 boot_firmware(void);
bool boot_flag(u64 flag);
u64 boot_info_phys(void);
u32 boot_info_size(void);
const struct freax_tag *boot_next_tag(const struct freax_tag *tag);

#endif
