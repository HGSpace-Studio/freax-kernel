#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/mm.h>
#include <freax/random.h>
#include <freax/mm_types.h>
#include <freax/fs.h>
#include <freax/user.h>
#include <asm/cpu.h>
#include <asm/pgtable.h>

#define ELF_MAGIC   0x464C457Fu
#define ET_EXEC     2
#define ET_DYN      3
#define EM_X86_64   62
#define PT_LOAD     1
#define PT_INTERP   3
#define ELF_INTERP_BASE 0x8000000ull
#define PIE_BASE_MIN 0x20000000ull
#define PIE_BASE_MAX 0x30000000ull
#define PIE_ALIGN    0x200000ull
#define AT_FREAX_BASE 0x46584253ull
#define PF_X        1u
#define PF_W        2u
#define PF_R        4u

struct elf64_ehdr {
    u8  e_ident[16];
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

struct elf64_phdr {
    u32 p_type;
    u32 p_flags;
    u64 p_offset;
    u64 p_vaddr;
    u64 p_paddr;
    u64 p_filesz;
    u64 p_memsz;
    u64 p_align;
} __packed;

#define ELF_STACK_PAGE (USER_STACK_TOP - PAGE_SIZE)
#define ELF_STACK_REGION (256 * PAGE_SIZE)
#define ELF_STACK_RANDOM_PAGES 64

static u64 seg_flags(u32 p_flags)
{
    u64 flags = 0;

    if (p_flags & PF_W)
        flags |= PTE_WRITABLE;
    if (!(p_flags & PF_X) && (read_msr(MSR_EFER) & EFER_NXE))
        flags |= PTE_NX;
    return flags;
}

static u32 vma_flags(u32 p_flags)
{
    u32 f = VM_READ | VM_USER;

    if (p_flags & PF_W)
        f |= VM_WRITE;
    if (p_flags & PF_X)
        f |= VM_EXEC;
    return f;
}

static bool map_segment(struct mm_struct *mm, const u8 *img, usize len,
                        const struct elf64_phdr *ph, u64 bias)
{
    u64 link = ph->p_vaddr & PAGE_MASK;
    u64 start = bias + link;
    u64 end = bias + ((ph->p_vaddr + ph->p_memsz + PAGE_SIZE - 1) & PAGE_MASK);
    u64 adjust = ph->p_vaddr - link;
    u64 flags = seg_flags(ph->p_flags);

    if (end <= start)
        return true;
    if (ph->p_offset + ph->p_filesz > len || start >= USER_TOP || end > USER_TOP)
        return false;
    for (u64 va = start; va < end; va += PAGE_SIZE) {
        struct page *page = alloc_zeroed_page(MIGRATE_UNMOVABLE);
        u64 seg = va - start;
        u64 copy_start = seg > adjust ? seg : adjust;
        u64 copy_end = seg + PAGE_SIZE;
        u64 file_end = adjust + ph->p_filesz;
        usize n = 0;

        if (!page) {
            pr_err("elfmap: page alloc fail va=%lx\n", va);
            return false;
        }
        if (copy_end > file_end)
            copy_end = file_end;
        if (copy_end > copy_start)
            n = (usize)(copy_end - copy_start);
        if (n) {
            u64 dst_off = copy_start - seg;
            u64 src_off = ph->p_offset + (copy_start - adjust);

            memcpy((u8 *)page_address(page) + dst_off, img + src_off, n);
        }
        if (!mm_map_page(mm, va, __pa(page_address(page)), flags)) {
            pr_err("elfmap: map fail va=%lx nr=%lu max=%lu flags=%lx\n",
                   va, mm->nr_pages, mm->max_pages, flags);
            free_page(page);
            return false;
        }
    }
    return mm_add_vma(mm, start, end, vma_flags(ph->p_flags));
}

static bool range_clear(struct mm_struct *mm, u64 start, u64 end)
{
    const struct vm_area *vma;

    list_for_each_entry(vma, &mm->vmas, node)
        if (start < vma->end && vma->start < end)
            return false;
    return true;
}

static u64 pie_extent(const u8 *img, const struct elf64_ehdr *eh)
{
    u64 extent = 0;

    for (u32 i = 0; i < eh->e_phnum; i++) {
        const struct elf64_phdr *ph =
            (const struct elf64_phdr *)(img + eh->e_phoff +
                                        (u64)i * eh->e_phentsize);
        u64 end;

        if (ph->p_type != PT_LOAD)
            continue;
        end = (ph->p_vaddr + ph->p_memsz + PAGE_SIZE - 1) & PAGE_MASK;
        if (end > extent)
            extent = end;
    }
    return extent;
}

static u64 choose_pie_bias(struct mm_struct *mm, u64 extent)
{
    u64 rnd = 0;
    u64 slots;
    u64 lo = PIE_BASE_MIN;
    u64 hi = PIE_BASE_MAX;

    if (!extent)
        return 0;
    /* Large Linux PIE images (Electron/Chromium have >1 GiB virtual
     * extents) fall back to a high PIE window below USER_TOP. */
    if (extent >= hi - lo) {
        lo = 0x100000000ull;
        hi = 0x4000000000ull;
        if (extent >= hi - lo)
            return 0;
    }
    slots = (hi - lo - extent) / PIE_ALIGN;
    if (!slots)
        return 0;
    random_bytes(&rnd, sizeof(rnd));
    for (u64 i = 0; i <= slots && i < 128; i++) {
        u64 bias = lo + ((rnd + i) % (slots + 1)) * PIE_ALIGN;

        if (range_clear(mm, bias, bias + extent))
            return bias;
    }
    return range_clear(mm, lo, lo + extent) ? lo : 0;
}

struct interp_info {
    const u8 *img;
    usize len;
    u64 base;
    u64 entry;
    u64 phdr_addr;
};

static u64 phdr_vaddr(const u8 *img, const struct elf64_ehdr *eh)
{
    u64 phdr_bytes = (u64)eh->e_phnum * eh->e_phentsize;

    for (u32 i = 0; i < eh->e_phnum; i++) {
        const struct elf64_phdr *ph =
            (const struct elf64_phdr *)(img + eh->e_phoff +
                                        (u64)i * eh->e_phentsize);

        if (ph->p_type != PT_LOAD)
            continue;
        if (eh->e_phoff < ph->p_offset ||
            eh->e_phoff + phdr_bytes > ph->p_offset + ph->p_filesz)
            continue;
        return ph->p_vaddr + (eh->e_phoff - ph->p_offset);
    }
    return 0;
}

static int load_interp(struct mm_struct *mm, const u8 *img, usize len,
                       const char *path, struct interp_info *out)
{
    const struct elf64_ehdr *eh = (const struct elf64_ehdr *)img;
    u64 min_vaddr = ~0ull;
    u64 bias = 0;

    if (len < sizeof(*eh) || *(const u32 *)eh->e_ident != ELF_MAGIC)
        return -ENOEXEC;
    if (eh->e_ident[4] != 2 || eh->e_machine != EM_X86_64)
        return -ENOEXEC;
    if (eh->e_type != ET_DYN && eh->e_type != ET_EXEC)
        return -ENOEXEC;
    if (eh->e_phnum == 0 || eh->e_phentsize != sizeof(struct elf64_phdr))
        return -ENOEXEC;
    if (eh->e_phoff + (u64)eh->e_phnum * eh->e_phentsize > len)
        return -ENOEXEC;
    for (u32 i = 0; i < eh->e_phnum; i++) {
        const struct elf64_phdr *ph =
            (const struct elf64_phdr *)(img + eh->e_phoff +
                                        (u64)i * eh->e_phentsize);

        if (ph->p_type != PT_LOAD)
            continue;
        {
            u64 start = ph->p_vaddr & PAGE_MASK;
            if (start < min_vaddr)
                min_vaddr = start;
        }
    }
    if (min_vaddr == ~0ull)
        return -ENOEXEC;
    if (eh->e_type == ET_DYN) {
        /* Linux ld-linux.so / musl ld are ET_DYN with link-time vaddr 0.
         * Map them at the dedicated interpreter base so AT_BASE is valid
         * and they cannot collide with the main PIE image. */
        if (min_vaddr < ELF_INTERP_BASE)
            bias = ELF_INTERP_BASE - min_vaddr;
        else
            bias = 0;
        if (min_vaddr + bias < ELF_INTERP_BASE)
            return -ENOEXEC;
    }
    for (u32 i = 0; i < eh->e_phnum; i++) {
        const struct elf64_phdr *ph =
            (const struct elf64_phdr *)(img + eh->e_phoff +
                                        (u64)i * eh->e_phentsize);

        if (ph->p_type != PT_LOAD)
            continue;
        if (eh->e_type == ET_EXEC && ph->p_vaddr < ELF_INTERP_BASE)
            return -ENOEXEC;
        if (bias + ph->p_vaddr >= USER_TOP ||
            bias + ph->p_vaddr + ph->p_memsz >= USER_TOP)
            return -ENOEXEC;
        if (!map_segment(mm, img, len, ph, bias))
            return -ENOMEM;
    }
    out->img = img;
    out->len = len;
    out->base = eh->e_type == ET_DYN ? bias : ELF_INTERP_BASE;
    out->entry = bias + eh->e_entry;
    out->phdr_addr = bias + phdr_vaddr(img, eh);
    (void)path;
    return 0;
}

static char *const elf_default_env[] = {
    "HOME=/home/root",
    "PATH=/bin:/usr/bin",
    "TERM=linux",
    "DISPLAY=:0",
    "FONTCONFIG_FILE=/mnt/etc/fonts/fonts.conf",
    "FONTCONFIG_PATH=/mnt/etc/fonts",
    "XDG_DATA_DIRS=/mnt/usr/share:/usr/share",
    "GTK_DATA_PREFIX=/mnt/usr",
    "LD_LIBRARY_PATH=/mnt/jre/lib/server:/mnt/jre/lib:/mnt/usr/lib:/usr/lib:/lib64",
    NULL,
};

static u64 build_stack(struct mm_struct *mm, u64 *pages, char *const argv[],
                       int argc, char *const envp[], int envc,
                       u64 at_phdr, u64 at_entry, u64 at_base,
                       u64 at_phnum, u64 at_bias)
{
    struct page *page;
    u8 *base;
    u64 sp;
    u64 stack_page = ELF_STACK_PAGE;
    u64 rnd = 0;
    u64 ptrs[64];
    u64 eptrs[64];
    u64 aux_tags[32];
    u64 aux_vals[32];
    u64 random_sp;
    u64 platform_sp;
    u64 execfn_sp;
    u32 rnd16[4];
    int n = argc;
    int m = 0;
    int na = 0;
    const char *execfn;
    char *const *env_list;

    if (n < 0)
        n = 0;
    if (n > 64)
        n = 64;
    if (envp && envc > 0) {
        env_list = envp;
        m = envc > 64 ? 64 : envc;
    } else {
        env_list = elf_default_env;
        while (env_list[m] && m < 64)
            m++;
    }
    random_bytes(&rnd, sizeof(rnd));
    stack_page = USER_STACK_TOP - (((rnd % ELF_STACK_RANDOM_PAGES) + 1) * PAGE_SIZE);
    sp = stack_page + PAGE_SIZE - 16;
    page = alloc_zeroed_page(MIGRATE_UNMOVABLE);
    if (!page)
        return 0;
    if (!mm_map_page(mm, stack_page, __pa(page_address(page)), PTE_WRITABLE)) {
        free_page(page);
        return 0;
    }
    if (!mm_add_vma(mm, USER_STACK_TOP - ELF_STACK_REGION, USER_STACK_TOP,
                    VM_READ | VM_WRITE | VM_USER)) {
        free_page(page);
        return 0;
    }
    base = page_address(page);
#define STACK_PUSH_BYTES(src, len, out_sp) do { \
        u64 _len_ = (len); \
        if (sp < stack_page + 1024) \
            return 0; \
        sp -= _len_; \
        memcpy(base + (sp - stack_page), (src), (usize)_len_); \
        (out_sp) = sp; \
    } while (0)
    random_bytes(rnd16, sizeof(rnd16));
    STACK_PUSH_BYTES(rnd16, sizeof(rnd16), random_sp);
    {
        static const char platform[] = "x86_64";
        STACK_PUSH_BYTES(platform, sizeof(platform), platform_sp);
    }
    execfn = (argc > 0 && argv && argv[0]) ? argv[0] : "";
    STACK_PUSH_BYTES(execfn, strlen(execfn) + 1, execfn_sp);
    for (int i = n - 1; i >= 0; i--) {
        const char *arg = argv ? argv[i] : 0;
        usize len;

        if (!arg)
            arg = "";
        len = strlen(arg) + 1;
        STACK_PUSH_BYTES(arg, len, ptrs[i]);
    }
    for (int i = m - 1; i >= 0; i--) {
        usize len = strlen(env_list[i]) + 1;
        STACK_PUSH_BYTES(env_list[i], len, eptrs[i]);
    }
#undef STACK_PUSH_BYTES
    /* Linux x86-64 process entry requires RSP % 16 == 0 and the stack
     * layout: argc, argv[], NULL, envp[], NULL, auxv[]. */
    sp &= ~0xFULL;
    if (((n + m) & 1) == 0)
        sp -= 8;
    aux_tags[na] = 3;  aux_vals[na++] = at_phdr;           /* AT_PHDR */
    aux_tags[na] = 4;  aux_vals[na++] = sizeof(struct elf64_phdr); /* AT_PHENT */
    aux_tags[na] = 5;  aux_vals[na++] = at_phnum;          /* AT_PHNUM */
    aux_tags[na] = 6;  aux_vals[na++] = PAGE_SIZE;         /* AT_PAGESZ */
    aux_tags[na] = 7;  aux_vals[na++] = at_base;           /* AT_BASE */
    aux_tags[na] = 8;  aux_vals[na++] = 0;                 /* AT_FLAGS */
    aux_tags[na] = 9;  aux_vals[na++] = at_entry;          /* AT_ENTRY */
    aux_tags[na] = 11; aux_vals[na++] = 0;                 /* AT_UID */
    aux_tags[na] = 12; aux_vals[na++] = 0;                 /* AT_EUID */
    aux_tags[na] = 13; aux_vals[na++] = 0;                 /* AT_GID */
    aux_tags[na] = 14; aux_vals[na++] = 0;                 /* AT_EGID */
    aux_tags[na] = 15; aux_vals[na++] = platform_sp;       /* AT_PLATFORM */
    aux_tags[na] = 16; aux_vals[na++] = 0;                 /* AT_HWCAP */
    aux_tags[na] = 17; aux_vals[na++] = 100;               /* AT_CLKTCK */
    aux_tags[na] = 23; aux_vals[na++] = 0;                 /* AT_SECURE */
    aux_tags[na] = 25; aux_vals[na++] = random_sp;         /* AT_RANDOM */
    aux_tags[na] = 26; aux_vals[na++] = 0;                 /* AT_HWCAP2 */
    aux_tags[na] = 31; aux_vals[na++] = execfn_sp;         /* AT_EXECFN */
    aux_tags[na] = AT_FREAX_BASE; aux_vals[na++] = at_bias;
    aux_tags[na] = 0; aux_vals[na++] = 0;                  /* AT_NULL */
    {
        u64 aux_bytes = (u64)na * 16;
        u64 *av;

        if (sp < stack_page + aux_bytes + 512 ||
            sp - aux_bytes - 8 < stack_page + 512 ||
            sp - aux_bytes - 8 - (u64)m * 8 < stack_page ||
            sp - aux_bytes - 8 - (u64)m * 8 - (u64)(n + 1) * 8 - 8 < stack_page)
            return 0;
        sp -= aux_bytes;
        av = (u64 *)(base + (sp - stack_page));
        for (int i = 0; i < na; i++) {
            av[i * 2] = aux_tags[i];
            av[i * 2 + 1] = aux_vals[i];
        }
    }
    sp -= 8;
    *(u64 *)(base + (sp - stack_page)) = 0;        /* envp NULL */
    sp -= (u64)m * 8;
    for (int i = 0; i < m; i++)
        *(u64 *)(base + (sp - stack_page) + (u64)i * 8) = eptrs[i];
    sp -= (u64)(n + 1) * 8;
    for (int i = 0; i < n; i++)
        *(u64 *)(base + (sp - stack_page) + (u64)i * 8) = ptrs[i];
    *(u64 *)(base + (sp - stack_page) + (u64)n * 8) = 0; /* argv NULL */
    sp -= 8;
    *(u64 *)(base + (sp - stack_page)) = (u64)n;
    *pages = 1;
    return sp;
}
static int elf_image_ready(struct mm_struct *mm, u64 entry, u64 stack)
{
    u64 *pte;

    if (!mm_find_vma(mm, entry & PAGE_MASK))
        return -ENOEXEC;
    pte = mm_walk_pte(mm, (stack - 1) & PAGE_MASK);
    if (!pte || !(*pte & PTE_PRESENT))
        return -ENOEXEC;
    return 0;
}

int elf_is_linux_image(const void *image, usize len)
{
    const struct elf64_ehdr *eh = image;

    if (!image || len < sizeof(*eh) || *(const u32 *)eh->e_ident != ELF_MAGIC ||
        eh->e_ident[4] != 2 || eh->e_machine != EM_X86_64)
        return 0;
    if (eh->e_ident[7] == 3)
        return 1;
    if (!eh->e_phnum || eh->e_phentsize != sizeof(struct elf64_phdr) ||
        eh->e_phoff + (u64)eh->e_phnum * eh->e_phentsize > len)
        return 0;
    for (u32 i = 0; i < eh->e_phnum; i++) {
        const struct elf64_phdr *ph =
            (const struct elf64_phdr *)((const u8 *)image + eh->e_phoff +
                                        (u64)i * eh->e_phentsize);

        if (ph->p_type == 0x6474e551u || ph->p_type == 0x6474e552u ||
            ph->p_type == 0x6474e553u)
            return 1;
        if (ph->p_type == PT_INTERP && ph->p_filesz &&
            ph->p_offset + ph->p_filesz <= len) {
            const char *ip = (const char *)image + ph->p_offset;
            char ibuf[96];
            usize ilen = ph->p_filesz < sizeof(ibuf) - 1 ?
                         (usize)ph->p_filesz : sizeof(ibuf) - 1;

            memcpy(ibuf, ip, ilen);
            ibuf[ilen] = 0;
            if (strstr(ibuf, "ld-linux") || strstr(ibuf, "ld-musl") ||
                strstr(ibuf, "/lib64/"))
                return 1;
        }
    }
    return 0;
}


/* Streamed/segmented ELF loader used for large Linux binaries (for example
 * Electron/Chromium/QQ) that cannot be buffered whole in kmalloc.  File-backed
 * read-only/executable segments are mapped lazily through the file page cache
 * just like mmap(MAP_PRIVATE), so child process execs share pages instead of
 * reloading hundreds of megabytes. */
static bool elf_read_at(int fd, u64 off, void *dst, usize len)
{
    u8 *out = dst;

    if (fs_lseek(fd, (long)off, 0) < 0)
        return false;
    while (len) {
        int n = fs_read(fd, out, len);

        if (n <= 0)
            return false;
        out += n;
        len -= (usize)n;
    }
    return true;
}

static bool map_segment_file_eager(struct mm_struct *mm, int fd, u64 fsize,
                                   const u8 *hdr, usize hdr_len,
                                   const struct elf64_phdr *ph, u64 bias,
                                   u8 *cache, usize cache_cap)
{
    u64 link = ph->p_vaddr & PAGE_MASK;
    u64 start = bias + link;
    u64 end = bias + ((ph->p_vaddr + ph->p_memsz + PAGE_SIZE - 1) & PAGE_MASK);
    u64 adjust = ph->p_vaddr - link;
    u64 flags = seg_flags(ph->p_flags);
    u64 file_end = adjust + ph->p_filesz;
    u64 cache_off = 0;
    u64 cache_len = 0;

    (void)hdr;
    (void)hdr_len;
    if (end <= start)
        return true;
    for (u64 va = start; va < end; va += PAGE_SIZE) {
        struct page *page = alloc_zeroed_page(MIGRATE_UNMOVABLE);
        u64 seg = va - start;
        u64 copy_start = seg > adjust ? seg : adjust;
        u64 copy_end = seg + PAGE_SIZE;
        usize n = 0;

        if (!page)
            return false;
        if (copy_end > file_end)
            copy_end = file_end;
        if (copy_end > copy_start)
            n = (usize)(copy_end - copy_start);
        if (n) {
            u64 dst_off = copy_start - seg;
            u64 src_off = ph->p_offset + (copy_start - adjust);
            u8 *dst = (u8 *)page_address(page) + dst_off;

            while (n) {
                u64 avail;
                usize take;

                if (!cache_len ||
                    src_off < cache_off ||
                    src_off >= cache_off + cache_len) {
                    u64 want = fsize - src_off;

                    if (want > cache_cap)
                        want = cache_cap;
                    if (!want || !elf_read_at(fd, src_off, cache, (usize)want)) {
                        pr_err("elfmap: read fail src=%lx want=%lx total=%lx\n",
                               src_off, want, fsize);
                        free_page(page);
                        return false;
                    }
                    cache_off = src_off;
                    cache_len = want;
                }
                avail = cache_off + cache_len - src_off;
                take = avail < n ? (usize)avail : n;
                memcpy(dst, cache + (src_off - cache_off), take);
                dst += take;
                src_off += take;
                n -= take;
            }
        }
        if (!mm_map_page(mm, va, __pa(page_address(page)), flags)) {
            free_page(page);
            return false;
        }
    }
    return mm_add_vma(mm, start, end, vma_flags(ph->p_flags));
}

static bool map_segment_file(struct mm_struct *mm, int fd, u64 fsize,
                             const char *path, const u8 *hdr, usize hdr_len,
                             const struct elf64_phdr *ph, u64 bias,
                             u8 *cache, usize cache_cap)
{
    (void)path;
    if (ph->p_offset + ph->p_filesz > fsize) {
        pr_err("elfmap: bad ph type=%u off=%lx filesz=%lx fsize=%lx\n",
               ph->p_type, (u64)ph->p_offset, (u64)ph->p_filesz, fsize);
        return false;
    }
    return map_segment_file_eager(mm, fd, fsize, hdr, hdr_len, ph, bias,
                                  cache, cache_cap);
}

int elf_load_path_args(struct mm_struct *mm, const char *path, u64 fsize,
                       u64 *entry_out, u64 *stack_out,
                       char *const argv[], int argc,
                       char *const envp[], int envc)
{
    struct elf64_ehdr *eh;
    u8 *hdr = NULL;
    const u8 *img;
    u64 hdr_len;
    u64 bias = 0;
    u64 extent = 0;
    u64 image_end = 0;
    u64 stack;
    u64 pages = 0;
    u8 *cache = NULL;
    usize cache_cap = 64 * 1024;
    int fd;
    int ret = -ENOEXEC;

    if (!mm || !path || !fsize || fsize > FS_FILE_MAX)
        return -ENOEXEC;
    fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0)
        return -ENOENT;
    hdr_len = fsize < 16384 ? fsize : 16384;
    hdr = kmalloc((usize)hdr_len);
    if (!hdr) {
        fs_close(fd);
        return -ENOMEM;
    }
    if (!elf_read_at(fd, 0, hdr, (usize)hdr_len)) {
        pr_err("elf_file: hdr read fail path=%s len=%lu\n", path, hdr_len);
        ret = -ENOEXEC;
        goto out;
    }
    eh = (struct elf64_ehdr *)hdr;
    img = hdr;
    if (hdr_len < sizeof(*eh) || *(const u32 *)eh->e_ident != ELF_MAGIC ||
        eh->e_ident[4] != 2 || eh->e_machine != EM_X86_64 ||
        (eh->e_type != ET_EXEC && eh->e_type != ET_DYN) ||
        eh->e_phnum == 0 || eh->e_phentsize != sizeof(struct elf64_phdr) ||
        eh->e_phoff + (u64)eh->e_phnum * eh->e_phentsize > hdr_len) {
        pr_err("elf_file: header invalid mag=%x cls=%u type=%u mach=%u phnum=%u phoff=%lx hlen=%lu\n",
               *(const u32 *)eh->e_ident, eh->e_ident[4], eh->e_type,
               eh->e_machine, eh->e_phnum, (u64)eh->e_phoff, hdr_len);
        ret = -ENOEXEC;
        goto out;
    }
    cache = kmalloc(cache_cap);
    if (!cache) {
        pr_err("elf_file: cache alloc fail cap=%lu\n", (u64)cache_cap);
        ret = -ENOMEM;
        goto out;
    }
    if (eh->e_type == ET_DYN) {
        extent = pie_extent(img, eh);
        bias = choose_pie_bias(mm, extent);
        if (!bias) {
            ret = -ENOMEM;
            goto out;
        }
    }
    for (u32 i = 0; i < eh->e_phnum; i++) {
        const struct elf64_phdr *ph =
            (const struct elf64_phdr *)(img + eh->e_phoff +
                                        (u64)i * eh->e_phentsize);
        u64 seg_end;

        if (ph->p_type != PT_LOAD)
            continue;
        seg_end = bias + ph->p_vaddr + ph->p_memsz;
        if (seg_end >= USER_TOP ||
            !map_segment_file(mm, fd, fsize, path, hdr, (usize)hdr_len, ph,
                              bias, cache, cache_cap)) {
            pr_err("elf_file: map seg %u bias=%lx vaddr=%lx memsz=%lx failed\n",
                   i, bias, (u64)ph->p_vaddr, (u64)ph->p_memsz);
            ret = -ENOMEM;
            goto out;
        }
        if (seg_end > image_end)
            image_end = seg_end;
    }
    mm->brk_start = (image_end + PAGE_SIZE - 1) & PAGE_MASK;
    mm->brk_end = mm->brk_start;
    {
        char interp[256];
        bool have_interp = false;

        for (u32 i = 0; i < eh->e_phnum; i++) {
            const struct elf64_phdr *ph =
                (const struct elf64_phdr *)(img + eh->e_phoff +
                                            (u64)i * eh->e_phentsize);

            if (ph->p_type == PT_INTERP && ph->p_filesz &&
                ph->p_filesz < sizeof(interp) &&
                ph->p_offset + ph->p_filesz <= fsize) {
                if (!elf_read_at(fd, ph->p_offset, interp,
                                 (usize)ph->p_filesz)) {
                    ret = -ENOEXEC;
                    goto out;
                }
                interp[ph->p_filesz] = 0;
                have_interp = true;
                break;
            }
        }
        if (have_interp && interp[0] == '/') {
            struct interp_info ii;
            usize isize = 0;
            u32 iftype = 0;
            u8 *iimg;
            int ifd;
            int got;

            if (fs_stat(interp, &isize, &iftype) != 0 || isize == 0 ||
                isize > FS_FILE_MAX) {
                ret = -ENOENT;
                goto out;
            }
            ifd = fs_open(interp, FS_O_RDONLY);
            if (ifd < 0) {
                ret = -ENOENT;
                goto out;
            }
            iimg = kmalloc(isize);
            if (!iimg) {
                fs_close(ifd);
                ret = -ENOMEM;
                goto out;
            }
            got = 0;
            while ((usize)got < isize) {
                int n = fs_read(ifd, iimg + got, isize - (usize)got);

                if (n <= 0)
                    break;
                got += n;
            }
            fs_close(ifd);
            if (got <= 0 ||
                load_interp(mm, iimg, (usize)got, interp, &ii) != 0) {
                kfree(iimg);
                ret = -ENOEXEC;
                goto out;
            }
            kfree(iimg);
            stack = build_stack(mm, &pages, argv, argc, envp, envc,
                                bias + phdr_vaddr(img, eh),
                                bias + eh->e_entry, ii.base, eh->e_phnum, bias);
            if (!stack) {
                ret = -ENOMEM;
                goto out;
            }
            *entry_out = ii.entry;
            *stack_out = stack;
            ret = elf_image_ready(mm, ii.entry, stack);
            goto out;
        }
    }
    stack = build_stack(mm, &pages, argv, argc, envp, envc,
                        bias + phdr_vaddr(img, eh),
                        bias + eh->e_entry, 0, eh->e_phnum, bias);
    if (!stack) {
        ret = -ENOMEM;
        goto out;
    }
    *entry_out = bias + eh->e_entry;
    *stack_out = stack;
    ret = elf_image_ready(mm, bias + eh->e_entry, stack);
out:
    if (cache)
        kfree(cache);
    if (hdr)
        kfree(hdr);
    fs_close(fd);
    return ret;
}

int elf_load_args(struct mm_struct *mm, const void *image, usize len,
                  u64 *entry_out, u64 *stack_out, char *const argv[], int argc,
                  char *const envp[], int envc)
{
    const struct elf64_ehdr *eh = image;
    const u8 *img = image;
    u64 stack;
    u64 pages = 0;
    u64 bias = 0;
    u64 extent = 0;
    u64 image_end = 0;

    if (!mm || !image || len < sizeof(*eh))
        return -ENOEXEC;
    if (*(const u32 *)eh->e_ident != ELF_MAGIC)
        return -ENOEXEC;
    if (eh->e_ident[4] != 2 || eh->e_machine != EM_X86_64)
        return -ENOEXEC;
    if (eh->e_type != ET_EXEC && eh->e_type != ET_DYN)
        return -ENOEXEC;
    if (eh->e_phnum == 0 || eh->e_phentsize != sizeof(struct elf64_phdr))
        return -ENOEXEC;
    if (eh->e_phoff + (u64)eh->e_phnum * eh->e_phentsize > len)
        return -ENOEXEC;
    if (eh->e_type == ET_DYN) {
        extent = pie_extent(img, eh);
        bias = choose_pie_bias(mm, extent);
        if (!bias)
            return -ENOMEM;
    }
    for (u32 i = 0; i < eh->e_phnum; i++) {
        const struct elf64_phdr *ph =
            (const struct elf64_phdr *)(img + eh->e_phoff +
                                        (u64)i * eh->e_phentsize);

        if (ph->p_type != PT_LOAD)
            continue;
        u64 seg_end = bias + ph->p_vaddr + ph->p_memsz;

        if (seg_end >= USER_TOP)
            return -ENOEXEC;
        if (!map_segment(mm, img, len, ph, bias))
            return -ENOMEM;
        if (seg_end > image_end)
            image_end = seg_end;
    }
    mm->brk_start = (image_end + PAGE_SIZE - 1) & PAGE_MASK;
    mm->brk_end = mm->brk_start;
    {
        const char *interp = NULL;

        for (u32 i = 0; i < eh->e_phnum; i++) {
            const struct elf64_phdr *ph =
                (const struct elf64_phdr *)(img + eh->e_phoff +
                                            (u64)i * eh->e_phentsize);

            if (ph->p_type == PT_INTERP && ph->p_filesz) {
                interp = (const char *)img + ph->p_offset;
                break;
            }
        }
        if (interp && interp[0] == '/') {
            struct interp_info ii;
            usize size = 0;
            u32 ftype = 0;
            u8 *iimg;
            int fd;
            int ret;

            if (fs_stat(interp, &size, &ftype) != 0 || size == 0 ||
                size > FS_FILE_MAX)
                return -ENOENT;
            fd = fs_open(interp, FS_O_RDONLY);
            if (fd < 0)
                return -ENOENT;
            iimg = kmalloc(size);
            if (!iimg) {
                fs_close(fd);
                return -ENOMEM;
            }
            ret = fs_read(fd, iimg, size);
            fs_close(fd);
            if (ret <= 0) {
                kfree(iimg);
                return -ENOEXEC;
            }
            if (load_interp(mm, iimg, (usize)ret, interp, &ii) != 0) {
                kfree(iimg);
                return -ENOEXEC;
            }
            stack = build_stack(mm, &pages, argv, argc, envp, envc,
                                bias + phdr_vaddr(img, eh),
                                bias + eh->e_entry, ii.base, eh->e_phnum, bias);
            if (!stack)
                return -ENOMEM;
            *entry_out = ii.entry;
            *stack_out = stack;
            return elf_image_ready(mm, ii.entry, stack);
        }
    }
    stack = build_stack(mm, &pages, argv, argc, envp, envc,
                        bias + phdr_vaddr(img, eh),
                        bias + eh->e_entry, 0, eh->e_phnum, bias);
    if (!stack)
        return -ENOMEM;
    *entry_out = bias + eh->e_entry;
    *stack_out = stack;
    return elf_image_ready(mm, bias + eh->e_entry, stack);
}

int elf_load(struct mm_struct *mm, const void *image, usize len,
             u64 *entry_out, u64 *stack_out)
{
    return elf_load_args(mm, image, len, entry_out, stack_out, NULL, 0,
                         NULL, 0);
}
