// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <uacpi/types.h>

extern "C" {
int printk(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int snprintf(char *buf, size_t size, const char *fmt, ...);
void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
void *memchr(const void *s, int c, size_t n);
uint64_t time_uptime_ns(void);
void sched_sleep_ms(uint64_t ms);
void *kthread_create(const char *name, void (*fn)(void *), void *arg);
void *acpi_host_malloc(size_t size);
void *acpi_host_calloc(size_t count, size_t size);
void  acpi_host_free(void *ptr);
bool  acpi_aml_owns_global_lock(void);
}

#define write_serial_fmt(...) printk(__VA_ARGS__)
#define write_serial_string(s) printk("%s", (s))
#define malloc acpi_host_malloc
#define calloc acpi_host_calloc
#define free acpi_host_free

static inline uint64_t nanoTime(void)
{
    return time_uptime_ns();
}

static inline void scheduler_sleep_ns(uint64_t ns)
{
    uint64_t ms = (ns + 999999ull) / 1000000ull;
    sched_sleep_ms(ms ? ms : 1);
}

static inline int64_t create_kernel_thread(void *fn, void *arg, char *name, void *unused)
{
    (void)unused;
    return kthread_create(name, (void (*)(void *))fn, arg) ? 1 : -1;
}

static inline uint64_t get_rflags(void)
{
    uint64_t flags;
    __asm__ volatile("pushfq; pop %0" : "=r"(flags) :: "memory");
    return flags;
}

static inline uint64_t rdmsr(uint32_t msr)
{
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

struct acpi_simple_spin { volatile uint32_t locked; };
#define spin_t struct acpi_simple_spin
#define SPIN_INIT { 0 }
static inline void spin_lock(volatile struct acpi_simple_spin *lock)
{
    while (__atomic_test_and_set(&lock->locked, __ATOMIC_ACQUIRE))
        __asm__ volatile("pause");
}
static inline void spin_unlock(volatile struct acpi_simple_spin *lock)
{
    __atomic_clear(&lock->locked, __ATOMIC_RELEASE);
}

bool acpi_host_rsdp_available(void);
bool            acpi_host_start(void);
bool            acpi_host_task_context();
bool            acpi_host_quiesce();
bool            acpi_host_firmware_failed();
uacpi_status    acpi_ec_install_early();
uacpi_status    acpi_ec_install_namespace();
void            acpi_ec_enable_queries(bool enabled);
void            acpi_ec_poll_queries();
