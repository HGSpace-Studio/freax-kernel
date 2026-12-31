// SPDX-License-Identifier: Apache-2.0
// Freax glue for the Freax-derived Intel Wireless-AC 8260 PCIe driver.
// The protocol, firmware boot, scan, association and WPA2 station code under
// drivers/net/realwifi is used unchanged; this file supplies Freax PCI,
// DMA32, firmware loading, worker/kthread, radio ops and netdev glue.
#include <stddef.h>
#include <stdint.h>

extern "C"
{
#include <freax/types.h>
#include <freax/pci.h>
#include <freax/wifi.h>
#include <freax/string.h>
#include <freax/random.h>
#include <freax/errno.h>
}

#include "pcie.h"
#include "firmware.h"
#include "models.h"
#include "boot8260.h"
#include "mvm8260.h"
#include "scan8260.h"
#include "station8260.h"
#include "station_rx.h"
#include "wpa2.h"
#include "tkip.h"

// Freax kernel interfaces kept as explicit declarations so this C++ TU does
// not depend on the C-only scheduler/spinlock headers.
struct task;
struct spinlock {
    volatile u32 locked;
    const char *name;
    u32 irq_flags;
    void *klass;
};
extern "C"
{
struct task *kthread_create(const char *name, void (*fn)(void *), void *arg);
void sched_sleep_ms(u64 ms);
u64 time_uptime_ns(void);
u64 time_uptime_ms(void);
void *alloc_pages_va(u32 order);
void free_pages_va(void *addr, u32 order);
void spin_lock(struct spinlock *lock);
void spin_unlock(struct spinlock *lock);
u64 spin_lock_irqsave(struct spinlock *lock);
void spin_unlock_irqrestore(struct spinlock *lock, u64 flags);
int printk(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

void *operator new(size_t, void *p) noexcept { return p; }

namespace
{
constexpr u64 DIRECT_MAP = 0xFFFF800000000000ull;
constexpr u32 BAR_BYTES = 0x2000;

enum Command : u32 { CMD_NONE = 0, CMD_SCAN = 1, CMD_CONNECT = 2, CMD_DISCONNECT = 3 };

struct Device {
    u8 bus, slot, func;
    const wifi::Model *model;
    volatile u32 *mmio;
    u32 bar0_size;
    u8 mac[6];
    bool mac_valid;
};

Device g_device;
spinlock g_lock;
volatile u32 g_cmd;
volatile bool g_initial_scan;
volatile bool g_port_online;
volatile bool g_connect_waiting;
volatile bool g_connect_done;
int g_connect_result;
char g_connect_message[96];
char g_cmd_ssid[33];
char g_cmd_pass[64];
alignas(64) uint8_t g_tx_storage[sizeof(wifi::StationEthernetTxQueue)];
wifi::StationEthernetTxQueue *g_tx;
using FreaxRxQueue = wifi::FrameQueue<wifi::ETHERNET_MAX, 64>;
alignas(64) uint8_t g_rxq_storage[sizeof(FreaxRxQueue)];
FreaxRxQueue *g_rxq;
bool g_probed;

void init_lock()
{
    g_lock.locked = 0;
    g_lock.name = "iwlwifi";
    g_lock.irq_flags = 0;
    g_lock.klass = nullptr;
}

void log_msg(const char *fmt, ...)
{
    // Keep the prefix consistent with the rest of the WiFi diagnostics.
    char buf[192];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    __builtin_va_end(ap);
    if (n > 0)
        printk("iwlwifi: %s\n", buf);
}

uint32_t cfg_read_raw(const Device &d, uint32_t reg)
{
    if (reg > 0xfc)
        return 0xffffffffu;
    return pci_config_read32(d.bus, d.slot, d.func, (u16)(reg & 0xfc));
}

void cfg_write_raw(const Device &d, uint32_t reg, uint32_t value)
{
    if (reg > 0xfc)
        return;
    pci_config_write32(d.bus, d.slot, d.func, (u16)(reg & 0xfc), value);
}

uint32_t pci_cb_read(void *context, wifi::PciLocation loc, uint32_t reg)
{
    (void)context;
    if (reg > 0xfc)
        return 0xffffffffu;
    return pci_config_read32(loc.bus, loc.slot, loc.function, (u16)(reg & 0xfc));
}

void pci_cb_write(void *context, wifi::PciLocation loc, uint32_t reg, uint32_t value)
{
    (void)context;
    if (reg > 0xfc)
        return;
    pci_config_write32(loc.bus, loc.slot, loc.function, (u16)(reg & 0xfc), value);
}

uint32_t reg_read_cb(void *context, uint32_t reg)
{
    auto *d = static_cast<Device *>(context);
    if (!d || !d->mmio || reg + 4 > d->bar0_size || (reg & 3))
        return 0xffffffffu;
    return d->mmio[reg >> 2];
}

void reg_write_cb(void *context, uint32_t reg, uint32_t value)
{
    auto *d = static_cast<Device *>(context);
    if (!d || !d->mmio || reg + 4 > d->bar0_size || (reg & 3))
        return;
    d->mmio[reg >> 2] = value;
}

void delay_cb(void *, uint32_t us)
{
    if (us >= 1000) {
        sched_sleep_ms((us + 999u) / 1000u);
        return;
    }
    u64 duration = (u64)us * 1000ull;
    u64 start = time_uptime_ns();
    while (time_uptime_ns() - start < duration)
        __asm__ volatile("pause" ::: "memory");
}

uint64_t now_cb(void *)
{
    return time_uptime_ns() / 1000ull;
}

bool dma_allocate_cb(void *, size_t bytes, size_t alignment, uint64_t max_address,
                     wifi::DmaBuffer *out)
{
    if (!out || !bytes || !alignment || (alignment & (alignment - 1)) ||
        alignment > 4096 || bytes > (4u * 1024u * 1024u))
        return false;
    u32 pages = (u32)((bytes + 4095u) / 4096u);
    u32 order = 0;
    while ((1u << order) < pages)
        order++;
    if (order > 10)
        return false;
    void *va = alloc_pages_va(order);
    if (!va)
        return false;
    u64 phys = (u64)(uintptr_t)va - DIRECT_MAP;
    u64 allocated = (u64)4096u << order;
    if (phys > max_address || bytes - 1 > max_address - phys ||
        allocated > (1ull << 32)) {
        free_pages_va(va, order);
        return false;
    }
    __builtin_memset(va, 0, allocated);
    out->data = va;
    out->physical = phys;
    out->bytes = bytes;
    return true;
}

void dma_release_cb(void *, wifi::DmaBuffer *buffer)
{
    if (!buffer || !buffer->data)
        return;
    u32 order = 0;
    u32 pages = (u32)((buffer->bytes + 4095u) / 4096u);
    while ((1u << order) < pages)
        order++;
    free_pages_va(buffer->data, order);
    buffer->data = nullptr;
    buffer->physical = 0;
    buffer->bytes = 0;
}

// Disable PM/MSI/MSI-X as the reference driver does, verify PCIe and enable
// bus mastering on the endpoint and its bridge path.
bool prepare_pci(Device &d)
{
    if (!d.mmio || d.bar0_size < BAR_BYTES)
        return false;
    u32 status = cfg_read_raw(d, 0x04);
    if (status == 0xffffffffu)
        return false;
    u16 command = (u16)(status & 0xffffu);
    command |= PCI_CMD_MEMORY | PCI_CMD_IRQ;
    command &= (u16)~PCI_CMD_BUS_MASTER;
    pci_config_write16(d.bus, d.slot, d.func, 0x04, command);

    bool express = false;
    if (status & (1u << 20)) {
        u32 pos = cfg_read_raw(d, 0x34) & 0xfcu;
        u64 visited = 0;
        while (pos >= 0x40) {
            u64 bit = 1ull << (pos / 4);
            if (visited & bit)
                break;
            visited |= bit;
            u32 cap = cfg_read_raw(d, pos);
            if (cap == 0xffffffffu)
                break;
            switch (cap & 0xffu) {
            case 0x01: {
                if (pos > 0xf8)
                    break;
                u32 pmcsr = cfg_read_raw(d, pos + 4);
                if (pmcsr == 0xffffffffu)
                    break;
                if (pmcsr & 3u) {
                    cfg_write_raw(d, pos + 4, pmcsr & ~0x8003u);
                    delay_cb(nullptr, 10000);
                }
                break;
            }
            case 0x05:
                cfg_write_raw(d, pos, cap & ~(1u << 16));
                break;
            case 0x11:
                cfg_write_raw(d, pos, cap & ~(1u << 31));
                break;
            case 0x10:
                express = pos <= 0xec;
                break;
            default:
                break;
            }
            pos = (cap >> 8) & 0xfcu;
        }
    }
    if (!express) {
        log_msg("%s: PCIe capability missing", d.model->name);
        return false;
    }
    wifi::PciConfigIo io = { &d, pci_cb_read, pci_cb_write };
    wifi::PciBridgePath path;
    if (!wifi::find_pci_bridge_path(io, d.bus, path)) {
        log_msg("%s: could not resolve PCIe bridge path", d.model->name);
        return false;
    }
    for (unsigned i = 0; i < path.count; i++) {
        uint32_t before = 0, after = 0;
        if (!wifi::enable_pci_bridge_master(io, path.hops[i], before, after)) {
            log_msg("%s: could not enable bridge bus master", d.model->name);
            return false;
        }
    }
    u32 retry = cfg_read_raw(d, 0x40);
    if (retry == 0xffffffffu)
        return false;
    if (retry & 0xff00u)
        cfg_write_raw(d, 0x40, retry & ~0xff00u);
    u16 enable = PCI_CMD_MEMORY | PCI_CMD_BUS_MASTER | PCI_CMD_IRQ;
    pci_config_write16(d.bus, d.slot, d.func, 0x04, (u16)(command | enable));
    u32 after = cfg_read_raw(d, 0x04);
    if (after == 0xffffffffu || (after & enable) != enable) {
        pci_config_write16(d.bus, d.slot, d.func, 0x04, command);
        return false;
    }
    return true;
}

uint8_t *read_firmware(const wifi::Model &model, wifi::FirmwareView &view)
{
    void *buffer = nullptr;
    usize bytes = 0;
    int rc = wifi_firmware_load(model.firmware, &buffer, &bytes);

    if (rc != 0) {
        log_msg("%s: firmware missing: %s (rc=%d)", model.name,
                model.firmware, rc);
        return nullptr;
    }
    auto error = wifi::parse_firmware(buffer, bytes, model, &view);
    if (error != wifi::FirmwareError::None) {
        log_msg("%s: invalid firmware: %s", model.name,
                wifi::firmware_error_string(error));
        wifi_firmware_free(buffer);
        return nullptr;
    }
    return static_cast<uint8_t *>(buffer);
}

struct Profile {
    uint8_t ssid[32];
    size_t ssid_bytes;
    uint8_t pmk[wifi::WPA2_PMK_BYTES];

    void clear()
    {
        wifi::erase_secret(pmk, sizeof(pmk));
        wifi::erase_secret(ssid, sizeof(ssid));
        ssid_bytes = 0;
    }
};

int hexval_c(uint8_t c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

bool configure_profile(Profile &profile, const uint8_t *ssid, size_t ssid_bytes,
                       const uint8_t *psk, size_t psk_bytes)
{
    if (!ssid || !ssid_bytes || ssid_bytes > sizeof(profile.ssid) ||
        !psk || psk_bytes < 8 || psk_bytes > 64)
        return false;
    for (size_t i = 0; i < psk_bytes; i++) {
        if (psk_bytes == 64) {
            if (hexval_c(psk[i]) < 0)
                return false;
        } else if (psk[i] < 32 || psk[i] > 126) {
            return false;
        }
    }
    if (psk_bytes == 64) {
        for (size_t i = 0; i < wifi::WPA2_PMK_BYTES; i++) {
            int hi = hexval_c(psk[2 * i]);
            int lo = hexval_c(psk[2 * i + 1]);

            profile.pmk[i] = (uint8_t)((hi << 4) | lo);
        }
    } else if (!wifi::derive_pmk(psk, psk_bytes, ssid, ssid_bytes,
                                 profile.pmk)) {
        return false;
    }
    __builtin_memcpy(profile.ssid, ssid, ssid_bytes);
    profile.ssid_bytes = ssid_bytes;
    return true;
}

bool describe_connectable(const wifi::Nvm8260 &nvm,
                          const wifi::AccessPoint8260 &ap)
{
    return ap.ssid_bytes && ap.ssid_bytes <= sizeof(ap.ssid) &&
           wifi::supports_wpa2(ap.rsn, ap.rsn_bytes) && ap.dtim_period &&
           ap.rates && !ap.unsupported_basic_rate &&
           wifi::can_associate8260(nvm, ap.channel);
}

void publish_scan(const wifi::Nvm8260 &nvm,
                  const wifi::ScanResults8260 &scan)
{
    const wifi::AccessPoint8260 *order[64];
    unsigned count = scan.count < 64 ? scan.count : 64;

    for (unsigned i = 0; i < count; i++)
        order[i] = &scan.points[i];
    for (unsigned i = 1; i < count; i++) {
        const wifi::AccessPoint8260 *ap = order[i];
        unsigned j = i;

        while (j && ap->rssi_dbm > order[j - 1]->rssi_dbm) {
            order[j] = order[j - 1];
            j--;
        }
        order[j] = ap;
    }
    for (unsigned i = 0; i < count; i++) {
        const auto &ap = *order[i];
        char ssid[33];
        unsigned n = ap.ssid_bytes > 32 ? 32 : ap.ssid_bytes;

        if (!n)
            continue;
        for (unsigned j = 0; j < n; j++) {
            uint8_t c = ap.ssid[j];

            ssid[j] = (c >= 32 && c <= 126) ? (char)c : '?';
        }
        ssid[n] = 0;
        u8 security = wifi::supports_wpa2(ap.rsn, ap.rsn_bytes) ? 1 :
                      ((ap.capabilities & 0x10) ? 2 : 0);
        (void)nvm;
        wifi_scan_note(ssid, (s8)ap.rssi_dbm, security);
    }
}

const wifi::AccessPoint8260 *find_ap(const wifi::Nvm8260 &nvm,
                                     const wifi::ScanResults8260 &scan,
                                     const Profile &profile)
{
    const wifi::AccessPoint8260 *best = nullptr;

    for (unsigned i = 0; i < scan.count; i++) {
        const auto &ap = scan.points[i];

        if (ap.ssid_bytes != profile.ssid_bytes ||
            __builtin_memcmp(ap.ssid, profile.ssid, ap.ssid_bytes) != 0 ||
            !describe_connectable(nvm, ap))
            continue;
        if (!best || ap.rssi_dbm > best->rssi_dbm)
            best = &ap;
    }
    return best;
}

void set_port_online(bool online)
{
    u64 flags = spin_lock_irqsave(&g_lock);
    g_port_online = online;
    if (!online) {
        if (g_tx) g_tx->count = 0;
        if (g_rxq) g_rxq->count = 0;
    }
    spin_unlock_irqrestore(&g_lock, flags);
}

void finish_connect(int result, const char *message)
{
    u64 flags = spin_lock_irqsave(&g_lock);
    g_connect_result = result;
    strlcpy(g_connect_message, message ? message : "", sizeof(g_connect_message));
    g_connect_done = true;
    spin_unlock_irqrestore(&g_lock, flags);
}

void update_mac(const uint8_t mac[6])
{
    u64 flags = spin_lock_irqsave(&g_lock);
    __builtin_memcpy(g_device.mac, mac, 6);
    g_device.mac_valid = true;
    spin_unlock_irqrestore(&g_lock, flags);
}

struct LinkReceive {
    wifi::Wpa2 &security;
    wifi::StationRxQueue queue;
    bool service_during_poll;
    bool notify_connect;
    bool *online_reached;

    explicit LinkReceive(wifi::Wpa2 &s) : security(s) {}

    bool forward(const wifi::EthernetFrame &ethernet)
    {
        if (!ethernet.protected_frame || !g_rxq)
            return false;
        return g_rxq->push(ethernet.data, ethernet.bytes);
    }

    wifi::RxFrame next(wifi::EthernetFrame &ethernet)
    {
        return queue.next([this](const uint8_t *frame, size_t bytes,
                                 wifi::EthernetFrame &out) {
            return security.receive(frame, bytes, out);
        }, ethernet);
    }

    static void receive_mpdu(void *context, const wifi::RxMpdu8260 &mpdu)
    {
        auto &rx = *static_cast<LinkReceive *>(context);
        rx.queue.mpdus.push(mpdu.frame, mpdu.bytes);
        if (!rx.service_during_poll || !rx.queue.needs_service() ||
            g_cmd != CMD_NONE)
            return;
        rx.queue.service_data([&rx](const uint8_t *frame, size_t bytes,
                                    wifi::EthernetFrame &out) {
            return rx.security.receive(frame, bytes, out);
        }, [&rx](const wifi::EthernetFrame &ethernet) {
            return rx.forward(ethernet);
        });
    }
};

alignas(64) uint8_t g_link_frame[wifi::MAX_WIFI_DATA];
wifi::EthernetFrame g_link_ethernet;

wifi::BootError send_eapol(wifi::Station8260 &station, wifi::Wpa2 &security,
                           const uint8_t *mac, const uint8_t *ap,
                           const wifi::KeyResponse &reply)
{
    uint8_t ethernet[wifi::ETHERNET_HEADER + sizeof(reply.data)];
    uint8_t mpdu[wifi::MAX_WIFI_DATA];

    __builtin_memcpy(ethernet, ap, 6);
    __builtin_memcpy(ethernet + 6, mac, 6);
    wifi::put_be16(ethernet + 12, wifi::EAPOL_ETHERTYPE);
    __builtin_memcpy(ethernet + wifi::ETHERNET_HEADER, reply.data, reply.bytes);
    size_t bytes = security.transmit(ethernet, wifi::ETHERNET_HEADER + reply.bytes,
                                     reply.protect, mpdu);
    if (!bytes)
        return wifi::BootError::WpaFailed;
    return station.send(mpdu, bytes);
}

wifi::BootError run_link(wifi::PcieTransport &transport,
                         wifi::Station8260 &station, LinkReceive &receive,
                         const wifi::Nvm8260 &nvm,
                         const wifi::AccessPoint8260 &ap, bool want_connect)
{
    const uint64_t start = transport.now_us();
    auto &security = receive.security;
    auto &incoming = receive.queue.mpdus;
    bool online = false;
    uint8_t (&frame)[wifi::MAX_WIFI_DATA] = g_link_frame;
    wifi::EthernetFrame &ethernet = g_link_ethernet;

    for (;;) {
        if (g_cmd != CMD_NONE)
            return wifi::BootError::None;
        receive.service_during_poll = online;
        auto error = station.poll();
        receive.service_during_poll = false;
        if (error != wifi::BootError::None) {
            if (error == wifi::BootError::Disconnected)
                log_msg("link stopped: %s", wifi::boot_error_string(error));
            return !online && error == wifi::BootError::Disconnected ?
                   wifi::BootError::WpaFailed : error;
        }
        const uint64_t now = transport.now_us();
        if (!online && now - start >= 10000000ull)
            return wifi::BootError::WpaTimeout;
        for (unsigned i = 0; i < wifi::TX_RX_SLOTS; i++) {
            const auto next = receive.next(ethernet);

            if (next == wifi::RxFrame::Empty)
                break;
            if (next == wifi::RxFrame::Invalid)
                continue;
            if (wifi::get_be16(ethernet.data + 12) == wifi::EAPOL_ETHERTYPE) {
                wifi::KeyResponse reply;
                const bool accepted = security.handle_key(
                    ethernet.data + wifi::ETHERNET_HEADER,
                    ethernet.bytes - wifi::ETHERNET_HEADER,
                    ethernet.protected_frame, reply);

                if (!accepted)
                    continue;
                error = send_eapol(station, security, nvm.mac, ap.bssid, reply);
                if (error == wifi::BootError::TxRejected)
                    continue;
                if (error != wifi::BootError::None)
                    return error;
                if (reply.authorizes_port && !online) {
                    if (g_cmd != CMD_NONE)
                        return wifi::BootError::None;
                    online = true;
                    if (receive.online_reached)
                        *receive.online_reached = true;
                    set_port_online(true);
                    if (receive.notify_connect)
                        finish_connect(0, "connected");
                    log_msg("%s: WPA2 port authorized on channel %u",
                            g_device.model->name, (unsigned)ap.channel);
                }
            } else if (online) {
                receive.forward(ethernet);
            }
        }
        if (online) {
            for (unsigned i = 0; i < 16; i++) {
                int n = g_rxq->pop(g_link_ethernet.data,
                                   sizeof(g_link_ethernet.data));
                if (n <= 0)
                    break;
                wifi_net_rx(g_link_ethernet.data, (usize)n);
            }
        }
        int tx_bytes = 0;
        if (online) {
            u64 flags = spin_lock_irqsave(&g_lock);
            tx_bytes = g_tx ? g_tx->pop(ethernet.data, sizeof(ethernet.data)) : 0;
            spin_unlock_irqrestore(&g_lock, flags);
        }
        if (tx_bytes > 0) {
            size_t bytes = security.transmit(ethernet.data, (size_t)tx_bytes,
                                             true, frame);
            if (!bytes)
                return wifi::BootError::WpaFailed;
            receive.service_during_poll = true;
            error = station.send(frame, bytes);
            receive.service_during_poll = false;
            if (error != wifi::BootError::None &&
                error != wifi::BootError::TxRejected)
                return error;
        } else if (!incoming.count) {
            transport.delay_us(1000);
        }
    }
}

// Large core objects live in static storage: Freax kernel threads have 16 KiB
// stacks while Mvm8260 alone embeds ~80 KiB of calibration state.
alignas(64) uint8_t g_boot_storage[sizeof(wifi::Boot8260)];
alignas(64) uint8_t g_mvm_storage[sizeof(wifi::Mvm8260)];
alignas(64) uint8_t g_link_storage[sizeof(LinkReceive)];
wifi::FirmwareView g_firmware_view;
wifi::ScanResults8260 g_scan_results;

struct AttemptOutcome {
    int error;
    bool online_reached;
    char message[96];
};

void set_outcome(AttemptOutcome &out, int error, const char *message)
{
    out.error = error;
    strlcpy(out.message, message ? message : "", sizeof(out.message));
}

int scan_and_connect(Device &d, wifi::PcieTransport &transport,
                     wifi::Boot8260 &boot, const wifi::FirmwareView &firmware,
                     Profile *profile, bool want_connect, bool scan_visible,
                     AttemptOutcome &out)
{
    auto *mvm = new (g_mvm_storage) wifi::Mvm8260(boot, transport);
    auto error = mvm->initialize(firmware);

    if (error != wifi::BootError::None) {
        const char *desc = error == wifi::BootError::Hardware ?
            wifi::hardware_error_string(mvm->hardware_error() !=
                                        wifi::HardwareError::None ?
                                        mvm->hardware_error() :
                                        boot.hardware_error()) :
            wifi::boot_error_string(error);
        log_msg("%s: %s failed: %s", d.model->name, mvm->step(), desc);
        set_outcome(out, -EIO, desc);
        return -EIO;
    }
    const auto &nvm = mvm->nvm();

    update_mac(nvm.mac);
    log_msg("%s: runtime PHY ready, firmware %u.%u, NVM %04x, mac %02x:%02x:%02x:%02x:%02x:%02x",
            d.model->name, boot.alive().version_major,
            boot.alive().version_minor, (unsigned)nvm.version,
            nvm.mac[0], nvm.mac[1], nvm.mac[2], nvm.mac[3], nvm.mac[4],
            nvm.mac[5]);

    wifi::Scan8260 scanner(boot, transport);
    __builtin_memset(&g_scan_results, 0, sizeof(g_scan_results));
    error = scanner.run(firmware, nvm, g_scan_results);
    if (error != wifi::BootError::None) {
        const auto progress = scanner.progress();
        log_msg("%s: %s failed: %s (channels=%u PHY=%u frames=%u beacons=%u)",
                d.model->name, scanner.step(), wifi::boot_error_string(error),
                progress.channels, progress.valid_phy, progress.frames,
                progress.decoded_beacons);
        set_outcome(out, -EIO, wifi::boot_error_string(error));
        return -EIO;
    }
    publish_scan(nvm, g_scan_results);
    if (!profile || !want_connect)
        return 0;

    const auto *ap = find_ap(nvm, g_scan_results, *profile);
    if (!ap) {
        log_msg("%s: configured WPA2 network not found on an active channel",
                d.model->name);
        set_outcome(out, -ENOENT, "configured WPA2 network not found");
        return -ENOENT;
    }
    uint8_t nonce[wifi::WPA2_NONCE_BYTES];
    if (random_bytes(nonce, sizeof(nonce)) != (int)sizeof(nonce)) {
        wifi::erase_secret(nonce, sizeof(nonce));
        set_outcome(out, -EIO, "secure random source unavailable");
        return -EIO;
    }
    wifi::Wpa2 security(nvm.mac, ap->bssid, profile->pmk, nonce, ap->rsn,
                        ap->rsn_bytes);
    wifi::erase_secret(nonce, sizeof(nonce));
    profile->clear();
    if (!security.association_rsn()) {
        set_outcome(out, -EOPNOTSUPP, "AP does not advertise WPA2-PSK CCMP");
        return -EOPNOTSUPP;
    }
    auto *receive = new (g_link_storage) LinkReceive(security);
    receive->service_during_poll = false;
    receive->notify_connect = true;
    receive->online_reached = &out.online_reached;
    wifi::Station8260 station(boot, transport, nvm, *ap);
    error = station.associate(firmware, security.association_rsn(),
                              wifi::WPA2_RSN_IE_BYTES,
                              LinkReceive::receive_mpdu, receive);
    if (error == wifi::BootError::None && g_cmd == CMD_NONE) {
        error = run_link(transport, station, *receive, nvm, *ap, true);
        if (error != wifi::BootError::None && !out.online_reached) {
            log_msg("%s: station link: %s", d.model->name,
                    wifi::boot_error_string(error));
            set_outcome(out, -EIO, wifi::boot_error_string(error));
        } else if (error == wifi::BootError::None && !out.online_reached) {
            set_outcome(out, -ECONNABORTED, "disconnected before authorization");
        }
    } else if (error != wifi::BootError::None) {
        log_msg("%s: %s: %s (status=%u)", d.model->name, station.step(),
                wifi::boot_error_string(error),
                (unsigned)station.response_status());
        set_outcome(out, -EIO, wifi::boot_error_string(error));
    } else if (!out.online_reached) {
        set_outcome(out, -ECONNABORTED, "disconnected before authorization");
    }
    return out.error;
}

int run_attempt(Device &d, Profile *profile, bool want_connect,
                bool scan_visible, AttemptOutcome &out)
{
    __builtin_memset(&out, 0, sizeof(out));
    auto *image = read_firmware(*d.model, g_firmware_view);
    if (!image) {
        set_outcome(out, -ENOENT, "firmware unavailable");
        return -ENOENT;
    }
    int rc = -EIO;

    if (!prepare_pci(d)) {
        log_msg("%s: PCIe setup failed", d.model->name);
        set_outcome(out, -EIO, "PCIe setup failed");
    } else {
        wifi::RegisterIo reg = { &d, reg_read_cb, reg_write_cb, delay_cb, now_cb };
        wifi::PcieTransport transport(*d.model, reg);
        wifi::DmaAllocator alloc = { nullptr, dma_allocate_cb, dma_release_cb };
        auto *boot = new (g_boot_storage) wifi::Boot8260(transport, alloc);
        rc = scan_and_connect(d, transport, *boot, g_firmware_view, profile,
                              want_connect, scan_visible, out);
        wifi::HardwareError stop = boot->shutdown();
        if (stop != wifi::HardwareError::None) {
            log_msg("%s: shutdown: %s; keeping DMA pinned", d.model->name,
                    wifi::hardware_error_string(stop));
            while (stop != wifi::HardwareError::None) {
                sched_sleep_ms(1000);
                stop = boot->shutdown();
            }
        }
        u32 cmd = cfg_read_raw(d, 0x04);
        if (cmd != 0xffffffffu)
            pci_config_write16(d.bus, d.slot, d.func, 0x04,
                               (u16)((cmd & 0xffffu) & ~PCI_CMD_BUS_MASTER));
        rc = out.error;
    }
    wifi_firmware_free(image);
    return rc;
}

void worker(void *)
{
    for (;;) {
        u32 cmd = CMD_NONE;
        char ssid[33];
        char pass[64];
        bool scan_only = false;
        bool run = false;

        ssid[0] = 0;
        pass[0] = 0;
        u64 flags = spin_lock_irqsave(&g_lock);
        if (g_cmd == CMD_DISCONNECT) {
            g_cmd = CMD_NONE;
        } else if (g_cmd == CMD_SCAN) {
            g_cmd = CMD_NONE;
            g_initial_scan = false;
            scan_only = true;
            run = true;
        } else if (g_cmd == CMD_CONNECT) {
            g_cmd = CMD_NONE;
            g_initial_scan = false;
            strlcpy(ssid, g_cmd_ssid, sizeof(ssid));
            strlcpy(pass, g_cmd_pass, sizeof(pass));
            cmd = CMD_CONNECT;
            run = true;
        } else if (g_initial_scan) {
            g_initial_scan = false;
            scan_only = true;
            run = true;
        }
        spin_unlock_irqrestore(&g_lock, flags);
        if (!run) {
            sched_sleep_ms(20);
            continue;
        }
        if (scan_only)
            wifi_scan_started();

        Profile profile = {};
        bool want_connect = false;
        bool profile_ok = true;
        if (cmd == CMD_CONNECT) {
            want_connect = true;
            profile_ok = configure_profile(profile, (const uint8_t *)ssid,
                                           strlen(ssid),
                                           (const uint8_t *)pass,
                                           strlen(pass));
            wifi::erase_secret(pass, sizeof(pass));
            if (!profile_ok) {
                log_msg("invalid WPA2 credentials");
                finish_connect(-EINVAL, "invalid WPA2 credentials");
                if (scan_only)
                    wifi_scan_finished();
                continue;
            }
        }
        AttemptOutcome out = {};
        int rc = run_attempt(g_device, want_connect ? &profile : nullptr,
                             want_connect, scan_only, out);
        profile.clear();
        if (scan_only)
            wifi_scan_finished();
        if (want_connect && !out.online_reached) {
            if (!out.message[0])
                set_outcome(out, rc ? rc : -EIO, "association failed");
            finish_connect(out.error ? out.error : -EIO, out.message);
        }
        set_port_online(false);
    }
}

int radio_scan()
{
    u64 flags = spin_lock_irqsave(&g_lock);

    if (!g_probed) {
        spin_unlock_irqrestore(&g_lock, flags);
        return -ENODEV;
    }
    if (g_port_online) {
        spin_unlock_irqrestore(&g_lock, flags);
        return -EISCONN;
    }
    if (g_cmd != CMD_NONE) {
        spin_unlock_irqrestore(&g_lock, flags);
        return -EBUSY;
    }
    g_cmd = CMD_SCAN;
    spin_unlock_irqrestore(&g_lock, flags);
    return 0;
}

int radio_connect(const char *ssid, const char *pass, char *err, usize cap)
{
    u64 flags;

    if (!ssid || !ssid[0] || strlen(ssid) > 32 || !pass) {
        if (err && cap)
            snprintf(err, cap, "invalid SSID");
        return -EINVAL;
    }
    if (strlen(pass) < 8 || strlen(pass) > 63) {
        if (err && cap)
            snprintf(err, cap, "WPA2 passphrase must be 8-63 characters");
        return -EINVAL;
    }
    flags = spin_lock_irqsave(&g_lock);
    if (!g_probed || !g_device.model) {
        spin_unlock_irqrestore(&g_lock, flags);
        if (err && cap)
            snprintf(err, cap, "no iwlwifi adapter");
        return -ENODEV;
    }
    if (g_port_online) {
        spin_unlock_irqrestore(&g_lock, flags);
        if (err && cap)
            snprintf(err, cap, "already connected");
        return -EISCONN;
    }
    if (g_cmd != CMD_NONE || g_connect_waiting) {
        spin_unlock_irqrestore(&g_lock, flags);
        if (err && cap)
            snprintf(err, cap, "WiFi busy");
        return -EBUSY;
    }
    strlcpy(g_cmd_ssid, ssid, sizeof(g_cmd_ssid));
    strlcpy(g_cmd_pass, pass, sizeof(g_cmd_pass));
    g_connect_done = false;
    g_connect_result = -EIO;
    g_connect_message[0] = 0;
    g_connect_waiting = true;
    g_cmd = CMD_CONNECT;
    spin_unlock_irqrestore(&g_lock, flags);

    u64 deadline = time_uptime_ms() + 45000ull;
    int result = -ETIMEDOUT;
    char message[96] = "connect timed out";

    for (;;) {
        flags = spin_lock_irqsave(&g_lock);
        bool done = g_connect_done;
        int r = g_connect_result;
        if (done)
            strlcpy(message, g_connect_message, sizeof(message));
        spin_unlock_irqrestore(&g_lock, flags);
        if (done) {
            result = r;
            break;
        }
        if (time_uptime_ms() >= deadline)
            break;
        sched_sleep_ms(10);
    }
    flags = spin_lock_irqsave(&g_lock);
    g_connect_waiting = false;
    if (result == -ETIMEDOUT && g_cmd == CMD_CONNECT)
        g_cmd = CMD_DISCONNECT;
    strlcpy(g_connect_message, message, sizeof(g_connect_message));
    spin_unlock_irqrestore(&g_lock, flags);
    if (err && cap)
        snprintf(err, cap, "%s", message);
    return result;
}

void radio_disconnect()
{
    u64 flags = spin_lock_irqsave(&g_lock);

    if (g_connect_waiting && !g_connect_done) {
        g_connect_result = -ECONNABORTED;
        strlcpy(g_connect_message, "disconnected", sizeof(g_connect_message));
        g_connect_done = true;
    }
    g_cmd = CMD_DISCONNECT;
    g_port_online = false;
    if (g_tx) g_tx->count = 0;
    if (g_rxq) g_rxq->count = 0;
    spin_unlock_irqrestore(&g_lock, flags);
}

int radio_get_mac(u8 out[6])
{
    u64 flags = spin_lock_irqsave(&g_lock);
    bool valid = g_device.mac_valid;
    u8 mac[6];

    __builtin_memcpy(mac, g_device.mac, 6);
    spin_unlock_irqrestore(&g_lock, flags);
    if (!valid || !out)
        return -ENODEV;
    __builtin_memcpy(out, mac, 6);
    return 0;
}

int radio_tx_net(const void *frame, usize len)
{
    if (!frame || len < wifi::ETHERNET_HEADER || len > wifi::ETHERNET_MAX)
        return -EINVAL;
    u64 flags = spin_lock_irqsave(&g_lock);
    if (!g_port_online) {
        spin_unlock_irqrestore(&g_lock, flags);
        return -ENETDOWN;
    }
    bool queued = g_tx && g_tx->push(frame, len);
    spin_unlock_irqrestore(&g_lock, flags);
    return queued ? 0 : -ENOBUFS;
}

const wifi_radio_ops g_radio_ops = {
    radio_scan,
    radio_connect,
    radio_disconnect,
    radio_get_mac,
    radio_tx_net,
    false,
};
} // namespace

// Called from wifi_pci_init() after BAR0 has been mapped uncached.
extern "C" int realwifi_probe(u8 bus, u8 slot, u8 func, u64 bar0_mapped,
                                u32 bar0_size)
{
    if (g_probed)
        return 0;
    if (!bar0_mapped || bar0_size < BAR_BYTES)
        return -EINVAL;
    u32 id = pci_config_read32(bus, slot, func, 0x00);
    u16 vendor = (u16)(id & 0xffffu);
    u16 device = (u16)(id >> 16);
    u32 subsys = pci_config_read32(bus, slot, func, 0x2c);
    const auto *model = wifi::find_model(vendor, device, (u16)(subsys >> 16));

    if (!model || model->family != wifi::DeviceFamily::Intel8000)
        return -ENODEV;
    if (wifi_radio_present())
        return -EBUSY;
    init_lock();
    g_tx = new (g_tx_storage) wifi::StationEthernetTxQueue();
    g_rxq = new (g_rxq_storage) FreaxRxQueue();
    g_device.bus = bus;
    g_device.slot = slot;
    g_device.func = func;
    g_device.model = model;
    g_device.mmio = reinterpret_cast<volatile u32 *>((uintptr_t)bar0_mapped);
    g_device.bar0_size = bar0_size;
    g_device.mac_valid = false;
    __builtin_memset(g_device.mac, 0, sizeof(g_device.mac));
    __builtin_memset(g_cmd_ssid, 0, sizeof(g_cmd_ssid));
    __builtin_memset(g_cmd_pass, 0, sizeof(g_cmd_pass));
    g_cmd = CMD_NONE;
    g_initial_scan = true;
    g_port_online = false;
    g_connect_waiting = false;
    g_connect_done = false;
    g_connect_result = -EIO;
    g_connect_message[0] = 0;
    g_probed = true;
    wifi_radio_register(model->name, &g_radio_ops);
    if (!kthread_create("iwlwifi", worker, &g_device)) {
        g_probed = false;
        wifi_radio_unregister();
        log_msg("%s: could not start driver worker", model->name);
        return -ENOMEM;
    }
    log_msg("%s: PCIe 8260 driver registered (active scan/connect worker)", model->name);
    return 0;
}
