#include <freax/pci.h>
#include <freax/printk.h>
#include <freax/spinlock.h>
#include <asm/io.h>

static struct spinlock pci_lock = {
    .name = "pci-cfg",
};

static u32 pci_addr(u8 bus, u8 slot, u8 func, u16 off)
{
    return 0x80000000u | ((u32)bus << 16) | ((u32)slot << 11) |
           ((u32)func << 8) | (u32)(off & 0xFC);
}

u32 pci_config_read32(u8 bus, u8 slot, u8 func, u16 off)
{
    u64 flags = spin_lock_irqsave(&pci_lock);
    u32 val;

    outl(PCI_CONFIG_ADDR, pci_addr(bus, slot, func, off));
    val = inl(PCI_CONFIG_DATA);
    spin_unlock_irqrestore(&pci_lock, flags);
    return val;
}

u16 pci_config_read16(u8 bus, u8 slot, u8 func, u16 off)
{
    u32 v = pci_config_read32(bus, slot, func, off & 0xFC);

    return (u16)((v >> ((off & 2) * 8)) & 0xFFFF);
}

u8 pci_config_read8(u8 bus, u8 slot, u8 func, u16 off)
{
    u32 v = pci_config_read32(bus, slot, func, off & 0xFC);

    return (u8)((v >> ((off & 3) * 8)) & 0xFF);
}

void pci_config_write32(u8 bus, u8 slot, u8 func, u16 off, u32 val)
{
    u64 flags = spin_lock_irqsave(&pci_lock);

    outl(PCI_CONFIG_ADDR, pci_addr(bus, slot, func, off));
    outl(PCI_CONFIG_DATA, val);
    spin_unlock_irqrestore(&pci_lock, flags);
}

void pci_config_write16(u8 bus, u8 slot, u8 func, u16 off, u16 val)
{
    u32 cur = pci_config_read32(bus, slot, func, off & 0xFC);
    u32 shift = (u32)(off & 2) * 8;

    cur &= ~(0xFFFFu << shift);
    cur |= (u32)val << shift;
    pci_config_write32(bus, slot, func, off & 0xFC, cur);
}

bool pci_read_dev(u8 bus, u8 slot, u8 func, struct pci_dev *out)
{
    u32 id = pci_config_read32(bus, slot, func, 0x00);
    u32 cls;

    if ((id & 0xFFFF) == PCI_VENDOR_ANY)
        return false;
    out->bus = bus;
    out->slot = slot;
    out->func = func;
    out->vendor = (u16)(id & 0xFFFF);
    out->device = (u16)(id >> 16);
    cls = pci_config_read32(bus, slot, func, 0x08);
    out->prog_if = (u8)(cls >> 8);
    out->subclass = (u8)(cls >> 16);
    out->class_code = (u8)(cls >> 24);
    out->irq = pci_config_read8(bus, slot, func, 0x3C);
    for (int i = 0; i < 6; i++) {
        u32 bar = pci_config_read32(bus, slot, func, (u16)(0x10 + i * 4));

        out->bar[i] = bar;
        out->bar_hi[i] = 0;
        out->bar_io[i] = (bar & PCI_BAR_IO) != 0;
        if (!out->bar_io[i] && (bar & 0x6) == 0x4 && i < 5)
            out->bar_hi[i] = pci_config_read32(bus, slot, func,
                                               (u16)(0x10 + (i + 1) * 4));
    }
    return true;
}

#define PCI_SCAN_BUSES 256
#define PCI_MAX_DEVICES 192

static struct pci_dev pci_devices[PCI_MAX_DEVICES];
static u32 pci_devices_count;
static bool pci_scanned;

/* Firmware assigns PCIe root-port secondary buses dynamically; a 2022+
 * board routinely has devices above bus 7.  Enumerate every bus once and
 * search the cached list so each driver probe does not repeat config I/O.
 * Scanning function 0 first and trusting the multifunction header bit keeps
 * the full-range scan cheap (no reads for empty slots or unused functions). */
static void pci_scan_all(void)
{
    if (pci_scanned)
        return;
    pci_scanned = true;
    for (u32 bus = 0; bus < PCI_SCAN_BUSES; bus++) {
        for (u32 slot = 0; slot < 32; slot++) {
            struct pci_dev dev;
            u8 header;

            if (!pci_read_dev((u8)bus, (u8)slot, 0, &dev))
                continue;
            if (pci_devices_count < PCI_MAX_DEVICES)
                pci_devices[pci_devices_count++] = dev;
            header = pci_config_read8((u8)bus, (u8)slot, 0, 0x0e);
            if (!(header & 0x80))
                continue;
            for (u32 func = 1; func < 8; func++) {
                if (!pci_read_dev((u8)bus, (u8)slot, (u8)func, &dev))
                    continue;
                if (pci_devices_count < PCI_MAX_DEVICES)
                    pci_devices[pci_devices_count++] = dev;
            }
        }
    }
}

u32 pci_device_count(void)
{
    pci_scan_all();
    return pci_devices_count;
}

const struct pci_dev *pci_device_get(u32 index)
{
    pci_scan_all();
    return index < pci_devices_count ? &pci_devices[index] : NULL;
}

static bool match(struct pci_dev *d, u16 vendor, u16 device)
{
    if (vendor != PCI_VENDOR_ANY && d->vendor != vendor)
        return false;
    if (device != PCI_VENDOR_ANY && d->device != device)
        return false;
    return true;
}

int pci_find(u16 vendor, u16 device, struct pci_dev *out)
{
    pci_scan_all();
    for (u32 i = 0; i < pci_devices_count; i++) {
        if (!match(&pci_devices[i], vendor, device))
            continue;
        *out = pci_devices[i];
        return 0;
    }
    return -1;
}

int pci_find_class(u8 class_code, u8 subclass, struct pci_dev *out)
{
    pci_scan_all();
    for (u32 i = 0; i < pci_devices_count; i++) {
        struct pci_dev *d = &pci_devices[i];

        if (d->class_code != class_code || d->subclass != subclass)
            continue;
        *out = *d;
        return 0;
    }
    return -1;
}

int pci_find_class_progif(u8 class_code, u8 subclass, u8 prog_if,
                          struct pci_dev *out)
{
    pci_scan_all();
    for (u32 i = 0; i < pci_devices_count; i++) {
        struct pci_dev *d = &pci_devices[i];

        if (d->class_code != class_code || d->subclass != subclass ||
            d->prog_if != prog_if)
            continue;
        *out = *d;
        return 0;
    }
    return -1;
}

void pci_enable(struct pci_dev *dev)
{
    u16 cmd = pci_config_read16(dev->bus, dev->slot, dev->func, 0x04);

    cmd |= PCI_CMD_IO | PCI_CMD_MEMORY | PCI_CMD_BUS_MASTER;
    pci_config_write16(dev->bus, dev->slot, dev->func, 0x04, cmd);
}

u32 pci_bar_base(const struct pci_dev *dev, int idx)
{
    u32 bar = dev->bar[idx];

    if (bar & PCI_BAR_IO)
        return bar & PCI_BAR_IO_MASK;
    return bar & PCI_BAR_MEM_MASK;
}

u64 pci_bar_base64(const struct pci_dev *dev, int idx)
{
    u32 bar = dev->bar[idx];

    if (bar & PCI_BAR_IO)
        return bar & PCI_BAR_IO_MASK;
    return (u64)(bar & PCI_BAR_MEM_MASK) | ((u64)dev->bar_hi[idx] << 32);
}

bool pci_bar_is_io(const struct pci_dev *dev, int idx)
{
    return (dev->bar[idx] & PCI_BAR_IO) != 0;
}

u32 pci_bar_size(struct pci_dev *dev, int idx)
{
    u32 orig = pci_config_read32(dev->bus, dev->slot, dev->func,
                                 (u16)(0x10 + idx * 4));
    u32 mask;
    u32 size;

    pci_config_write32(dev->bus, dev->slot, dev->func, (u16)(0x10 + idx * 4),
                       0xFFFFFFFFu);
    mask = pci_config_read32(dev->bus, dev->slot, dev->func,
                             (u16)(0x10 + idx * 4));
    pci_config_write32(dev->bus, dev->slot, dev->func, (u16)(0x10 + idx * 4),
                       orig);
    if (orig & PCI_BAR_IO) {
        mask &= PCI_BAR_IO_MASK;
        if (mask == 0)
            return 0;
        size = (~mask) + 1;
        return size;
    }
    if ((orig & 0x6u) == 0x4u) {
        u32 hi_orig = pci_config_read32(dev->bus, dev->slot, dev->func,
                                        (u16)(0x10 + (idx + 1) * 4));
        u32 hi_mask;

        pci_config_write32(dev->bus, dev->slot, dev->func,
                           (u16)(0x10 + (idx + 1) * 4), 0xFFFFFFFFu);
        hi_mask = pci_config_read32(dev->bus, dev->slot, dev->func,
                                    (u16)(0x10 + (idx + 1) * 4));
        pci_config_write32(dev->bus, dev->slot, dev->func,
                           (u16)(0x10 + (idx + 1) * 4), hi_orig);
        mask &= PCI_BAR_MEM_MASK;
        if (mask == 0 && hi_mask == 0xFFFFFFFFu)
            return 0;
        size = (~mask) + 1u;
        if (hi_mask != 0xFFFFFFFFu)
            return 0xFFFFFFFFu;
        return size;
    }
    mask &= PCI_BAR_MEM_MASK;
    if (mask == 0)
        return 0;
    size = (~mask) + 1;
    return size;
}

bool pci_bar_in_use(u16 base, u32 len)
{
    u32 count = pci_device_count();

    for (u32 n = 0; n < count; n++) {
        const struct pci_dev *d = pci_device_get(n);

        if (!d)
            continue;
        for (int i = 0; i < 6; i++) {
            u32 b, sz;

            if (!d->bar_io[i])
                continue;
            b = pci_bar_base(d, i);
            if (b == 0)
                continue;
            sz = pci_bar_size((struct pci_dev *)d, i);
            if (sz == 0)
                sz = 0x100;
            if ((u32)base < b + sz && b < (u32)base + len)
                return true;
        }
    }
    return false;
}

int pci_assign_io_bar(struct pci_dev *dev, int idx, u16 base)
{
    pci_config_write32(dev->bus, dev->slot, dev->func, (u16)(0x10 + idx * 4),
                       (u32)base | PCI_BAR_IO);
    dev->bar[idx] = pci_config_read32(dev->bus, dev->slot, dev->func,
                                      (u16)(0x10 + idx * 4));
    if ((dev->bar[idx] & PCI_BAR_IO_MASK) != (u32)base)
        return -1;
    return 0;
}
