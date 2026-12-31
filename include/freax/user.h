#ifndef FREAX_USER_H
#define FREAX_USER_H

#include <freax/types.h>
#include <uapi/freax/syscall.h>

struct pt_regs;

/* 契约（用户地址空间）：代码页与栈页由单页 PTE 映射，二者都在内核 PML4 的
 * 低位区，因此任务切换不需要换 CR3；[0x401000, 0x7FF000) 是未映射的空洞，
 * 内核必须按页边界校验用户指针，不能只比较区间两端。
 */
#define USER_CODE_BASE  0x400000ull
#define USER_PAGE_SIZE  4096ull
#define USER_STACK_BASE 0x3FFFF000ull
#define USER_STACK_TOP  (USER_STACK_BASE + USER_PAGE_SIZE)
/* Full x86-64 lower canonical half: Linux ELF/glibc/JVM reserve large
 * mappings above 1 GiB (e.g. HotSpot heap reservations at 0x3..0x20_00000000). */
#define USER_TOP        0x0000800000000000ull

int user_spawn_hello(void);
void user_init(void);
void user_enter_ring3(u64 rip, u64 rsp) __attribute__((noreturn));
void user_enter_ring3_regs(void *frame) __attribute__((noreturn));
int user_fork_current(void *frame);
int user_fork_current_ex(void *frame, u64 flags, u64 ptid, u64 ctid);
int user_clone_current(void *frame, u64 flags, u64 stack, u64 tls, u64 ptid, u64 ctid);
int user_exec_path(const char *path);
int user_exec_path_args(const char *path, char *const argv[], int argc);
int user_exec_path_env(const char *path, char *const argv[], int argc,
                       char *const envp[], int envc);
void user_fault_terminate(struct pt_regs *regs, u64 va) __attribute__((noreturn));
struct mm_struct;
int elf_is_linux_image(const void *image, usize len);
int elf_load(struct mm_struct *mm, const void *image, usize len,
             u64 *entry_out, u64 *stack_out);
int elf_load_args(struct mm_struct *mm, const void *image, usize len,
                  u64 *entry_out, u64 *stack_out, char *const argv[], int argc,
                  char *const envp[], int envc);
int elf_load_path_args(struct mm_struct *mm, const char *path, u64 size,
                       u64 *entry_out, u64 *stack_out,
                       char *const argv[], int argc,
                       char *const envp[], int envc);

#endif
