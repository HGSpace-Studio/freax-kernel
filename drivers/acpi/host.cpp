// SPDX-License-Identifier: Apache-2.0
// Freax kernel API glue for uACPI, adapted from the OpenXJ380 ACPI host.
#include "platform.h"

extern "C" {
#include <freax/types.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <boot.h>
}

#include <stddef.h>
#include <stdint.h>
#include <uacpi/kernel_api.h>
#include <uacpi/uacpi.h>

extern "C" {
struct task;
struct task *sched_current(void);
void *kmalloc(usize size);
void *kzalloc(usize size);
void kfree(void *ptr);
u64 paging_phys_limit(void);
u32 pci_config_read32(u8 bus, u8 slot, u8 func, u16 off);
u16 pci_config_read16(u8 bus, u8 slot, u8 func, u16 off);
u8 pci_config_read8(u8 bus, u8 slot, u8 func, u16 off);
void pci_config_write32(u8 bus, u8 slot, u8 func, u16 off, u32 val);
void pci_config_write16(u8 bus, u8 slot, u8 func, u16 off, u16 val);
int printk(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
const void *boot_find_tag(u32 type);
}

#define DIRECT_MAP_BASE_FREAX 0xFFFF800000000000ull

extern "C" void *acpi_host_malloc(size_t size)
{
    return kmalloc(size ? (usize)size : 1);
}

extern "C" void *acpi_host_calloc(size_t count, size_t size)
{
    if (count && size > (size_t)-1 / count)
        return nullptr;
    usize total = (usize)(count * size);
    return kzalloc(total ? total : 1);
}

extern "C" void acpi_host_free(void *ptr)
{
    kfree(ptr);
}

namespace {

struct HostSpin {
    uint8_t held;
};

struct HostSemaphore {
    uint32_t units;
};

struct IoRange {
    uint32_t base, length;
};

struct PciHandle {
    u8 bus, slot, func;
};

struct WorkItem {
    WorkItem *next;
    uacpi_work_handler handler;
    uacpi_handle context;
};

static uint64_t rsdp_address;
static HostSpin work_lock{}, sci_lock{};
static WorkItem *work_head, *work_tail;
static uint32_t work_active, sci_active, quiesced;
static uint32_t firmware_failed;
static uacpi_interrupt_handler sci_handler;
static uacpi_handle sci_context;

static uint64_t get_flags(void)
{
    uint64_t flags;

    __asm__ volatile("pushfq; pop %0" : "=r"(flags) :: "memory");
    return flags;
}

static uint64_t lock(HostSpin *spin)
{
    uint64_t flags = get_flags();

    __asm__ volatile("cli" ::: "memory");
    while (__atomic_test_and_set(&spin->held, __ATOMIC_ACQUIRE))
        __asm__ volatile("pause");
    return flags;
}

static void unlock(HostSpin *spin, uint64_t flags)
{
    __atomic_clear(&spin->held, __ATOMIC_RELEASE);
    __asm__ volatile("push %0; popfq" : : "r"(flags) : "memory", "cc");
}

static inline u8 host_inb(u16 port)
{
    u8 value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port) : "memory");
    return value;
}

static inline u16 host_inw(u16 port)
{
    u16 value;
    __asm__ volatile("inw %1, %0" : "=a"(value) : "Nd"(port) : "memory");
    return value;
}

static inline u32 host_inl(u16 port)
{
    u32 value;
    __asm__ volatile("inl %1, %0" : "=a"(value) : "Nd"(port) : "memory");
    return value;
}

static inline void host_outb(u16 port, u8 value)
{
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port) : "memory");
}

static inline void host_outw(u16 port, u16 value)
{
    __asm__ volatile("outw %0, %1" : : "a"(value), "Nd"(port) : "memory");
}

static inline void host_outl(u16 port, u32 value)
{
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port) : "memory");
}

static void *mapped_physical(uint64_t address, size_t bytes)
{
    u64 limit = paging_phys_limit();

    if (!bytes || !address || address >= limit || bytes > limit - address)
        return nullptr;
    return (void *)(DIRECT_MAP_BASE_FREAX + address);
}

static void sci_worker(void *)
{
    for (;;) {
        uint64_t flags = lock(&sci_lock);
        uacpi_interrupt_handler handler = sci_handler;
        uacpi_handle context = sci_context;
        bool active = !__atomic_load_n(&quiesced, __ATOMIC_ACQUIRE) ||
                      __atomic_load_n(&work_active, __ATOMIC_ACQUIRE);

        if (active)
            __atomic_add_fetch(&sci_active, 1, __ATOMIC_ACQ_REL);
        unlock(&sci_lock, flags);
        if (active) {
            if (handler)
                handler(context);
            acpi_ec_poll_queries();
            __atomic_sub_fetch(&sci_active, 1, __ATOMIC_RELEASE);
        }
        sched_sleep_ms(2);
    }
}

static void work_worker(void *)
{
    for (;;) {
        uint64_t flags = lock(&work_lock);
        WorkItem *item = work_head;
        uacpi_work_handler handler = nullptr;
        uacpi_handle context = nullptr;

        if (item) {
            work_head = item->next;
            if (!work_head)
                work_tail = nullptr;
            handler = item->handler;
            context = item->context;
        }
        unlock(&work_lock, flags);
        if (handler) {
            handler(context);
            __atomic_sub_fetch(&work_active, 1, __ATOMIC_RELEASE);
        } else {
            sched_sleep_ms(1);
        }
    }
}

static bool io_access(uacpi_handle handle, size_t offset, unsigned bytes,
                      uint16_t *port)
{
    IoRange *range = (IoRange *)handle;

    if (!range || offset > range->length || bytes > range->length - offset)
        return false;
    *port = (uint16_t)(range->base + offset);
    return true;
}

} // namespace

bool acpi_host_rsdp_available(void)
{
    const struct freax_tag_u64 *tag =
        (const struct freax_tag_u64 *)boot_find_tag(FREAX_TAG_ACPI_RSDP);

    return tag && tag->value != 0;
}

bool acpi_host_task_context()
{
    uint64_t flags = get_flags();

    return sched_current() != nullptr && (flags & 0x200ull) != 0;
}

bool acpi_host_firmware_failed()
{
    return __atomic_load_n(&firmware_failed, __ATOMIC_ACQUIRE) != 0;
}

bool acpi_host_start(void)
{
    const struct freax_tag_u64 *tag =
        (const struct freax_tag_u64 *)boot_find_tag(FREAX_TAG_ACPI_RSDP);

    if (!tag || !tag->value)
        return false;
    rsdp_address = tag->value;
    if (!kthread_create("acpi-sci", sci_worker, nullptr))
        return false;
    return kthread_create("acpi-work", work_worker, nullptr) != nullptr;
}

bool acpi_host_quiesce()
{
    uint64_t start = time_uptime_ns();

    __atomic_store_n(&quiesced, 1, __ATOMIC_RELEASE);
    for (;;) {
        uint64_t flags = lock(&sci_lock);
        bool idle = !__atomic_load_n(&sci_active, __ATOMIC_ACQUIRE) &&
                    !__atomic_load_n(&work_active, __ATOMIC_ACQUIRE);

        unlock(&sci_lock, flags);
        if (idle)
            return true;
        uint64_t now = time_uptime_ns();
        if (now < start || now - start >= 10000000000ull)
            return false;
        sched_sleep_ms(1);
    }
}

extern "C" {

uacpi_status uacpi_kernel_get_rsdp(uacpi_phys_addr *out)
{
    if (!out || !rsdp_address)
        return UACPI_STATUS_NOT_FOUND;
    *out = rsdp_address;
    return UACPI_STATUS_OK;
}

void *uacpi_kernel_map(uacpi_phys_addr address, uacpi_size length)
{
    void *mapped = mapped_physical(address, length);

    return mapped ? mapped : UACPI_MAP_FAILED;
}

void uacpi_kernel_unmap(void *, uacpi_size)
{
}

void uacpi_kernel_log(uacpi_log_level, const uacpi_char *message)
{
    printk("%s", message);
}

void *uacpi_kernel_alloc(uacpi_size bytes)
{
    return acpi_host_malloc(bytes);
}

void *uacpi_kernel_alloc_zeroed(uacpi_size bytes)
{
    return acpi_host_calloc(1, bytes);
}

void uacpi_kernel_free(void *pointer)
{
    acpi_host_free(pointer);
}

uacpi_u64 uacpi_kernel_get_nanoseconds_since_boot(void)
{
    return time_uptime_ns();
}

void uacpi_kernel_stall(uacpi_u8 usec)
{
    uint64_t start = time_uptime_ns();

    for (unsigned i = 0; i != 1000000; ++i) {
        uint64_t now = time_uptime_ns();
        if (now < start || now - start >= (uint64_t)usec * 1000)
            return;
        __asm__ volatile("pause");
    }
}

void uacpi_kernel_sleep(uacpi_u64 milliseconds)
{
    while (milliseconds) {
        uint64_t slice = milliseconds > 1000 ? 1000 : milliseconds;

        sched_sleep_ms(slice);
        milliseconds -= slice;
    }
}

uacpi_handle uacpi_kernel_create_semaphore(uacpi_u32 units)
{
    HostSemaphore *semaphore =
        (HostSemaphore *)acpi_host_calloc(1, sizeof(HostSemaphore));

    if (semaphore)
        semaphore->units = units;
    return semaphore;
}

void uacpi_kernel_free_semaphore(uacpi_handle handle)
{
    acpi_host_free(handle);
}

uacpi_status uacpi_kernel_wait_for_semaphore(uacpi_handle handle,
                                             uacpi_u16 timeout)
{
    HostSemaphore *semaphore = (HostSemaphore *)handle;
    uint64_t start;

    if (!semaphore)
        return UACPI_STATUS_INVALID_ARGUMENT;
    start = time_uptime_ns();
    for (;;) {
        uint32_t units = __atomic_load_n(&semaphore->units, __ATOMIC_ACQUIRE);

        while (units)
            if (__atomic_compare_exchange_n(&semaphore->units, &units,
                                            units - 1, false,
                                            __ATOMIC_ACQ_REL,
                                            __ATOMIC_ACQUIRE))
                return UACPI_STATUS_OK;
        if (!timeout)
            return UACPI_STATUS_TIMEOUT;
        if (!acpi_host_task_context())
            return UACPI_STATUS_DENIED;
        uint64_t now = time_uptime_ns();
        if (timeout != 0xFFFF &&
            (now < start || now - start >= (uint64_t)timeout * 1000000))
            return UACPI_STATUS_TIMEOUT;
        sched_sleep_ms(1);
    }
}

void uacpi_kernel_signal_semaphore(uacpi_handle handle)
{
    HostSemaphore *semaphore = (HostSemaphore *)handle;
    uint32_t units = __atomic_load_n(&semaphore->units, __ATOMIC_RELAXED);

    while (units != ~uint32_t(0) &&
           !__atomic_compare_exchange_n(&semaphore->units, &units, units + 1,
                                        false, __ATOMIC_RELEASE,
                                        __ATOMIC_RELAXED)) {
    }
}

uacpi_thread_id uacpi_kernel_get_thread_id(void)
{
    return (uacpi_thread_id)sched_current();
}

uacpi_interrupt_state uacpi_kernel_disable_interrupts(void)
{
    uint64_t flags = get_flags();

    __asm__ volatile("cli" ::: "memory");
    return flags;
}

void uacpi_kernel_restore_interrupts(uacpi_interrupt_state flags)
{
    __asm__ volatile("push %0; popfq" : : "r"(flags) : "memory", "cc");
}

uacpi_handle uacpi_kernel_create_spinlock(void)
{
    return acpi_host_calloc(1, sizeof(HostSpin));
}

void uacpi_kernel_free_spinlock(uacpi_handle spin)
{
    acpi_host_free(spin);
}

uacpi_cpu_flags uacpi_kernel_lock_spinlock(uacpi_handle spin)
{
    return lock((HostSpin *)spin);
}

void uacpi_kernel_unlock_spinlock(uacpi_handle spin, uacpi_cpu_flags flags)
{
    unlock((HostSpin *)spin, flags);
}

uacpi_status uacpi_kernel_handle_firmware_request(
    uacpi_firmware_request *request)
{
    if (request && request->type == UACPI_FIRMWARE_REQUEST_TYPE_FATAL)
        __atomic_store_n(&firmware_failed, 1, __ATOMIC_RELEASE);
    write_serial_string("ACPI: firmware Breakpoint/Fatal request rejected.\n");
    return UACPI_STATUS_DENIED;
}

uacpi_status uacpi_kernel_install_interrupt_handler(
    uacpi_u32 irq, uacpi_interrupt_handler handler, uacpi_handle context,
    uacpi_handle *out)
{
    if (!handler || !out)
        return UACPI_STATUS_INVALID_ARGUMENT;
    uint64_t flags = lock(&sci_lock);

    if (sci_handler) {
        unlock(&sci_lock, flags);
        return UACPI_STATUS_ALREADY_EXISTS;
    }
    sci_context = context;
    sci_handler = handler;
    *out = &sci_handler;
    unlock(&sci_lock, flags);
    write_serial_fmt("ACPI: SCI %u serviced by BSP polling.\n", irq);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_uninstall_interrupt_handler(
    uacpi_interrupt_handler handler, uacpi_handle handle)
{
    uint64_t flags = lock(&sci_lock);

    if (handle != &sci_handler || sci_handler != handler) {
        unlock(&sci_lock, flags);
        return UACPI_STATUS_INVALID_ARGUMENT;
    }
    sci_handler = nullptr;
    unlock(&sci_lock, flags);
    while (__atomic_load_n(&sci_active, __ATOMIC_ACQUIRE))
        sched_sleep_ms(1);
    return UACPI_STATUS_OK;
}

uacpi_handle uacpi_kernel_create_work_item(void)
{
    return acpi_host_calloc(1, sizeof(WorkItem));
}

void uacpi_kernel_free_work_item(uacpi_handle item)
{
    acpi_host_free(item);
}

void uacpi_kernel_schedule_work(uacpi_work_type, uacpi_handle handle,
                                uacpi_work_handler handler,
                                uacpi_handle context)
{
    WorkItem *item = (WorkItem *)handle;

    item->next = nullptr;
    item->handler = handler;
    item->context = context;
    __atomic_add_fetch(&work_active, 1, __ATOMIC_ACQ_REL);
    uint64_t flags = lock(&work_lock);
    if (work_tail)
        work_tail->next = item;
    else
        work_head = item;
    work_tail = item;
    unlock(&work_lock, flags);
}

uacpi_status uacpi_kernel_wait_for_work_completion(void)
{
    while (__atomic_load_n(&sci_active, __ATOMIC_ACQUIRE))
        sched_sleep_ms(1);
    while (__atomic_load_n(&work_active, __ATOMIC_ACQUIRE))
        sched_sleep_ms(1);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_io_map(uacpi_io_addr base, uacpi_size length,
                                 uacpi_handle *out)
{
    if (!out || base > 0xFFFF || !length || length > 0x10000 - base)
        return UACPI_STATUS_INVALID_ARGUMENT;
    IoRange *range = (IoRange *)acpi_host_malloc(sizeof(IoRange));
    if (!range)
        return UACPI_STATUS_OUT_OF_MEMORY;
    range->base = (uint32_t)base;
    range->length = (uint32_t)length;
    *out = range;
    return UACPI_STATUS_OK;
}

void uacpi_kernel_io_unmap(uacpi_handle handle)
{
    acpi_host_free(handle);
}

#define ACPI_HOST_IO(bits, type, read_port, write_port)                        \
    uacpi_status uacpi_kernel_io_read##bits(uacpi_handle handle,               \
                                            uacpi_size offset, type *value)    \
    {                                                                          \
        uint16_t port;                                                          \
        if (!value || !io_access(handle, offset, sizeof(type), &port))         \
            return UACPI_STATUS_INVALID_ARGUMENT;                              \
        *value = read_port(port);                                               \
        return UACPI_STATUS_OK;                                                 \
    }                                                                          \
    uacpi_status uacpi_kernel_io_write##bits(uacpi_handle handle,              \
                                             uacpi_size offset, type value)    \
    {                                                                          \
        uint16_t port;                                                          \
        if (!io_access(handle, offset, sizeof(type), &port))                   \
            return UACPI_STATUS_INVALID_ARGUMENT;                              \
        write_port(port, value);                                                \
        return UACPI_STATUS_OK;                                                 \
    }
ACPI_HOST_IO(8, uacpi_u8, host_inb, host_outb)
ACPI_HOST_IO(16, uacpi_u16, host_inw, host_outw)
ACPI_HOST_IO(32, uacpi_u32, host_inl, host_outl)
#undef ACPI_HOST_IO

uacpi_status uacpi_kernel_pci_device_open(uacpi_pci_address address,
                                          uacpi_handle *out)
{
    if (!out || address.segment || address.device >= 32 ||
        address.function >= 8)
        return UACPI_STATUS_INVALID_ARGUMENT;
    PciHandle *handle = (PciHandle *)acpi_host_malloc(sizeof(PciHandle));
    if (!handle)
        return UACPI_STATUS_OUT_OF_MEMORY;
    handle->bus = address.bus;
    handle->slot = address.device;
    handle->func = address.function;
    *out = handle;
    return UACPI_STATUS_OK;
}

void uacpi_kernel_pci_device_close(uacpi_handle handle)
{
    acpi_host_free(handle);
}

uacpi_status uacpi_kernel_pci_read8(uacpi_handle handle, uacpi_size offset,
                                    uacpi_u8 *value)
{
    PciHandle *pci = (PciHandle *)handle;
    if (!pci || !value || offset > 0xffff)
        return UACPI_STATUS_INVALID_ARGUMENT;
    *value = pci_config_read8(pci->bus, pci->slot, pci->func, (u16)offset);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_read16(uacpi_handle handle, uacpi_size offset,
                                     uacpi_u16 *value)
{
    PciHandle *pci = (PciHandle *)handle;
    if (!pci || !value || offset > 0xffff)
        return UACPI_STATUS_INVALID_ARGUMENT;
    *value = pci_config_read16(pci->bus, pci->slot, pci->func, (u16)offset);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_read32(uacpi_handle handle, uacpi_size offset,
                                     uacpi_u32 *value)
{
    PciHandle *pci = (PciHandle *)handle;
    if (!pci || !value || offset > 0xffff)
        return UACPI_STATUS_INVALID_ARGUMENT;
    *value = pci_config_read32(pci->bus, pci->slot, pci->func, (u16)offset);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_write8(uacpi_handle handle, uacpi_size offset,
                                     uacpi_u8 value)
{
    PciHandle *pci = (PciHandle *)handle;
    u16 off = (u16)offset;
    if (!pci || offset > 0xffff)
        return UACPI_STATUS_INVALID_ARGUMENT;
    u32 cur = pci_config_read32(pci->bus, pci->slot, pci->func, off & ~3u);
    u32 shift = (off & 3u) * 8u;
    cur = (cur & ~(0xffu << shift)) | ((u32)value << shift);
    pci_config_write32(pci->bus, pci->slot, pci->func, off & ~3u, cur);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_write16(uacpi_handle handle, uacpi_size offset,
                                      uacpi_u16 value)
{
    PciHandle *pci = (PciHandle *)handle;
    if (!pci || offset > 0xffff)
        return UACPI_STATUS_INVALID_ARGUMENT;
    pci_config_write16(pci->bus, pci->slot, pci->func, (u16)offset, value);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_write32(uacpi_handle handle, uacpi_size offset,
                                      uacpi_u32 value)
{
    PciHandle *pci = (PciHandle *)handle;
    if (!pci || offset > 0xffff)
        return UACPI_STATUS_INVALID_ARGUMENT;
    pci_config_write32(pci->bus, pci->slot, pci->func, (u16)offset, value);
    return UACPI_STATUS_OK;
}

} // extern "C"
