#ifndef FREAX_PCI_H
#define FREAX_PCI_H

#include <freax/types.h>

#define PCI_CONFIG_ADDR 0xCF8
#define PCI_CONFIG_DATA 0xCFC

#define PCI_VENDOR_ANY   0xFFFF

#define PCI_CMD_IO        0x0001
#define PCI_CMD_MEMORY    0x0002
#define PCI_CMD_BUS_MASTER 0x0004
#define PCI_CMD_IRQ       0x0400

#define PCI_BAR_IO        0x00000001u
#define PCI_BAR_IO_MASK   0xFFFFFFFCu
#define PCI_BAR_MEM_MASK  0xFFFFFFF0u

struct pci_dev {
    u8 bus;
    u8 slot;
    u8 func;
    u16 vendor;
    u16 device;
    u8 class_code;
    u8 subclass;
    u8 prog_if;
    u8 irq;
    u32 bar[6];
    u32 bar_hi[6];
    bool bar_io[6];
};

u32 pci_config_read32(u8 bus, u8 slot, u8 func, u16 off);
u16 pci_config_read16(u8 bus, u8 slot, u8 func, u16 off);
u8 pci_config_read8(u8 bus, u8 slot, u8 func, u16 off);
void pci_config_write32(u8 bus, u8 slot, u8 func, u16 off, u32 val);
void pci_config_write16(u8 bus, u8 slot, u8 func, u16 off, u16 val);

bool pci_read_dev(u8 bus, u8 slot, u8 func, struct pci_dev *out);
u32 pci_device_count(void);
const struct pci_dev *pci_device_get(u32 index);
int pci_find(u16 vendor, u16 device, struct pci_dev *out);
int pci_find_class(u8 class_code, u8 subclass, struct pci_dev *out);
int pci_find_class_progif(u8 class_code, u8 subclass, u8 prog_if,
                          struct pci_dev *out);
void pci_enable(struct pci_dev *dev);
u32 pci_bar_base(const struct pci_dev *dev, int idx);
u64 pci_bar_base64(const struct pci_dev *dev, int idx);
bool pci_bar_is_io(const struct pci_dev *dev, int idx);
u32 pci_bar_size(struct pci_dev *dev, int idx);
bool pci_bar_in_use(u16 base, u32 len);
int pci_assign_io_bar(struct pci_dev *dev, int idx, u16 base);

#endif
