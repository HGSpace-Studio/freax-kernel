/* WPA2-PSK station protocol helpers: 802.11 authentication/association frame
 * construction and parsing, and the EAPOL-Key 4-way handshake state machine.
 * Hardware-independent so the radio driver only needs to transport frames and
 * program the resulting PTK/CCMP key. */
#include <freax/wifi.h>
#include <freax/string.h>
#include <freax/random.h>

static u16 get_be16(const u8 *p)
{
    return (u16)(((u16)p[0] << 8) | p[1]);
}

static void put_be16(u8 *p, u16 v)
{
    p[0] = (u8)(v >> 8);
    p[1] = (u8)v;
}

static u16 get_le16(const u8 *p)
{
    return (u16)(p[0] | ((u16)p[1] << 8));
}

static void put_le16(u8 *p, u16 v)
{
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
}

void wpa_4way_init(struct wpa_4way_ctx *ctx, const u8 pmk[WPA_PMK_LEN],
                   const u8 aa[WPA_MAC_LEN], const u8 spa[WPA_MAC_LEN])
{
    if (!ctx)
        return;
    memset(ctx, 0, sizeof(*ctx));
    if (pmk)
        memcpy(ctx->pmk, pmk, WPA_PMK_LEN);
    if (aa)
        memcpy(ctx->aa, aa, WPA_MAC_LEN);
    if (spa)
        memcpy(ctx->spa, spa, WPA_MAC_LEN);
}

void wpa_4way_set_snonce(struct wpa_4way_ctx *ctx,
                         const u8 snonce[WPA_NONCE_LEN])
{
    if (!ctx || !snonce)
        return;
    memcpy(ctx->snonce, snonce, WPA_NONCE_LEN);
    ctx->snonce_set = 1;
}

static void put_rsn_ie(u8 *p)
{
    static const u8 rsn[WPA_RSN_IE_LEN] = {
        0x30, 0x14, 0x01, 0x00,
        0x00, 0x0f, 0xac, 0x04,             /* group CCMP */
        0x01, 0x00, 0x00, 0x0f, 0xac, 0x04, /* pairwise CCMP */
        0x01, 0x00, 0x00, 0x0f, 0xac, 0x02, /* AKM PSK */
        0x00, 0x00,                          /* RSN capabilities */
    };

    memcpy(p, rsn, WPA_RSN_IE_LEN);
}

static int eapol_check(const u8 *eapol, usize len, u16 *key_info)
{
    u16 body_len;

    if (!eapol || len < WPA_EAPOL_KEY_BASE_LEN)
        return -1;
    if (eapol[1] != 3) /* EAPOL-Key */
        return -1;
    body_len = get_be16(eapol + 2);
    if ((usize)body_len + 4 > len || body_len < 96)
        return -1;
    if (get_be16(eapol + 4) != 2) /* RSN/WPA2 descriptor */
        return -1;
    if (key_info)
        *key_info = get_be16(eapol + 6);
    return 0;
}

static void eapol_mic_fill(u8 *frame, usize len, const u8 kck[16])
{
    u8 mic[WPA_MIC_LEN];

    memset(frame + 82, 0, WPA_MIC_LEN);
    wpa_eapol_mic(kck, frame, len, mic);
    memcpy(frame + 82, mic, WPA_MIC_LEN);
}

static int eapol_mic_verify(const u8 *frame, usize len, const u8 kck[16])
{
    u8 tmp[WPA_EAPOL_KEY_MAX];
    u8 mic[WPA_MIC_LEN];
    u8 expect[WPA_MIC_LEN];
    u8 diff = 0;

    if (len > sizeof(tmp) || len < WPA_EAPOL_KEY_BASE_LEN)
        return -1;
    memcpy(tmp, frame, len);
    memcpy(expect, frame + 82, WPA_MIC_LEN);
    memset(tmp + 82, 0, WPA_MIC_LEN);
    wpa_eapol_mic(kck, tmp, len, mic);
    for (int i = 0; i < WPA_MIC_LEN; i++)
        diff |= (u8)(mic[i] ^ expect[i]);
    return diff ? -1 : 0;
}

int wpa_4way_handle_m1(struct wpa_4way_ctx *ctx, const u8 *eapol, usize len,
                       u8 *out_m2, usize cap, usize *out_len)
{
    u16 key_info = 0;
    u16 kd_len;
    usize total;

    if (!ctx || !out_m2 || !out_len)
        return -1;
    if (eapol_check(eapol, len, &key_info) != 0)
        return -1;
    /* Pairwise M1: pairwise + ACK, no MIC/install/secure. */
    if (!(key_info & 0x0080) || !(key_info & 0x0008) ||
        (key_info & 0x0100) || (key_info & 0x0040))
        return -1;
    kd_len = get_be16(eapol + 98);
    if ((usize)100 + kd_len > len)
        return -1;
    memcpy(ctx->anonce, eapol + 18, WPA_NONCE_LEN);
    memcpy(ctx->replay, eapol + 10, sizeof(ctx->replay));
    if (!ctx->snonce_set) {
        if (random_bytes(ctx->snonce, WPA_NONCE_LEN) != WPA_NONCE_LEN)
            return -1;
        ctx->snonce_set = 1;
    }
    if (wpa_derive_ptk(ctx->pmk, ctx->aa, ctx->spa, ctx->anonce,
                       ctx->snonce, ctx->ptk) != 0)
        return -1;
    ctx->ptk_ready = 1;
    total = WPA_EAPOL_KEY_BASE_LEN + WPA_RSN_IE_LEN;
    if (cap < total)
        return -1;
    memset(out_m2, 0, total);
    out_m2[0] = 2;
    out_m2[1] = 3;
    put_be16(out_m2 + 2, (u16)(96 + WPA_RSN_IE_LEN));
    put_be16(out_m2 + 4, 2);
    put_be16(out_m2 + 6, 0x010a); /* version 2 + pairwise + MIC */
    put_be16(out_m2 + 8, 16);     /* CCMP key length */
    memcpy(out_m2 + 10, eapol + 10, 8);
    memcpy(out_m2 + 18, ctx->snonce, WPA_NONCE_LEN);
    put_be16(out_m2 + 98, WPA_RSN_IE_LEN);
    put_rsn_ie(out_m2 + 100);
    eapol_mic_fill(out_m2, total, ctx->ptk);
    *out_len = total;
    return 0;
}

int wpa_4way_handle_m3(struct wpa_4way_ctx *ctx, const u8 *eapol, usize len,
                       u8 *out_m4, usize cap, usize *out_len)
{
    u16 key_info = 0;
    u16 kd_len;
    usize total = WPA_EAPOL_KEY_BASE_LEN;

    if (!ctx || !ctx->ptk_ready || !out_m4 || !out_len)
        return -1;
    if (eapol_check(eapol, len, &key_info) != 0)
        return -1;
    /* M3: pairwise + install + ACK + MIC + secure. */
    if (!(key_info & 0x0008) || !(key_info & 0x0040) ||
        !(key_info & 0x0080) || !(key_info & 0x0100) ||
        !(key_info & 0x0200))
        return -1;
    kd_len = get_be16(eapol + 98);
    if ((usize)100 + kd_len > len)
        return -1;
    if (memcmp(eapol + 18, ctx->anonce, WPA_NONCE_LEN) != 0)
        return -1;
    if (eapol_mic_verify(eapol, (usize)100 + kd_len, ctx->ptk) != 0)
        return -1;
    if (cap < total)
        return -1;
    memset(out_m4, 0, total);
    out_m4[0] = 2;
    out_m4[1] = 3;
    put_be16(out_m4 + 2, (u16)96);
    put_be16(out_m4 + 4, 2);
    put_be16(out_m4 + 6, 0x030a); /* version 2 + pairwise + MIC + secure */
    put_be16(out_m4 + 8, 0);
    memcpy(out_m4 + 10, eapol + 10, 8);
    eapol_mic_fill(out_m4, total, ctx->ptk);
    ctx->done = 1;
    *out_len = total;
    return 0;
}

/* 802.11 management frame builders (3-address, 24-byte header). */
static void mgmt_hdr(u8 *f, u16 fc, const u8 *da, const u8 *sa,
                     const u8 *bssid, u16 seq)
{
    memset(f, 0, 24);
    put_le16(f + 0, fc);
    memcpy(f + 4, da, 6);
    memcpy(f + 10, sa, 6);
    memcpy(f + 16, bssid, 6);
    put_le16(f + 22, (u16)(seq << 4));
}

int wifi_auth_build_req(const u8 spa[6], const u8 bssid[6], u16 seq,
                        u8 *out, usize cap, usize *out_len)
{
    if (!spa || !bssid || !out || !out_len || cap < 30)
        return -1;
    mgmt_hdr(out, 0x00b0, bssid, spa, bssid, 1);
    put_le16(out + 24, 0); /* Open System */
    put_le16(out + 26, seq);
    put_le16(out + 28, 0);
    *out_len = 30;
    return 0;
}

int wifi_assoc_build_req(const u8 spa[6], const u8 bssid[6],
                         const char *ssid, int rsn, u8 *out, usize cap,
                         usize *out_len)
{
    static const u8 rates[] = {
        0x82, 0x84, 0x8b, 0x96, 0x0c, 0x12, 0x18, 0x24,
    };
    usize slen;
    u8 *p;

    if (!spa || !bssid || !ssid || !out || !out_len)
        return -1;
    slen = strlen(ssid);
    if (!slen || slen > 32)
        return -1;
    if (cap < 24 + 4 + 2 + slen + 2 + sizeof(rates) +
                  (rsn ? WPA_RSN_IE_LEN : 0))
        return -1;
    mgmt_hdr(out, 0x0000, bssid, spa, bssid, 1);
    put_le16(out + 24, (u16)(0x0431 | (rsn ? 0x0010 : 0)));
    put_le16(out + 26, 10);
    p = out + 28;
    *p++ = 0;
    *p++ = (u8)slen;
    memcpy(p, ssid, slen);
    p += slen;
    *p++ = 1;
    *p++ = (u8)sizeof(rates);
    memcpy(p, rates, sizeof(rates));
    p += sizeof(rates);
    if (rsn) {
        put_rsn_ie(p);
        p += WPA_RSN_IE_LEN;
    }
    *out_len = (usize)(p - out);
    return 0;
}

int wifi_assoc_parse_auth(const u8 *frame, usize len, u16 *seq, u16 *status)
{
    if (!frame || len < 30)
        return -1;
    if (get_le16(frame) != 0x00b0)
        return -1;
    if (get_le16(frame + 24) != 0)
        return -1;
    if (seq)
        *seq = get_le16(frame + 26);
    if (status)
        *status = get_le16(frame + 28);
    return 0;
}

int wifi_assoc_parse_resp(const u8 *frame, usize len, u16 *aid, u16 *status)
{
    if (!frame || len < 30)
        return -1;
    if (get_le16(frame) != 0x0010) /* association response subtype 1 */
        return -1;
    if (status)
        *status = get_le16(frame + 26);
    if (aid)
        *aid = (u16)(get_le16(frame + 28) & 0x3fff);
    return 0;
}
