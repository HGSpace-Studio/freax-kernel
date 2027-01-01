/* PCI Wi-Fi hardware detection, family table and kernel firmware loader.
 *
 * This is the first hardware-adaptation layer for real wireless NICs: it
 * enumerates PCI network controllers (class 0x02 subclass 0x80 and class 0x02
 * devices present in the known-table below), enables the device, maps BAR0
 * and looks for the expected firmware file on the mounted root filesystem.
 *
 * No scan/connect radio ops are registered here: the radio stays unavailable
 * until a real per-family firmware upload and MAC/radio initialisation
 * sequence exists.  Firmware files are only read into kernel RAM; they are
 * never reported as uploaded to a chip.
 */
#include <freax/wifi.h>
#include <freax/pci.h>
#include <freax/mm.h>
#include <freax/fs.h>
#include <freax/errno.h>
#include <freax/printk.h>
#include <freax/spinlock.h>
#include <freax/string.h>
#include <asm/pgtable.h>

#define WIFI_HW_MAX 4
#define WIFI_BAR0_MAX (4u * 1024u * 1024u)
#define WIFI_FW_MAX (4u * 1024u * 1024u)
#define WIFI_FW_NAME_MAX 128

struct wifi_pci_id {
    u16 vendor;
    u16 device;
    const char *family;
    const char *label;
    const char *firmware;
    const char *firmware_alt;
};

/* Bounded known-device table: common Wi-Fi 4/5/6/6E/7 PCIe and CNVi parts.
 * Firmware names are the expected Linux firmware file names for the family;
 * they are only a probe hint and do not imply the chip is supported yet. */
static const struct wifi_pci_id wifi_pci_ids[] = {
    /* MediaTek */
    { 0x14c3, 0x0616, "mediatek-mt7922", "MediaTek MT7922 Wi-Fi 6E",
      "mediatek/WIFI_MT7922_patch_mcu_1_1_hdr.bin", NULL },
    { 0x14c3, 0x7961, "mediatek-mt7921", "MediaTek MT7921 Wi-Fi 6",
      "mediatek/WIFI_MT7961_patch_mcu_1_2_hdr.bin", NULL },
    { 0x14c3, 0x0608, "mediatek-mt7921", "MediaTek MT7921K (RZ608) Wi-Fi 6E",
      "mediatek/WIFI_MT7961_patch_mcu_1_2_hdr.bin", NULL },
    { 0x14c3, 0x7925, "mediatek-mt7925", "MediaTek MT7925 Wi-Fi 7",
      "mediatek/mt7925/WIFI_RAM_CODE_MT7925_1_1.bin",
      "mediatek/mt7925/WIFI_MT7925_PATCH_MCU_1_1_HDR.bin" },
    { 0x14c3, 0x7927, "mediatek-mt7927", "MediaTek MT7927 Wi-Fi 7",
      "mediatek/mt7925/WIFI_RAM_CODE_MT7927_1_1.bin",
      "mediatek/mt7925/WIFI_RAM_CODE_MT7925_1_1.bin" },
    { 0x14c3, 0x7603, "mediatek-mt7603", "MediaTek MT7603E Wi-Fi 4",
      "mediatek/mt7603e_n.bin", NULL },
    { 0x14c3, 0x7612, "mediatek-mt7612", "MediaTek MT7612E Wi-Fi 5",
      "mediatek/mt7662.bin", "mediatek/mt7662_rom_patch.bin" },

    /* Ralink / legacy MediaTek */
    { 0x1814, 0x3290, "ralink-rt3290", "Ralink RT3290 Wi-Fi 4",
      "rt3290.bin", NULL },
    { 0x1814, 0x5390, "ralink-rt5390", "Ralink RT5390 Wi-Fi 4",
      "rt2860.bin", "rt3290.bin" },

    /* Intel */
    { 0x8086, 0x2723, "intel-ax200", "Intel Wi-Fi 6 AX200",
      "iwlwifi-cc-a0-77.ucode", "iwlwifi-cc-a0-72.ucode" },
    { 0x8086, 0x02f0, "intel-cnvi", "Intel CNVi Wi-Fi (9560/AX201)",
      "iwlwifi-9000-pu-b0-jf-b0-46.ucode",
      "iwlwifi-so-a0-hr-b0-89.ucode" },
    { 0x8086, 0x2725, "intel-ax210", "Intel Wi-Fi 6E AX210",
      "iwlwifi-ty-a0-gf-a0-89.ucode", "iwlwifi-ty-a0-gf-a0-74.ucode" },
    { 0x8086, 0x2729, "intel-ax210", "Intel Wi-Fi 6E AX2xx (2729)",
      "iwlwifi-ty-a0-gf-a0-89.ucode", "iwlwifi-ty-a0-gf-a0-74.ucode" },
    { 0x8086, 0x24f3, "intel-8260", "Intel Wireless-AC 8260",
      "iwlwifi-8000C-36.ucode", "iwlwifi-8000C-34.ucode" },
    { 0x8086, 0x24f4, "intel-8260", "Intel Wireless-AC 8260 (24f4)",
      "iwlwifi-8000C-36.ucode", "iwlwifi-8000C-34.ucode" },
    { 0x8086, 0x24fd, "intel-8265", "Intel Wireless-AC 8265",
      "iwlwifi-8265-36.ucode", "iwlwifi-8265-34.ucode" },
    { 0x8086, 0x2526, "intel-9560", "Intel Wireless-AC 9560",
      "iwlwifi-9000-pu-b0-jf-b0-46.ucode",
      "iwlwifi-9000-pu-b0-jf-b0-44.ucode" },
    { 0x8086, 0x51f0, "intel-ax211", "Intel Wi-Fi 6E AX211",
      "iwlwifi-so-a0-gf-a0-89.ucode", "iwlwifi-so-a0-gf-a0-74.ucode" },
    { 0x8086, 0x7a70, "intel-cnvi-700", "Intel 700-series CNVi Wi-Fi",
      "iwlwifi-so-a0-gf-a0-89.ucode", "iwlwifi-so-a0-hr-b0-89.ucode" },
    { 0x8086, 0x272b, "intel-be200", "Intel Wi-Fi 7 BE200",
      "iwlwifi-gl-a0-gf-a0-89.ucode", "iwlwifi-gl-a0-gf-a0-77.ucode" },

    /* Realtek */
    { 0x10ec, 0xb852, "realtek-rtl8852be", "Realtek RTL8852BE Wi-Fi 6",
      "rtw89/rtw8852b_fw.bin", "rtw89/rtw8852b_fw-1.bin" },
    { 0x10ec, 0xc852, "realtek-rtl8852ce", "Realtek RTL8852CE Wi-Fi 6E",
      "rtw89/rtw8852c_fw.bin", "rtw89/rtw8852c_fw-1.bin" },
    { 0x10ec, 0x8852, "realtek-rtl8852ae", "Realtek RTL8852AE Wi-Fi 6",
      "rtw89/rtw8852a_fw.bin", "rtw89/rtw8852a_fw-1.bin" },
    { 0x10ec, 0xb822, "realtek-rtl8822be", "Realtek RTL8822BE Wi-Fi 5",
      "rtw88/rtw8822b_fw.bin", NULL },
    { 0x10ec, 0xc822, "realtek-rtl8822ce", "Realtek RTL8822CE Wi-Fi 5",
      "rtw88/rtw8822c_fw.bin", NULL },
    { 0x10ec, 0xc821, "realtek-rtl8821ce", "Realtek RTL8821CE Wi-Fi 5",
      "rtw88/rtw8821c_fw.bin", NULL },
    { 0x10ec, 0x8821, "realtek-rtl8821ae", "Realtek RTL8821AE Wi-Fi 5",
      "rtlwifi/rtl8821aefw.bin", NULL },
    { 0x10ec, 0xb723, "realtek-rtl8723be", "Realtek RTL8723BE Wi-Fi 4",
      "rtlwifi/rtl8723befw_36.bin", "rtlwifi/rtl8723befw.bin" },
    { 0x10ec, 0x8723, "realtek-rtl8723ae", "Realtek RTL8723AE Wi-Fi 4",
      "rtlwifi/rtl8723aefw.bin", NULL },
    { 0x10ec, 0x8179, "realtek-rtl8188ee", "Realtek RTL8188EE Wi-Fi 4",
      "rtlwifi/rtl8188efw.bin", NULL },
    { 0x10ec, 0x8176, "realtek-rtl8188ce", "Realtek RTL8188CE Wi-Fi 4",
      "rtlwifi/rtl8192cfw.bin", NULL },
    { 0x10ec, 0x818b, "realtek-rtl8192ee", "Realtek RTL8192EE Wi-Fi 4",
      "rtlwifi/rtl8192eefw.bin", NULL },

    /* Qualcomm / Atheros */
    { 0x168c, 0x003e, "qualcomm-qca6174", "Qualcomm QCA6174 Wi-Fi 5",
      "ath10k/QCA6174/hw3.0/firmware-6.bin",
      "ath10k/QCA6174/hw3.0/firmware-5.bin" },
    { 0x168c, 0x003c, "qualcomm-qca988x", "Qualcomm QCA986x/988x Wi-Fi 5",
      "ath10k/QCA988X/hw2.0/firmware-5.bin",
      "ath10k/QCA988X/hw2.0/firmware-4.bin" },
    { 0x168c, 0x0042, "qualcomm-qca9377", "Qualcomm QCA9377 Wi-Fi 5",
      "ath10k/QCA9377/hw1.0/firmware-6.bin",
      "ath10k/QCA9377/hw1.0/firmware-5.bin" },

    /* Broadcom */
    { 0x14e4, 0x43a0, "broadcom-bcm4360", "Broadcom BCM4360 Wi-Fi 5",
      "brcm/brcmfmac43602-pcie.bin", NULL },
    { 0x14e4, 0x43ba, "broadcom-bcm43602", "Broadcom BCM43602 Wi-Fi 5",
      "brcm/brcmfmac43602-pcie.bin", NULL },
    { 0x14e4, 0x43ec, "broadcom-bcm4356", "Broadcom BCM4356 Wi-Fi 5",
      "brcm/brcmfmac4356-pcie.bin", NULL },
    { 0x14e4, 0x4464, "broadcom-bcm4364", "Broadcom BCM4364 Wi-Fi 5",
      "brcm/brcmfmac4364-pcie.bin", NULL },
};

struct wifi_hw_adapter {
    u8 bus;
    u8 slot;
    u8 func;
    u8 class_code;
    u8 subclass;
    u8 revision;
    u16 vendor;
    u16 device;
    u16 subsys_vendor;
    u16 subsys_device;
    const char *family;
    const char *label;
    const char *firmware;
    const char *firmware_alt;
    const char *firmware_ram;
    const char *status;
    u64 bar0_phys;
    u64 bar0_mapped;
    u32 bar0_size;
    usize firmware_len;
};

static struct spinlock wifi_hw_lock = SPINLOCK_INITIALIZER("wifi-hw");
static struct wifi_hw_adapter wifi_hw[WIFI_HW_MAX];
static u32 wifi_hw_count;

/* Physically contiguous kernel memory (buddy pages mapped through the direct
 * map in this kernel), bounded to WIFI_FW_MAX.  Returns -ENOENT when the file
 * does not exist in either firmware root. */
int wifi_firmware_load(const char *name, void **out, usize *len)
{
    static const char *const prefixes[] = {
        "/lib/firmware/", "/home/lib/firmware/", "/firmware/"
    };
    char path[FS_PATH_MAX];
    void *buf;
    int fd = -1;
    usize size = 0;
    usize got = 0;
    u32 type = 0;

    if (out)
        *out = NULL;
    if (len)
        *len = 0;
    if (!name || !name[0] || !out || !len)
        return -EINVAL;
    if (strlen(name) > WIFI_FW_NAME_MAX || name[0] == '/' ||
        strstr(name, ".."))
        return -EINVAL;

    for (u32 i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
        if (snprintf(path, sizeof(path), "%s%s", prefixes[i], name) >=
            (int)sizeof(path))
            continue;
        size = 0;
        type = 0;
        if (fs_stat(path, &size, &type) != 0 || type != FS_TYPE_FILE)
            continue;
        if (size == 0)
            return -EIO;
        if (size > WIFI_FW_MAX)
            return -E2BIG;
        fd = fs_open(path, FS_O_RDONLY);
        if (fd < 0)
            continue;
        buf = vmalloc(size);
        if (!buf) {
            fs_close(fd);
            return -ENOMEM;
        }
        while (got < size) {
            int n = fs_read(fd, (u8 *)buf + got, size - got);

            if (n <= 0)
                break;
            got += (usize)n;
        }
        fs_close(fd);
        if (got != size) {
            vfree(buf);
            return -EIO;
        }
        *out = buf;
        *len = size;
        return 0;
    }
    return -ENOENT;
}

void wifi_firmware_free(void *buf)
{
    if (buf)
        vfree(buf);
}

static const struct wifi_pci_id *wifi_pci_lookup(u16 vendor, u16 device)
{
    for (u32 i = 0; i < sizeof(wifi_pci_ids) / sizeof(wifi_pci_ids[0]); i++) {
        if (wifi_pci_ids[i].vendor == vendor &&
            wifi_pci_ids[i].device == device)
            return &wifi_pci_ids[i];
    }
    return NULL;
}

static void wifi_hw_store(u32 index, const struct wifi_hw_adapter *a)
{
    u64 flags = spin_lock_irqsave(&wifi_hw_lock);

    wifi_hw[index] = *a;
    wifi_hw_count = index + 1;
    spin_unlock_irqrestore(&wifi_hw_lock, flags);
}

int wifi_pci_init(void)
{
    u32 total = pci_device_count();
    u32 count = 0;

    {
        u64 flags = spin_lock_irqsave(&wifi_hw_lock);

        memset(wifi_hw, 0, sizeof(wifi_hw));
        wifi_hw_count = 0;
        spin_unlock_irqrestore(&wifi_hw_lock, flags);
    }

    for (u32 i = 0; i < total && count < WIFI_HW_MAX; i++) {
        const struct pci_dev *pci = pci_device_get(i);
        const struct wifi_pci_id *id;
        struct wifi_hw_adapter a;
        struct pci_dev dev;
        const char *family;
        u32 bar_size;
        u32 map_size;
        u64 bar_phys;
        bool wifi_class;

        if (!pci || pci->class_code != 0x02)
            continue;
        id = wifi_pci_lookup(pci->vendor, pci->device);
        wifi_class = pci->subclass == 0x80;
        if (!wifi_class && !id)
            continue;

        memset(&a, 0, sizeof(a));
        a.bus = pci->bus;
        a.slot = pci->slot;
        a.func = pci->func;
        a.class_code = pci->class_code;
        a.subclass = pci->subclass;
        a.vendor = pci->vendor;
        a.device = pci->device;
        a.family = id ? id->family : "unknown";
        a.label = id ? id->label : "Unknown PCI wireless controller";
        a.firmware = id ? id->firmware : NULL;
        a.firmware_alt = id ? id->firmware_alt : NULL;
        a.firmware_ram = NULL;
        if (a.vendor == 0x14c3 && a.device == 0x0616)
            a.firmware_ram = "mediatek/WIFI_RAM_CODE_MT7922_1.bin";
        else if (a.vendor == 0x14c3 &&
                 (a.device == 0x7961 || a.device == 0x0608))
            a.firmware_ram = "mediatek/WIFI_RAM_CODE_MT7961_1.bin";
        a.status = "detected";
        family = a.family;

        pr_info("[wifi] pci %02x:%02x.%u vendor=%04x device=%04x "
                "family=%s class=%02x:%02x\n",
                a.bus, a.slot, a.func, a.vendor, a.device, family,
                a.class_code, a.subclass);

        dev = *pci;
        a.revision = pci_config_read8(dev.bus, dev.slot, dev.func, 0x08);
        {
            u32 subsys = pci_config_read32(dev.bus, dev.slot, dev.func, 0x2c);

            a.subsys_vendor = (u16)(subsys & 0xFFFF);
            a.subsys_device = (u16)(subsys >> 16);
        }
        pci_enable(&dev);

        bar_size = 0;
        map_size = 0;
        bar_phys = 0;
        if (!pci_bar_is_io(&dev, 0)) {
            bar_phys = pci_bar_base64(&dev, 0);
            bar_size = pci_bar_size(&dev, 0);
            if (bar_size && bar_size <= WIFI_BAR0_MAX)
                map_size = bar_size;
            else if (bar_size > WIFI_BAR0_MAX)
                map_size = WIFI_BAR0_MAX;
            if (map_size && bar_phys >= 0x100000 &&
                bar_phys <= (1ull << 40)) {
                if (map_size != bar_size)
                    pr_warn("[wifi] pci %02x:%02x.%u bar0 size=0x%x "
                            "clamped to 0x%x\n", a.bus, a.slot, a.func,
                            bar_size, map_size);
                paging_map_mmio(bar_phys, map_size);
                a.bar0_phys = bar_phys;
                a.bar0_mapped = DIRECT_MAP_BASE + bar_phys;
                a.bar0_size = map_size;
            } else {
                a.bar0_size = bar_size;
            }
        }

        if (a.bar0_mapped && a.vendor == 0x14c3 && a.device == 0x0616)
            mt7922_probe(a.bus, a.slot, a.func, a.bar0_mapped,
                         a.bar0_size);
        else if (a.bar0_mapped && a.vendor == 0x8086 &&
                 (a.device == 0x24f3 || a.device == 0x24f4 ||
                  a.device == 0x24fd))
            realwifi_probe(a.bus, a.slot, a.func, a.bar0_mapped,
                             a.bar0_size);

        if (!a.bar0_mapped) {
            a.status = "probe-failed";
            pr_err("[wifi] pci %02x:%02x.%u label=\"%s\" status=probe-failed "
                   "subsystem=%04x:%04x rev=%02x bar0 not mappable MMIO\n",
                   a.bus, a.slot, a.func, a.label, a.subsys_vendor,
                   a.subsys_device, a.revision);
        } else if (a.firmware) {
            void *fw = NULL;
            void *fw2 = NULL;
            usize fw_len = 0;
            usize fw2_len = 0;
            const char *fw_used = a.firmware;
            const char *fw2_used = a.firmware_ram;
            int rc = wifi_firmware_load(a.firmware, &fw, &fw_len);

            if (rc != 0 && a.firmware_alt) {
                fw_used = a.firmware_alt;
                rc = wifi_firmware_load(a.firmware_alt, &fw, &fw_len);
            }
            if (rc == 0 && a.firmware_ram)
                rc = wifi_firmware_load(a.firmware_ram, &fw2, &fw2_len);
            if (rc == 0) {
                a.status = "firmware-loaded";
                a.firmware_len = fw_len + fw2_len;
                pr_info("[wifi] pci %02x:%02x.%u label=\"%s\" status=%s "
                        "firmware=%s bytes=%lu ram=%s bytes=%lu "
                        "(firmware available; family driver owns upload "
                        "and radio init)\n",
                        a.bus, a.slot, a.func, a.label, a.status, fw_used,
                        (unsigned long)fw_len,
                        fw2_used ? fw2_used : "none",
                        (unsigned long)fw2_len);
            } else {
                a.status = "firmware-missing";
                pr_info("[wifi] pci %02x:%02x.%u label=\"%s\" status=%s "
                        "firmware=%s err=%d\n", a.bus, a.slot, a.func,
                        a.label, a.status, a.firmware, rc);
            }
            if (fw)
                wifi_firmware_free(fw);
            if (fw2)
                wifi_firmware_free(fw2);
        } else {
            pr_info("[wifi] pci %02x:%02x.%u label=\"%s\" status=detected "
                    "firmware=none (unknown family; radio init not "
                    "implemented)\n", a.bus, a.slot, a.func, a.label);
        }

        wifi_hw_store(count, &a);
        count++;
    }

    if (!count) {
        pr_info("[wifi] pci scan complete adapters=0 radio=unavailable "
                "(no wireless adapter detected)\n");
        return -ENODEV;
    }
    if (wifi_radio_present())
        pr_info("[wifi] pci scan complete adapters=%u radio=registered\n",
                count);
    else
        pr_info("[wifi] pci scan complete adapters=%u radio=unavailable "
                "(no supported radio driver active)\n", count);
    return 0;
}

u32 wifi_pci_hw_count(void)
{
    u32 count;
    u64 flags = spin_lock_irqsave(&wifi_hw_lock);

    count = wifi_hw_count;
    spin_unlock_irqrestore(&wifi_hw_lock, flags);
    return count;
}

static void hw_append(char *buf, usize cap, usize *used, const char *fmt, ...)
{
    __builtin_va_list ap;
    int n;

    if (*used >= cap)
        return;
    __builtin_va_start(ap, fmt);
    n = vsnprintf(buf + *used, cap - *used, fmt, ap);
    __builtin_va_end(ap);
    if (n <= 0)
        return;
    if ((usize)n >= cap - *used)
        *used = cap;
    else
        *used += (usize)n;
}

usize wifi_pci_proc_dump(char *buf, usize cap)
{
    usize used = 0;
    u64 flags;
    u32 count;

    if (!buf || !cap)
        return 0;
    flags = spin_lock_irqsave(&wifi_hw_lock);
    count = wifi_hw_count;
    hw_append(buf, cap, &used, "hw_count=%u\n", count);
    for (u32 i = 0; i < count; i++) {
        const struct wifi_hw_adapter *a = &wifi_hw[i];

        hw_append(buf, cap, &used,
                  "hw%u vendor=%04x device=%04x family=%s pci=%02x:%02x.%u "
                  "status=%s firmware=%s",
                  i, a->vendor, a->device, a->family, a->bus, a->slot,
                  a->func, a->status,
                  a->firmware ? a->firmware : "none");
        if (a->firmware_alt)
            hw_append(buf, cap, &used, " firmware_alt=%s", a->firmware_alt);
        if (a->firmware_ram)
            hw_append(buf, cap, &used, " firmware_ram=%s", a->firmware_ram);
        hw_append(buf, cap, &used,
                  " subsystem=%04x:%04x class=%02x:%02x rev=%02x "
                  "bar0=0x%lx bar0_mapped=0x%lx bar0_size=0x%x\n",
                  a->subsys_vendor, a->subsys_device, a->class_code,
                  a->subclass, a->revision, (unsigned long)a->bar0_phys,
                  (unsigned long)a->bar0_mapped, a->bar0_size);
    }
    if (used < cap)
        used += mt7922_proc_dump(buf + used, cap - used);
    spin_unlock_irqrestore(&wifi_hw_lock, flags);
    return used;
}
