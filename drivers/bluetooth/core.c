#include <freax/bluetooth.h>
#include <freax/printk.h>
#include <freax/spinlock.h>
#include <freax/string.h>

struct bt_scan_entry {
    u8 addr[BT_ADDR_LEN];
    s8 rssi;
    bool used;
};

static struct spinlock bt_lock = SPINLOCK_INITIALIZER("bluetooth");
static bool bt_present;
static u8 bt_addr[BT_ADDR_LEN];
static u16 bt_version;
static u16 bt_vendor;
static bool bt_scanning;
static volatile bool bt_scan_request;
static struct bt_scan_entry bt_devices[BT_SCAN_MAX];
static u32 bt_device_count;

void bt_adapter_up(const u8 bdaddr[BT_ADDR_LEN], u16 hci_version,
                   u16 manufacturer)
{
    u64 flags = spin_lock_irqsave(&bt_lock);

    memcpy(bt_addr, bdaddr, BT_ADDR_LEN);
    bt_version = hci_version;
    bt_vendor = manufacturer;
    bt_present = true;
    spin_unlock_irqrestore(&bt_lock, flags);
    pr_info("bluetooth: adapter %02x:%02x:%02x:%02x:%02x:%02x hci=%u "
            "vendor=%u\n", bdaddr[0], bdaddr[1], bdaddr[2], bdaddr[3],
            bdaddr[4], bdaddr[5], hci_version, manufacturer);
}

bool bt_adapter_present(void)
{
    return bt_present;
}

void bt_adapter_down(void)
{
    u64 flags = spin_lock_irqsave(&bt_lock);

    bt_present = false;
    bt_scanning = false;
    bt_device_count = 0;
    memset(bt_devices, 0, sizeof(bt_devices));
    spin_unlock_irqrestore(&bt_lock, flags);
}

void bt_scan_started(void)
{
    u64 flags = spin_lock_irqsave(&bt_lock);

    memset(bt_devices, 0, sizeof(bt_devices));
    bt_device_count = 0;
    bt_scanning = true;
    spin_unlock_irqrestore(&bt_lock, flags);
}

void bt_scan_note(const u8 bdaddr[BT_ADDR_LEN], s8 rssi)
{
    u64 flags = spin_lock_irqsave(&bt_lock);
    u32 i;

    for (i = 0; i < bt_device_count; i++) {
        if (!memcmp(bt_devices[i].addr, bdaddr, BT_ADDR_LEN)) {
            bt_devices[i].rssi = rssi;
            spin_unlock_irqrestore(&bt_lock, flags);
            return;
        }
    }
    if (bt_device_count < BT_SCAN_MAX) {
        memcpy(bt_devices[bt_device_count].addr, bdaddr, BT_ADDR_LEN);
        bt_devices[bt_device_count].rssi = rssi;
        bt_devices[bt_device_count].used = true;
        bt_device_count++;
    }
    spin_unlock_irqrestore(&bt_lock, flags);
    pr_info("bluetooth: device %02x:%02x:%02x:%02x:%02x:%02x rssi=%d\n",
            bdaddr[0], bdaddr[1], bdaddr[2], bdaddr[3], bdaddr[4], bdaddr[5],
            rssi);
}

void bt_scan_finished(void)
{
    u64 flags = spin_lock_irqsave(&bt_lock);

    bt_scanning = false;
    spin_unlock_irqrestore(&bt_lock, flags);
    pr_info("bluetooth: inquiry complete devices=%u\n", bt_device_count);
}

void bt_request_scan(void)
{
    bt_scan_request = true;
}

bool bt_scan_take(void)
{
    if (!bt_scan_request)
        return false;
    bt_scan_request = false;
    return true;
}

usize bt_proc_dump(char *buf, usize cap)
{
    usize off = 0;
    u32 i;
    u64 flags = spin_lock_irqsave(&bt_lock);

    if (!bt_present) {
        spin_unlock_irqrestore(&bt_lock, flags);
        return 0;
    }
    off += (usize)snprintf(buf + off, cap - off,
                           "adapter %02x:%02x:%02x:%02x:%02x:%02x hci=%u "
                           "vendor=%u scanning=%u\n", bt_addr[0], bt_addr[1],
                           bt_addr[2], bt_addr[3], bt_addr[4], bt_addr[5],
                           bt_version, bt_vendor, bt_scanning ? 1 : 0);
    for (i = 0; i < bt_device_count && off < cap; i++) {
        if (!bt_devices[i].used)
            continue;
        off += (usize)snprintf(buf + off, cap - off,
                               "device %02x:%02x:%02x:%02x:%02x:%02x rssi=%d\n",
                               bt_devices[i].addr[0], bt_devices[i].addr[1],
                               bt_devices[i].addr[2], bt_devices[i].addr[3],
                               bt_devices[i].addr[4], bt_devices[i].addr[5],
                               bt_devices[i].rssi);
    }
    spin_unlock_irqrestore(&bt_lock, flags);
    return off;
}
