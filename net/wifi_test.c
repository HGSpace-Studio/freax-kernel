#include <freax/wifi.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/printk.h>
#include <freax/netdev.h>
#include <freax/net.h>

/* Explicit virtual test radio used to validate the scan/selection/password/
 * handshake workflow without claiming support for any physical WiFi chip. */

static int sim_scan(void)
{
    wifi_scan_started();
    wifi_scan_note("FreaxLab", -42, 1);
    wifi_scan_note("FreaxGuest", -57, 0);
    wifi_scan_finished();
    return 0;
}

static int sim_connect(const char *ssid, const char *pass, char *err, usize cap)
{
    u8 pmk[WPA_PMK_LEN];
    u8 expect[WPA_PMK_LEN];
    u8 ptk[WPA_PTK_LEN];
    u8 mic[WPA_MIC_LEN];
    u8 frame[32];
    static const u8 aa[WPA_MAC_LEN] = { 0x02, 0x46, 0x52, 0x45, 0x41, 0x58 };
    static const u8 spa[WPA_MAC_LEN] = { 0x02, 0x46, 0x52, 0x53, 0x54, 0x41 };
    u8 anonce[WPA_NONCE_LEN];
    u8 snonce[WPA_NONCE_LEN];

    if (!strcmp(ssid, "FreaxGuest"))
        return 0;
    if (strcmp(ssid, "FreaxLab")) {
        if (err && cap)
            snprintf(err, cap, "network not found");
        return -ENOENT;
    }
    if (wpa_parse_hex_pmk("0c8585d43fcfee696fae70bfe31a5c53"
                          "beb2a96306b34ec4f8da04918a55ab71", expect) != 0) {
        if (err && cap)
            snprintf(err, cap, "invalid test PMK");
        return -EIO;
    }
    if (wpa_pbkdf2_sha1(pass ? pass : "", (const u8 *)ssid, strlen(ssid),
                        pmk) != 0 ||
        memcmp(pmk, expect, WPA_PMK_LEN) != 0) {
        if (err && cap)
            snprintf(err, cap, "authentication failed (wrong password)");
        return -EACCES;
    }
    for (int i = 0; i < WPA_NONCE_LEN; i++) {
        anonce[i] = (u8)(0x20 + i);
        snonce[i] = (u8)(0xf0 - i);
    }
    if (wpa_derive_ptk(pmk, aa, spa, anonce, snonce, ptk) != 0) {
        if (err && cap)
            snprintf(err, cap, "PTK derivation failed");
        return -EIO;
    }
    for (int i = 0; i < (int)sizeof(frame); i++)
        frame[i] = (u8)(0x10 + i);
    if (wpa_eapol_mic(ptk, frame, sizeof(frame), mic) != 0 ||
        wpa_eapol_mic_check(ptk, frame, sizeof(frame), mic) != 0) {
        if (err && cap)
            snprintf(err, cap, "4-way handshake MIC failed");
        return -EACCES;
    }
    /* Exercise the real 4-way handshake + CCMP path with the virtual AP. */
    {
        struct wpa_4way_ctx hs;
        u8 m1[100], m2[160], m3[100], m4[160];
        u8 hdr[24], payload[16], enc[80], dec[16];
        usize m2_len = 0, m4_len = 0, enc_len = 0, dec_len = 0;
        u64 pn = 0;

        memset(m1, 0, sizeof(m1));
        m1[0] = 2;
        m1[1] = 3;
        m1[3] = 96;
        m1[5] = 2;
        m1[7] = 0x8a;
        m1[10] = 1;
        memcpy(m1 + 18, anonce, 32);
        wpa_4way_init(&hs, pmk, aa, spa);
        wpa_4way_set_snonce(&hs, snonce);
        if (wpa_4way_handle_m1(&hs, m1, sizeof(m1), m2, sizeof(m2),
                               &m2_len) != 0 || !hs.ptk_ready) {
            if (err && cap)
                snprintf(err, cap, "4-way M1/M2 failed");
            return -EACCES;
        }
        memset(m3, 0, sizeof(m3));
        m3[0] = 2;
        m3[1] = 3;
        m3[3] = 96;
        m3[5] = 2;
        m3[6] = 0x03;
        m3[7] = 0xca;
        m3[10] = 2;
        memcpy(m3 + 18, anonce, 32);
        wpa_eapol_mic(hs.ptk, m3, sizeof(m3), m3 + 82);
        if (wpa_4way_handle_m3(&hs, m3, sizeof(m3), m4, sizeof(m4),
                               &m4_len) != 0 || !hs.done) {
            if (err && cap)
                snprintf(err, cap, "4-way M3/M4 failed");
            return -EACCES;
        }
        memset(hdr, 0, sizeof(hdr));
        hdr[0] = 0x08;
        hdr[1] = 0x01;
        memcpy(hdr + 4, aa, 6);
        memcpy(hdr + 10, spa, 6);
        memcpy(hdr + 16, aa, 6);
        for (int i = 0; i < 16; i++)
            payload[i] = (u8)(0x30 + i);
        if (wpa_ccmp_encrypt(hs.ptk + 32, hdr, 24, payload, 16, 1,
                             enc, sizeof(enc), &enc_len) != 0 ||
            wpa_ccmp_decrypt(hs.ptk + 32, enc, enc_len, 24, dec, sizeof(dec),
                             &dec_len, &pn) != 0 ||
            dec_len != 16 || pn != 1 || memcmp(dec, payload, 16) != 0) {
            if (err && cap)
                snprintf(err, cap, "CCMP data protection failed");
            return -EACCES;
        }
    }
    /* Confirm the derived KCK/TK are not all-zero. */
    {
        u8 any = 0;

        for (int i = 0; i < WPA_PTK_LEN; i++)
            any |= ptk[i];
        if (!any) {
            if (err && cap)
                snprintf(err, cap, "empty PTK");
            return -EACCES;
        }
    }
    if (err && cap)
        snprintf(err, cap, "connected");
    return 0;
}

static void sim_disconnect(void)
{
}

/* Virtual radio test data path: frames are handed to the real wired NIC,
 * proving the wlan0 netdev/DHCP/Internet path without pretending to be
 * physical WiFi hardware.  The virtual station shares eth0's MAC so replies
 * are accepted by the emulated NIC unicast filter. */
static int sim_get_mac(u8 out[6])
{
    struct netdev *eth = netdev_by_name("eth0");

    if (!eth)
        return -ENODEV;
    memcpy(out, eth->mac, 6);
    return 0;
}

static int sim_tx_net(const void *frame, usize len)
{
    struct netdev *eth = netdev_by_name("eth0");

    if (!eth)
        return -ENODEV;
    return netdev_send(eth, frame, len);
}

static const struct wifi_radio_ops sim_ops = {
    .scan = sim_scan,
    .connect = sim_connect,
    .disconnect = sim_disconnect,
    .get_mac = sim_get_mac,
    .tx_net = sim_tx_net,
    .bridge_eth = true,
};

int wifi_sim_attach(void)
{
    if (wifi_radio_present())
        return -EBUSY;
    wifi_radio_register("Freax virtual WiFi test radio", &sim_ops);
    return sim_scan();
}

void wifi_sim_detach(void)
{
    if (wifi_radio_present())
        wifi_radio_unregister();
}
