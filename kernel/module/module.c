#include <freax/types.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/printk.h>
#include <freax/mm.h>
#include <freax/module.h>
#include <freax/sched.h>
#include <freax/time.h>
#include <freax/module_sig.h>
#include <asm/pgtable.h>
#include <module_unload_policy.h>
#include <asm/smp.h>

#define EI_NIDENT        16
#define ET_REL           1
#define EM_X86_64        62
#define SHT_PROGBITS     1
#define SHT_SYMTAB       2
#define SHT_STRTAB       3
#define SHT_RELA         4
#define SHT_NOBITS       8
#define SHF_ALLOC        0x2
#define SHF_WRITE        0x1
#define SHF_EXECINSTR    0x4
#define SHF_MERGE        0x10
#define SHF_STRINGS      0x20
#define SHN_UNDEF        0

#define R_X86_64_64      1
#define R_X86_64_PC32    2
#define R_X86_64_PLT32   4
#define R_X86_64_32      10
#define R_X86_64_32S     11

struct elf64_ehdr {
    u8 e_ident[EI_NIDENT];
    u16 e_type;
    u16 e_machine;
    u32 e_version;
    u64 e_entry;
    u64 e_phoff;
    u64 e_shoff;
    u32 e_flags;
    u16 e_ehsize;
    u16 e_phentsize;
    u16 e_phnum;
    u16 e_shentsize;
    u16 e_shnum;
    u16 e_shstrndx;
} __packed;

struct elf64_shdr {
    u32 sh_name;
    u32 sh_type;
    u64 sh_flags;
    u64 sh_addr;
    u64 sh_offset;
    u64 sh_size;
    u32 sh_link;
    u32 sh_info;
    u64 sh_addralign;
    u64 sh_entsize;
} __packed;

struct elf64_sym {
    u32 st_name;
    u8 st_info;
    u8 st_other;
    u16 st_shndx;
    u64 st_value;
    u64 st_size;
} __packed;

struct elf64_rela {
    u64 r_offset;
    u64 r_info;
    s64 r_addend;
} __packed;

struct ksym {
    const char *name;
    u64 addr;
};

extern int printk(const char *fmt, ...);

static const struct ksym exports[] = {
    { "printk", (u64)(uintptr_t)printk },
    { "kmalloc", (u64)(uintptr_t)kmalloc },
    { "kfree", (u64)(uintptr_t)kfree },
    { "vmalloc", (u64)(uintptr_t)vmalloc },
    { "vfree", (u64)(uintptr_t)vfree },
    { "sched_sleep_ms", (u64)(uintptr_t)sched_sleep_ms },
    { "time_uptime_ms", (u64)(uintptr_t)time_uptime_ms },
};

static struct module modules[MODULE_MAX];
static u32 module_busy;

static bool module_unload_audited(const char *name, const u8 *image, usize len)
{
    u8 digest[sizeof(module_hello_unload_digest)];
    const u8 *expected;

    if (!strcmp(name, "hellomod"))
        expected = module_hello_unload_digest;
    else if (!strcmp(name, "holdmod"))
        expected = module_hold_unload_digest;
    else
        return false;
    module_sha384(image, len, digest);
    return memcmp(digest, expected, sizeof(digest)) == 0;
}

static bool image_range(u64 offset, u64 size, usize len)
{
    return offset <= len && size <= len - offset;
}

static bool image_string(const u8 *img, const struct elf64_shdr *str,
                         u32 offset)
{
    return offset < str->sh_size &&
           memchr(img + str->sh_offset + offset, 0, str->sh_size - offset);
}

static bool valid_name(const char *name)
{
    usize len = strnlen(name, MODULE_NAME_MAX);

    if (!len || len >= MODULE_NAME_MAX)
        return false;
    for (usize i = 0; i < len; i++) {
        char c = name[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
    }
    return true;
}

static u64 sym_lookup_export(const char *name)
{
    for (u32 i = 0; i < sizeof(exports) / sizeof(exports[0]); i++)
        if (!strcmp(exports[i].name, name))
            return exports[i].addr;
    return 0;
}

static usize align_up(usize v, usize a)
{
    if (a <= 1)
        return v;
    return (v + a - 1) & ~(a - 1);
}

static bool section_alloc(const struct elf64_shdr *sh)
{
    return (sh->sh_flags & SHF_ALLOC) &&
           (sh->sh_type == SHT_PROGBITS || sh->sh_type == SHT_NOBITS) &&
           sh->sh_size > 0;
}

static u32 section_class(const struct elf64_shdr *sh)
{
    if (sh->sh_flags & SHF_EXECINSTR)
        return 0;
    if (!(sh->sh_flags & SHF_WRITE))
        return 1;
    return 2;
}

static int apply_rela(const struct elf64_ehdr *eh, const u8 *img, usize len,
                      const struct elf64_shdr *rel,
                      u64 *sec_base)
{
    const struct elf64_shdr *sh = (const struct elf64_shdr *)(img + eh->e_shoff);
    const struct elf64_shdr *symtab;
    const struct elf64_shdr *strtab;
    u32 target = rel->sh_info;
    usize count;
    const struct elf64_rela *ra;

    if (rel->sh_link >= eh->e_shnum || target >= eh->e_shnum)
        return -EINVAL;
    symtab = &sh[rel->sh_link];
    if (symtab->sh_type != SHT_SYMTAB || symtab->sh_link >= eh->e_shnum ||
        symtab->sh_size % sizeof(struct elf64_sym) ||
        rel->sh_size % sizeof(struct elf64_rela) ||
        !image_range(rel->sh_offset, rel->sh_size, len))
        return -EINVAL;
    strtab = &sh[symtab->sh_link];
    if (strtab->sh_type != SHT_STRTAB ||
        !image_range(symtab->sh_offset, symtab->sh_size, len) ||
        !image_range(strtab->sh_offset, strtab->sh_size, len))
        return -EINVAL;
    if (!sec_base[target])
        return -EINVAL;
    count = (usize)(rel->sh_size / sizeof(struct elf64_rela));
    ra = (const struct elf64_rela *)(img + rel->sh_offset);
    for (usize i = 0; i < count; i++) {
        const struct elf64_sym *sym;
        const char *sname;
        u64 s = 0;
        u64 p;
        u32 type = (u32)ra[i].r_info;
        u32 idx = (u32)(ra[i].r_info >> 32);
        usize width = type == R_X86_64_64 ? sizeof(u64) : sizeof(u32);

        if ((type != R_X86_64_64 && type != R_X86_64_PC32 &&
             type != R_X86_64_PLT32 && type != R_X86_64_32 &&
             type != R_X86_64_32S) ||
            ra[i].r_offset > sh[target].sh_size ||
            width > sh[target].sh_size - ra[i].r_offset)
            return -EINVAL;
        p = sec_base[target] + ra[i].r_offset;

        if (idx == 0)
            s = 0;
        else {
            if (idx >= symtab->sh_size / sizeof(*sym))
                return -EINVAL;
            sym = (const struct elf64_sym *)(img + symtab->sh_offset) + idx;
            if (sym->st_shndx == SHN_UNDEF) {
                if (!image_string(img, strtab, sym->st_name))
                    return -EINVAL;
                sname = (const char *)(img + strtab->sh_offset) + sym->st_name;
                s = sym_lookup_export(sname);
                if (!s) {
                    pr_info("module: unresolved symbol %s\n", sname);
                    return -ENOENT;
                }
            } else {
                if (sym->st_shndx >= eh->e_shnum || !sec_base[sym->st_shndx] ||
                    sym->st_value > sh[sym->st_shndx].sh_size)
                    return -EINVAL;
                s = sec_base[sym->st_shndx] + sym->st_value;
            }
        }
        switch (type) {
        case R_X86_64_64:
            *(u64 *)(uintptr_t)p = s + (u64)ra[i].r_addend;
            break;
        case R_X86_64_PC32:
        case R_X86_64_PLT32: {
            s64 value = (s64)(s + (u64)ra[i].r_addend - p);

            if (value < (-2147483647LL - 1) || value > 2147483647LL)
                return -EOVERFLOW;
            *(s32 *)(uintptr_t)p = (s32)value;
            break;
        }
        case R_X86_64_32: {
            u64 value = s + (u64)ra[i].r_addend;

            if (value > 0xffffffffULL)
                return -EOVERFLOW;
            *(u32 *)(uintptr_t)p = (u32)value;
            break;
        }
        case R_X86_64_32S: {
            s64 value = (s64)(s + (u64)ra[i].r_addend);

            if (value < (-2147483647LL - 1) || value > 2147483647LL)
                return -EOVERFLOW;
            *(s32 *)(uintptr_t)p = (s32)value;
            break;
        }
        default:
            pr_info("module: unsupported relocation %u\n", type);
            return -ENOTSUP;
        }
    }
    return 0;
}

static u64 find_symbol(const struct elf64_ehdr *eh, const u8 *img, usize len,
                       const char *want, u64 *sec_base)
{
    const struct elf64_shdr *sh = (const struct elf64_shdr *)(img + eh->e_shoff);

    for (u32 i = 0; i < eh->e_shnum; i++) {
        const struct elf64_shdr *st = &sh[i];
        const struct elf64_shdr *str;
        usize count;
        const struct elf64_sym *sym;

        if (st->sh_type != SHT_SYMTAB || st->sh_link >= eh->e_shnum ||
            st->sh_size % sizeof(struct elf64_sym))
            continue;
        str = &sh[st->sh_link];
        if (str->sh_type != SHT_STRTAB ||
            !image_range(st->sh_offset, st->sh_size, len) ||
            !image_range(str->sh_offset, str->sh_size, len))
            continue;
        count = (usize)(st->sh_size / sizeof(struct elf64_sym));
        sym = (const struct elf64_sym *)(img + st->sh_offset);
        for (usize k = 0; k < count; k++) {
            const char *name;

            if (sym[k].st_shndx == SHN_UNDEF ||
                !image_string(img, str, sym[k].st_name))
                continue;
            name = (const char *)(img + str->sh_offset) + sym[k].st_name;
            if (strcmp(name, want))
                continue;
            if (sym[k].st_shndx >= eh->e_shnum ||
                !sec_base[sym[k].st_shndx] ||
                !(sh[sym[k].st_shndx].sh_flags & SHF_EXECINSTR) ||
                sym[k].st_value >= sh[sym[k].st_shndx].sh_size)
                return 0;
            return sec_base[sym[k].st_shndx] + sym[k].st_value;
        }
    }
    return 0;
}

static int module_load_locked(const char *name, const void *image, usize len)
{
    const struct elf64_ehdr *eh = image;
    const struct elf64_shdr *sh;
    struct module *slot = NULL;
    u64 *sec_base = NULL;
    usize total = 0;
    usize off = 0;
    void *base;
    const char *sig_reason = "missing signature";
    struct page *pages = NULL;
    u64 *page_flags = NULL;
    u32 order = 0;
    u32 page_count;
    int ret = -EINVAL;

    if (!valid_name(name))
        return -EINVAL;
    if (!image || len < sizeof(*eh) || len > MODULE_IMAGE_MAX)
        return -EINVAL;
    if (len < sizeof(*eh) + MODULE_SIG_SIZE ||
        !module_verify_signature(image, len, name, &sig_reason)) {
        pr_info("module: %s signature rejected: %s\n", name, sig_reason);
        return -EACCES;
    }
    len -= MODULE_SIG_SIZE;
    if (memcmp(eh->e_ident, "\177ELF", 4) || eh->e_ident[4] != 2 ||
        eh->e_ident[5] != 1 || eh->e_ident[6] != 1 ||
        eh->e_machine != EM_X86_64 || eh->e_type != ET_REL ||
        eh->e_version != 1 || eh->e_ehsize != sizeof(*eh))
        return -ENOEXEC;
    if (eh->e_shoff == 0 || eh->e_shnum == 0 ||
        eh->e_shentsize != sizeof(struct elf64_shdr))
        return -ENOEXEC;
    if (!image_range(eh->e_shoff, (u64)eh->e_shnum * sizeof(*sh), len))
        return -ENOEXEC;
    for (u32 i = 0; i < MODULE_MAX; i++) {
        if (modules[i].state != MODULE_EMPTY && !strcmp(modules[i].name, name))
            return -EEXIST;
        if (modules[i].state == MODULE_EMPTY && !slot) {
            slot = &modules[i];
        }
    }
    if (!slot)
        return -ENOSPC;
    sh = (const struct elf64_shdr *)((const u8 *)image + eh->e_shoff);
    for (u32 i = 0; i < eh->e_shnum; i++) {
        if (sh[i].sh_type != SHT_NOBITS &&
            !image_range(sh[i].sh_offset, sh[i].sh_size, len))
            return -ENOEXEC;
        if (!(sh[i].sh_flags & SHF_ALLOC))
            continue;
        if ((sh[i].sh_flags & (SHF_WRITE | SHF_EXECINSTR)) ==
            (SHF_WRITE | SHF_EXECINSTR) ||
            (sh[i].sh_flags & ~(u64)(SHF_ALLOC | SHF_WRITE | SHF_EXECINSTR |
                                      SHF_MERGE | SHF_STRINGS)) ||
            (sh[i].sh_type != SHT_PROGBITS && sh[i].sh_type != SHT_NOBITS))
            return -ENOEXEC;
        if (!section_alloc(&sh[i]))
            continue;
        if (!sh[i].sh_addralign ||
            (sh[i].sh_addralign & (sh[i].sh_addralign - 1)) ||
            sh[i].sh_addralign > PAGE_SIZE)
            return -ENOEXEC;
        total = align_up(total, (usize)sh[i].sh_addralign);
        if (total > (PAGE_SIZE << MAX_ORDER) ||
            sh[i].sh_size > (PAGE_SIZE << MAX_ORDER) - total)
            return -ENOEXEC;
        total += sh[i].sh_size;
    }
    if (!total)
        return -ENOEXEC;
    total = 0;
    for (u32 cls = 0; cls < 3; cls++) {
        bool any = false;

        for (u32 i = 0; i < eh->e_shnum; i++) {
            if (!section_alloc(&sh[i]) || section_class(&sh[i]) != cls)
                continue;
            if (!any) {
                total = align_up(total, PAGE_SIZE);
                any = true;
            }
            total = align_up(total, (usize)sh[i].sh_addralign);
            if (total > MODULE_VA_SLOT_SIZE ||
                sh[i].sh_size > MODULE_VA_SLOT_SIZE - total)
                return -ENOEXEC;
            total += sh[i].sh_size;
        }
    }
    if (total > MODULE_VA_SLOT_SIZE - (PAGE_SIZE - 1))
        return -ENOEXEC;
    page_count = (u32)(align_up(total, PAGE_SIZE) / PAGE_SIZE);
    while ((1u << order) < page_count)
        order++;
    pages = alloc_pages(order, MIGRATE_UNMOVABLE);
    if (!pages)
        return -ENOMEM;
    base = (void *)(uintptr_t)(MODULE_VA_BASE +
                               (u64)(slot - modules) * MODULE_VA_SLOT_SIZE);
    if (!paging_module_map((u64)(uintptr_t)base, pages, 1u << order)) {
        free_pages(pages, order);
        return -ENOMEM;
    }
    memset(base, 0, PAGE_SIZE << order);
    sec_base = kmalloc(sizeof(u64) * eh->e_shnum);
    page_flags = kmalloc(sizeof(u64) * (1u << order));
    if (!sec_base || !page_flags) {
        ret = -ENOMEM;
        goto fail;
    }
    memset(sec_base, 0, sizeof(u64) * eh->e_shnum);
    for (u32 i = 0; i < (1u << order); i++)
        page_flags[i] = PTE_NX | PTE_WRITABLE;
    for (u32 cls = 0; cls < 3; cls++) {
        bool any = false;

        for (u32 i = 0; i < eh->e_shnum; i++) {
            if (!section_alloc(&sh[i]) || section_class(&sh[i]) != cls)
                continue;
            if (!any) {
                off = align_up(off, PAGE_SIZE);
                any = true;
            }
            off = align_up(off, (usize)sh[i].sh_addralign);
            sec_base[i] = (u64)(uintptr_t)base + off;
            if (sh[i].sh_type == SHT_PROGBITS)
                memcpy((void *)(uintptr_t)sec_base[i],
                       (const u8 *)image + sh[i].sh_offset, (usize)sh[i].sh_size);
            for (usize p = off / PAGE_SIZE;
                 p < align_up(off + sh[i].sh_size, PAGE_SIZE) / PAGE_SIZE; p++)
                page_flags[p] = cls == 0 ? 0 : (cls == 1 ? PTE_NX :
                                                             PTE_NX | PTE_WRITABLE);
            off += sh[i].sh_size;
        }
    }
    for (u32 i = 0; i < eh->e_shnum; i++) {
        if (sh[i].sh_type != SHT_RELA)
            continue;
        if (!image_range(sh[i].sh_offset, sh[i].sh_size, len)) {
            ret = -ENOEXEC;
            goto fail;
        }
        ret = apply_rela(eh, image, len, &sh[i], sec_base);
        if (ret != 0)
            goto fail;
    }
    slot->init = (int (*)(void))(uintptr_t)find_symbol(eh, image, len,
                                                       "freax_module_init",
                                                       sec_base);
    slot->exit = (void (*)(void))(uintptr_t)find_symbol(eh, image, len,
                                                        "freax_module_exit",
                                                        sec_base);
    if (!slot->init) {
        ret = -ENOEXEC;
        goto fail;
    }
    slot->base = base;
    slot->size = PAGE_SIZE << order;
    slot->pages = pages;
    slot->order = order;
    slot->unload_safe = module_unload_audited(name, image, len);
    strlcpy(slot->name, name, sizeof(slot->name));
    paging_module_protect((u64)(uintptr_t)base, pages, 1u << order, page_flags);
    kfree(page_flags);
    kfree(sec_base);
    slot->state = MODULE_LOADING;
    slot->active_entries = 1;
    ret = slot->init();
    slot->active_entries--;
    if (ret != 0) {
        slot->state = MODULE_FAILED;
        pr_info("module: %s init returned %d\n", name, ret);
        slot->unload_safe = false;
        return ret;
    }
    slot->state = MODULE_LIVE;
    pr_info("module: %s loaded base=%p size=%lu\n", name, base,
            (unsigned long)slot->size);
    return 0;
fail:
    if (sec_base)
        kfree(sec_base);
    if (page_flags)
        kfree(page_flags);
    paging_module_unmap((u64)(uintptr_t)base, pages, 1u << order);
    free_pages(pages, order);
    return ret;
}

int module_load(const char *name, const void *image, usize len)
{
    int ret;

    if (__atomic_exchange_n(&module_busy, 1, __ATOMIC_ACQUIRE))
        return -EBUSY;
    ret = module_load_locked(name, image, len);
    __atomic_store_n(&module_busy, 0, __ATOMIC_RELEASE);
    return ret;
}

int module_unload(const char *name)
{
    int ret = -ENOENT;

    if (!name || !valid_name(name))
        return -EINVAL;
    if (__atomic_exchange_n(&module_busy, 1, __ATOMIC_ACQUIRE))
        return -EBUSY;
    for (u32 i = 0; i < MODULE_MAX; i++) {
        struct module *mod = &modules[i];

        if (mod->state == MODULE_EMPTY || strcmp(mod->name, name))
            continue;
        if (mod->state != MODULE_LIVE || mod->active_entries || !mod->unload_safe) {
            ret = -EBUSY;
            break;
        }
        mod->state = MODULE_GOING;
        if (mod->exit) {
            mod->active_entries++;
            mod->exit();
            mod->active_entries--;
        }
        if (mod->active_entries) {
            ret = -EBUSY;
            break;
        }
        paging_module_unmap((u64)(uintptr_t)mod->base, mod->pages,
                            1u << mod->order);
        pr_debug("module: %s shootdown confirmed=%lu cpus=%u\n", name,
                 (unsigned long)smp_tlb_confirmed_count(), smp_cpus_online());
        free_pages(mod->pages, mod->order);
        pr_info("module: %s unloaded\n", name);
        memset(mod, 0, sizeof(*mod));
        ret = 0;
        break;
    }
    __atomic_store_n(&module_busy, 0, __ATOMIC_RELEASE);
    return ret;
}

usize module_list(char *buf, usize cap)
{
    usize used = 0;

    if (!buf || !cap)
        return 0;
    if (__atomic_exchange_n(&module_busy, 1, __ATOMIC_ACQUIRE))
        return 0;
    for (u32 i = 0; i < MODULE_MAX; i++) {
        int len;

        if (modules[i].state != MODULE_LIVE)
            continue;
        len = snprintf(buf + used, cap - used, "%s\n", modules[i].name);
        if (len <= 0 || (usize)len >= cap - used)
            break;
        used += (usize)len;
    }
    __atomic_store_n(&module_busy, 0, __ATOMIC_RELEASE);
    return used;
}
