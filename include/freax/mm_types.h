#ifndef FREAX_MM_TYPES_H
#define FREAX_MM_TYPES_H

#include <freax/types.h>
#include <freax/list.h>

#define VM_READ   0x01u
#define VM_WRITE  0x02u
#define VM_EXEC   0x04u
#define VM_USER   0x08u
#define VM_FILE   0x10u
#define VM_SHARED 0x20u
#define VM_ANON   0x40u
#define VM_LOCKED 0x80u
#define VM_PATH_MAX 256u

struct vm_area {
    u64 start;
    u64 end;
    u32 flags;
    u64 file_offset;
    void *file_inode;
    char file[VM_PATH_MAX];
    struct list_head node;
};

#define USER_PML4_ENTRIES 256

struct mm_struct {
    u64 pml4_phys;
    u32 refcount;
    u64 nr_pages;
    u64 max_pages;
    u64 brk_start;
    u64 brk_end;
    struct list_head vmas;
    struct list_head node;
};

void mm_arch_init(void);
void mm_lock(void);
void mm_unlock(void);
struct mm_struct *mm_create(void);
struct mm_struct *mm_test_create_struct_alloc_failure(bool *root_allocated);
void mm_destroy(struct mm_struct *mm);
void mm_put(struct mm_struct *mm);
void mm_switch(struct mm_struct *mm);
u64 mm_switch_count(void);
bool mm_map_page(struct mm_struct *mm, u64 va, u64 pa, u64 flags);
struct mm_struct *mm_kernel(void);
bool mm_share_ok(const struct mm_struct *mm);
struct mm_struct *mm_fork(struct mm_struct *parent);
bool mm_test_fork_parent_protection(struct mm_struct *parent, u32 fail_after);
void mm_release_user(struct mm_struct *mm);
u64 *mm_walk_pte(struct mm_struct *mm, u64 va);
u64 mm_leaf_flags(const struct mm_struct *mm, u64 va);
bool mm_add_vma(struct mm_struct *mm, u64 start, u64 end, u32 flags);
bool mm_add_file_vma(struct mm_struct *mm, u64 start, u64 end, u32 flags,
                     const char *file, u64 offset, void *inode);
u64 mm_mmap_file(struct mm_struct *mm, const char *file, u64 offset, u64 len,
                 u32 prot, u64 flags);
u64 mm_mmap_file_at(struct mm_struct *mm, u64 addr, const char *file,
                    u64 offset, u64 len, u32 prot, u64 flags, void *inode);
bool mm_file_read_page(const struct vm_area *vma, u64 va, void *buf);
bool mm_file_read_range(const struct vm_area *vma, u64 va, void *buf, usize len);
bool mm_prefault_file(struct mm_struct *mm, const char *path);
bool mm_file_write_page(const struct vm_area *vma, u64 va, const void *buf);
int mm_msync(struct mm_struct *mm, u64 addr, u64 len, u32 flags);
int mm_madvise(struct mm_struct *mm, u64 addr, u64 len, int advice);
int mm_mlock(struct mm_struct *mm, u64 addr, u64 len);
int mm_munlock(struct mm_struct *mm, u64 addr, u64 len);
int mm_mlockall(struct mm_struct *mm);
int mm_munlockall(struct mm_struct *mm);
int mm_mincore(struct mm_struct *mm, u64 addr, u64 len, u8 *vec);
u64 mm_mremap(struct mm_struct *mm, u64 old_addr, u64 old_len, u64 new_len,
              u64 flags, u64 new_addr);
const struct vm_area *mm_find_vma(const struct mm_struct *mm, u64 va);
u64 mm_user_pages(const struct mm_struct *mm);
void mm_set_max_pages(struct mm_struct *mm, u64 pages);
u64 mm_page_count(const struct mm_struct *mm);
u64 mm_mmap(struct mm_struct *mm, u64 addr, u64 len, u32 prot, u64 flags);
void mm_debug_vma_near(struct mm_struct *mm, u64 va);
int mm_munmap(struct mm_struct *mm, u64 addr, u64 len);
int mm_mprotect(struct mm_struct *mm, u64 addr, u64 len, u32 prot);
void mm_free_range(struct mm_struct *mm, u64 start, u64 end);
u64 mm_brk(struct mm_struct *mm, u64 new_end);

#endif
