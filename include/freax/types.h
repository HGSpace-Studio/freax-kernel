#ifndef FREAX_TYPES_H
#define FREAX_TYPES_H

#include <freax/kconfig.h>

typedef unsigned char       u8;
typedef unsigned short      u16;
typedef unsigned int        u32;
typedef unsigned long       u64;
typedef signed char         s8;
typedef signed short        s16;
typedef signed int          s32;
typedef signed long         s64;

typedef u64 usize;
typedef s64 ssize;
typedef unsigned long uintptr_t;
typedef signed long intptr_t;
typedef u64 phys_addr_t;
typedef u64 virt_addr_t;

typedef u32 pgoff_t;
typedef s32 pid_t;
typedef u32 uid_t;
typedef u32 gid_t;
typedef u32 mode_t;
typedef s64 loff_t;
typedef s64 time64_t;

#ifdef __cplusplus
#ifndef NULL
#define NULL nullptr
#endif
#else
typedef _Bool bool;

#define true  1
#define false 0

#define NULL ((void *)0)
#endif

#define U8_MAX   0xFFu
#define U16_MAX  0xFFFFu
#define U32_MAX  0xFFFFFFFFu
#define U64_MAX  0xFFFFFFFFFFFFFFFFull

#define S8_MAX   0x7F
#define S16_MAX  0x7FFF
#define S32_MAX  0x7FFFFFFF
#define S64_MAX  0x7FFFFFFFFFFFFFFFll

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define ALIGN(x, a)   (((x) + ((a) - 1)) & ~((a) - 1))
#define ALIGN_DOWN(x, a) ((x) & ~((a) - 1))
#define IS_ALIGNED(x, a) (((x) & ((a) - 1)) == 0)
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define BIT(n) (1ull << (n))
#define BITS_PER_LONG 64

#define container_of(ptr, type, member) \
    ((type *)((char *)(ptr) - __builtin_offsetof(type, member)))

#define offsetof(type, member) __builtin_offsetof(type, member)

#endif
