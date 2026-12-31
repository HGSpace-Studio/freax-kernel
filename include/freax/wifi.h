#ifndef FREAX_WIFI_H
#define FREAX_WIFI_H

#include <freax/types.h>

#define WPA_PMK_LEN 32
#define WPA_PTK_LEN 48
#define WPA_MIC_LEN 16
#define WPA_NONCE_LEN 32
#define WPA_MAC_LEN 6

/* Derive the 256-bit WPA/WPA2-PSK PMK from an ASCII passphrase and SSID. */
int wpa_pbkdf2_sha1(const char *passphrase, const u8 *ssid, usize ssid_len,
                    u8 pmk[WPA_PMK_LEN]);
/* Parse a 64-hex-character raw PMK instead of a passphrase. */
int wpa_parse_hex_pmk(const char *hex, u8 pmk[WPA_PMK_LEN]);

/* WPA2 PRF (HMAC-SHA1 based); used for PTK derivation. */
int wpa_prf(const u8 *key, usize key_len, const char *label,
            const u8 *data, usize data_len, u8 *out, usize out_len);

/* Derive the 384-bit CCMP PTK from PMK, MAC addresses and nonces. */
int wpa_derive_ptk(const u8 pmk[WPA_PMK_LEN],
                   const u8 authenticator[WPA_MAC_LEN],
                   const u8 supplicant[WPA_MAC_LEN],
                   const u8 anonce[WPA_NONCE_LEN],
                   const u8 snonce[WPA_NONCE_LEN],
                   u8 ptk[WPA_PTK_LEN]);

/* Generic HMAC-SHA1 helper used by the WPA2 supplicant and CCMP tests. */
int wpa_hmac_sha1(const u8 *key, usize key_len, const u8 *data,
                  usize data_len, u8 out[20]);

/* EAPOL-Key MIC: HMAC-SHA1(KCK, frame) truncated to 16 bytes. */
int wpa_eapol_mic(const u8 kck[16], const u8 *frame, usize frame_len,
                  u8 mic[WPA_MIC_LEN]);
int wpa_eapol_mic_check(const u8 kck[16], const u8 *frame, usize frame_len,
                        const u8 expect[WPA_MIC_LEN]);

/* WPA2 CCMP (AES-128-CCM, 8-byte MIC) data-frame protection.  The output of
 * wpa_ccmp_encrypt() is the complete 802.11 MPDU: original MAC header, 8-byte
 * CCMP header, ciphertext and 8-byte MIC.  pn is the 48-bit packet number. */
#define WPA_CCMP_HDR_LEN 8
#define WPA_CCMP_MIC_LEN 8
int wpa_ccmp_encrypt(const u8 tk[16], const u8 *hdr, usize hdr_len,
                     const u8 *payload, usize len, u64 pn,
                     u8 *out, usize cap, usize *out_len);
int wpa_ccmp_decrypt(const u8 tk[16], const u8 *frame, usize frame_len,
                     usize hdr_len, u8 *plain, usize cap,
                     usize *plain_len, u64 *pn);

/* WPA2-PSK 4-way handshake and 802.11 association helpers used by the
 * station supplicant (net/wifi_sta.c). */
#define WPA_EAPOL_KEY_BASE_LEN 100
#define WPA_EAPOL_KEY_MAX 512
#define WPA_RSN_IE_LEN 22
struct wpa_4way_ctx {
    u8 pmk[WPA_PMK_LEN];
    u8 ptk[WPA_PTK_LEN];
    u8 aa[WPA_MAC_LEN];
    u8 spa[WPA_MAC_LEN];
    u8 anonce[WPA_NONCE_LEN];
    u8 snonce[WPA_NONCE_LEN];
    u8 replay[8];
    u8 ptk_ready;
    u8 done;
    u8 snonce_set;
};
void wpa_4way_init(struct wpa_4way_ctx *ctx, const u8 pmk[WPA_PMK_LEN],
                   const u8 aa[WPA_MAC_LEN], const u8 spa[WPA_MAC_LEN]);
void wpa_4way_set_snonce(struct wpa_4way_ctx *ctx,
                         const u8 snonce[WPA_NONCE_LEN]);
int wpa_4way_handle_m1(struct wpa_4way_ctx *ctx, const u8 *eapol, usize len,
                       u8 *out_m2, usize cap, usize *out_len);
int wpa_4way_handle_m3(struct wpa_4way_ctx *ctx, const u8 *eapol, usize len,
                       u8 *out_m4, usize cap, usize *out_len);
int wifi_auth_build_req(const u8 spa[6], const u8 bssid[6], u16 seq,
                        u8 *out, usize cap, usize *out_len);
int wifi_assoc_build_req(const u8 spa[6], const u8 bssid[6],
                         const char *ssid, int rsn, u8 *out, usize cap,
                         usize *out_len);
int wifi_assoc_parse_auth(const u8 *frame, usize len, u16 *seq, u16 *status);
int wifi_assoc_parse_resp(const u8 *frame, usize len, u16 *aid, u16 *status);

#define WIFI_SSID_MAX 32
#define WIFI_MAX_APS 16

/* WiFi manager core between procfs/UI and radio drivers. */
struct wifi_radio_ops {
    int (*scan)(void);
    int (*connect)(const char *ssid, const char *pass, char *err, usize cap);
    void (*disconnect)(void);
    /* Optional data-path hooks: when a radio supports carrying Ethernet
     * frames, the WiFi core exposes a wlan0 netdev. */
    int (*get_mac)(u8 out[6]);
    int (*tx_net)(const void *frame, usize len);
    /* Virtual test radio: redirect eth0 RX into wlan0 so the full network
     * stack path is exercised (never used for a physical radio). */
    bool bridge_eth;
};

void wifi_radio_register(const char *name, const struct wifi_radio_ops *ops);
void wifi_radio_unregister(void);
bool wifi_radio_present(void);
void wifi_scan_started(void);
void wifi_scan_note(const char *ssid, s8 rssi, u8 security);
void wifi_scan_finished(void);
int wifi_connect_start(const char *ssid, const char *pass, char *err, usize cap);
void wifi_disconnect(void);
/* Feed a decapsulated Ethernet frame received from the connected radio into
 * the Freax network stack via the wlan0 netdev. */
void wifi_net_rx(const void *frame, usize len);
usize wifi_proc_dump(char *buf, usize cap);
int wifi_proc_command(const char *cmd, usize len);

/* Built-in virtual test radio for workflow validation (never claimed as real
 * WiFi hardware); attached explicitly via proc command "simon". */
int wifi_sim_attach(void);
void wifi_sim_detach(void);

/* PCI Wi-Fi hardware detection and firmware loading framework.
 * Detection records adapters, maps BAR0 and feeds family drivers; MT7922
 * reaches firmware/MCU/scan bring-up and Intel 8260 registers a real
 * scan/associate/WPA2 station driver via realwifi_probe(). */
#define WIFI_FIRMWARE_MAX (4u * 1024u * 1024u)

int wifi_pci_init(void);
u32 wifi_pci_hw_count(void);
usize wifi_pci_proc_dump(char *buf, usize cap);

/* MediaTek MT7922 (14c3:0616) PCIe driver.
 * mt7922_probe() takes the BAR0 direct-map virtual address mapped by
 * wifi_pci.c and runs the mt76 firmware/MCU bring-up. A staged scan milestone
 * adds MCU UNI/CE command TX and WFDMA RX event dispatch (scan done events,
 * 802.11 beacon/probe-response parsing). wifi_radio_ops are registered only
 * if probe reaches MCU_READY on real hardware; the scan op sends a real
 * MCU START_HW_SCAN request and connect is a safe skeleton returning -ENOTSUP
 * (no 802.11 association/WPA/data path yet). Without hardware the driver
 * stays absent and never logs or touches the WiFi core. */
int mt7922_probe(u8 bus, u8 slot, u8 func, u64 bar0_mapped, u32 bar0_size);
usize mt7922_proc_dump(char *buf, usize cap);
/* Intel Wireless-AC 8260 (Freax device IDs 24f3/24f4) PCIe driver adapted
 * from the open-source Freax kmod/wifi. Probe registers radio ops and starts a
 * worker that boots iwlwifi-8000C-36 firmware, scans, associates and runs the
 * WPA2 station. */
int realwifi_probe(u8 bus, u8 slot, u8 func, u64 bar0_mapped, u32 bar0_size);
/* Read /lib/firmware/<name> (or /firmware/<name>) into bounded kernel memory.
 * Returns 0 with out/len set, or -ENOENT when the file is absent. */
int wifi_firmware_load(const char *name, void **out, usize *len);
void wifi_firmware_free(void *buf);

#endif
