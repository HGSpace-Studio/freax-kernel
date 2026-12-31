#ifndef ASM_IO_H
#define ASM_IO_H

#include <freax/types.h>

static inline void outb(u16 port, u8 value)
{
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port) : "memory");
}

static inline void outw(u16 port, u16 value)
{
    __asm__ volatile("outw %0, %1" : : "a"(value), "Nd"(port) : "memory");
}

static inline void outl(u16 port, u32 value)
{
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port) : "memory");
}

static inline u8 inb(u16 port)
{
    u8 v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port) : "memory");
    return v;
}

static inline void io_wait(void)
{
    __asm__ volatile("outb %%al, $0x80" : : "a"(0) : "memory");
}

static inline u16 inw(u16 port)
{
    u16 v;
    __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(port) : "memory");
    return v;
}

static inline u32 inl(u16 port)
{
    u32 v;
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port) : "memory");
    return v;
}

static inline void io_delay(void)
{
    outb(0x80, 0);
}

static inline void mmio_write32(u64 addr, u32 value)
{
    *(volatile u32 *)(u64)addr = value;
}

static inline u32 mmio_read32(u64 addr)
{
    return *(volatile u32 *)(u64)addr;
}

static inline void mmio_write16(u64 addr, u16 value)
{
    *(volatile u16 *)(u64)addr = value;
}

static inline u16 mmio_read16(u64 addr)
{
    return *(volatile u16 *)(u64)addr;
}

static inline void mmio_write8(u64 addr, u8 value)
{
    *(volatile u8 *)(u64)addr = value;
}

static inline u8 mmio_read8(u64 addr)
{
    return *(volatile u8 *)(u64)addr;
}

#endif
