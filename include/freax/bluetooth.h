#ifndef FREAX_BLUETOOTH_H
#define FREAX_BLUETOOTH_H

#include <freax/types.h>

#define BT_ADDR_LEN 6
#define BT_SCAN_MAX 16

/* Minimal Bluetooth core kept between the USB HCI transport and /proc. */
void bt_adapter_up(const u8 bdaddr[BT_ADDR_LEN], u16 hci_version,
                   u16 manufacturer);
void bt_adapter_down(void);
void bt_scan_started(void);
void bt_scan_note(const u8 bdaddr[BT_ADDR_LEN], s8 rssi);
void bt_scan_finished(void);
void bt_request_scan(void);
bool bt_scan_take(void);
bool bt_adapter_present(void);
usize bt_proc_dump(char *buf, usize cap);

#endif
