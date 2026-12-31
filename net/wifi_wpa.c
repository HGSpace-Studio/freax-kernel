#include <freax/wifi.h>
#include <freax/string.h>
#include <freax/aes.h>

/* Minimal SHA-1 / HMAC-SHA1 / PBKDF2-HMAC-SHA1 for WPA2-PSK.  Kept local to
 * the WiFi core so the supplicant has no dependency on a TLS stack. */

struct wpa_sha1 {
    u32 h[5];
    u64 len;
    u8 buf[64];
    u32 fill;
};

static u32 rol32(u32 v, u32 n)
{
    return (v << n) | (v >> (32 - n));
}

static void sha1_block(struct wpa_sha1 *c, const u8 *p)
{
    u32 w[80];
    u32 a = c->h[0], b = c->h[1], cc = c->h[2], d = c->h[3], e = c->h[4];

    for (int i = 0; i < 16; i++)
        w[i] = ((u32)p[i * 4] << 24) | ((u32)p[i * 4 + 1] << 16) |
               ((u32)p[i * 4 + 2] << 8) | (u32)p[i * 4 + 3];
    for (int i = 16; i < 80; i++)
        w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (int i = 0; i < 80; i++) {
        u32 f, k, t;

        if (i < 20) {
            f = (b & cc) | (~b & d);
            k = 0x5a827999u;
        } else if (i < 40) {
            f = b ^ cc ^ d;
            k = 0x6ed9eba1u;
        } else if (i < 60) {
            f = (b & cc) | (b & d) | (cc & d);
            k = 0x8f1bbcdcu;
        } else {
            f = b ^ cc ^ d;
            k = 0xca62c1d6u;
        }
        t = rol32(a, 5) + f + e + k + w[i];
        e = d;
        d = cc;
        cc = rol32(b, 30);
        b = a;
        a = t;
    }
    c->h[0] += a;
    c->h[1] += b;
    c->h[2] += cc;
    c->h[3] += d;
    c->h[4] += e;
}

static void sha1_init(struct wpa_sha1 *c)
{
    c->h[0] = 0x67452301u;
    c->h[1] = 0xefcdab89u;
    c->h[2] = 0x98badcfeu;
    c->h[3] = 0x10325476u;
    c->h[4] = 0xc3d2e1f0u;
    c->len = 0;
    c->fill = 0;
}

static void sha1_update(struct wpa_sha1 *c, const void *data, usize len)
{
    const u8 *p = data;

    c->len += len;
    while (len) {
        usize n = 64 - c->fill;

        if (n > len)
            n = len;
        memcpy(c->buf + c->fill, p, n);
        c->fill += (u32)n;
        p += n;
        len -= n;
        if (c->fill == 64) {
            sha1_block(c, c->buf);
            c->fill = 0;
        }
    }
}

static void sha1_final(struct wpa_sha1 *c, u8 out[20])
{
    u64 bits = c->len * 8;
    u8 pad[72];
    usize n = c->fill < 56 ? 56 - c->fill : 120 - c->fill;

    memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;
    sha1_update(c, pad, n);
    for (int i = 0; i < 8; i++)
        pad[i] = (u8)(bits >> (56 - 8 * i));
    sha1_update(c, pad, 8);
    for (int i = 0; i < 5; i++) {
        out[i * 4] = (u8)(c->h[i] >> 24);
        out[i * 4 + 1] = (u8)(c->h[i] >> 16);
        out[i * 4 + 2] = (u8)(c->h[i] >> 8);
        out[i * 4 + 3] = (u8)c->h[i];
    }
}

static void hmac_sha1(const u8 *key, usize key_len, const u8 *data,
                      usize data_len, u8 out[20])
{
    u8 k[64];
    u8 inner[20];
    struct wpa_sha1 c;
    u8 ipad[64], opad[64];

    memset(k, 0, sizeof(k));
    if (key_len > 64) {
        sha1_init(&c);
        sha1_update(&c, key, key_len);
        sha1_final(&c, k);
    } else {
        memcpy(k, key, key_len);
    }
    for (int i = 0; i < 64; i++) {
        ipad[i] = (u8)(k[i] ^ 0x36);
        opad[i] = (u8)(k[i] ^ 0x5c);
    }
    sha1_init(&c);
    sha1_update(&c, ipad, 64);
    sha1_update(&c, data, data_len);
    sha1_final(&c, inner);
    sha1_init(&c);
    sha1_update(&c, opad, 64);
    sha1_update(&c, inner, 20);
    sha1_final(&c, out);
}

static int hexval(char ch)
{
    if (ch >= '0' && ch <= '9')
        return ch - '0';
    if (ch >= 'a' && ch <= 'f')
        return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F')
        return ch - 'A' + 10;
    return -1;
}

int wpa_parse_hex_pmk(const char *hex, u8 pmk[WPA_PMK_LEN])
{
    if (!hex || !pmk || strlen(hex) != 64)
        return -1;
    for (int i = 0; i < 32; i++) {
        int hi = hexval(hex[i * 2]);
        int lo = hexval(hex[i * 2 + 1]);

        if (hi < 0 || lo < 0)
            return -1;
        pmk[i] = (u8)((hi << 4) | lo);
    }
    return 0;
}

int wpa_pbkdf2_sha1(const char *passphrase, const u8 *ssid, usize ssid_len,
                    u8 pmk[WPA_PMK_LEN])
{
    u8 u[20], t[20];
    usize pass_len;
    u8 salt[36];
    struct wpa_sha1 c;

    if (!passphrase || !ssid || !pmk || ssid_len > 32)
        return -1;
    pass_len = strlen(passphrase);
    if (pass_len < 8 || pass_len > 63)
        return -1;
    memcpy(salt, ssid, ssid_len);
    salt[ssid_len] = 0;
    salt[ssid_len + 1] = 0;
    salt[ssid_len + 2] = 0;
    salt[ssid_len + 3] = 1;
    /* U1 = PRF(passphrase, salt || 1) */
    {
        u8 k[64];
        u8 ipad[64], opad[64];
        u8 inner[20];

        memset(k, 0, sizeof(k));
        if (pass_len > 64) {
            sha1_init(&c);
            sha1_update(&c, passphrase, pass_len);
            sha1_final(&c, k);
        } else {
            memcpy(k, passphrase, pass_len);
        }
        for (int i = 0; i < 64; i++) {
            ipad[i] = (u8)(k[i] ^ 0x36);
            opad[i] = (u8)(k[i] ^ 0x5c);
        }
        sha1_init(&c);
        sha1_update(&c, ipad, 64);
        sha1_update(&c, salt, ssid_len + 4);
        sha1_final(&c, inner);
        sha1_init(&c);
        sha1_update(&c, opad, 64);
        sha1_update(&c, inner, 20);
        sha1_final(&c, u);
        memcpy(t, u, 20);
        for (int iter = 2; iter <= 4096; iter++) {
            hmac_sha1((const u8 *)passphrase, pass_len, u, 20, u);
            for (int j = 0; j < 20; j++)
                t[j] ^= u[j];
        }
    }
    memcpy(pmk, t, 20);
    /* Second block for remaining 12 bytes. */
    salt[ssid_len + 3] = 2;
    {
        u8 k[64];
        u8 ipad[64], opad[64];
        u8 inner[20];

        memset(k, 0, sizeof(k));
        if (pass_len > 64) {
            sha1_init(&c);
            sha1_update(&c, passphrase, pass_len);
            sha1_final(&c, k);
        } else {
            memcpy(k, passphrase, pass_len);
        }
        for (int i = 0; i < 64; i++) {
            ipad[i] = (u8)(k[i] ^ 0x36);
            opad[i] = (u8)(k[i] ^ 0x5c);
        }
        sha1_init(&c);
        sha1_update(&c, ipad, 64);
        sha1_update(&c, salt, ssid_len + 4);
        sha1_final(&c, inner);
        sha1_init(&c);
        sha1_update(&c, opad, 64);
        sha1_update(&c, inner, 20);
        sha1_final(&c, u);
        memcpy(t, u, 20);
        for (int iter = 2; iter <= 4096; iter++) {
            hmac_sha1((const u8 *)passphrase, pass_len, u, 20, u);
            for (int j = 0; j < 20; j++)
                t[j] ^= u[j];
        }
    }
    memcpy(pmk + 20, t, 12);
    return 0;
}

int wpa_hmac_sha1(const u8 *key, usize key_len, const u8 *data,
                  usize data_len, u8 out[20])
{
    if (!out || (key_len && !key) || (data_len && !data))
        return -1;
    hmac_sha1(key, key_len, data, data_len, out);
    return 0;
}

int wpa_prf(const u8 *key, usize key_len, const char *label,
            const u8 *data, usize data_len, u8 *out, usize out_len)
{
    u8 input[20 + 1 + 512 + 1];
    usize label_len;
    u8 digest[20];
    usize produced = 0;
    u8 counter = 0;

    if (!key || !label || !out)
        return -1;
    label_len = strlen(label);
    if (label_len + 1 + data_len + 1 > sizeof(input))
        return -1;
    memcpy(input, label, label_len);
    input[label_len] = 0;
    memcpy(input + label_len + 1, data, data_len);
    input[label_len + 1 + data_len] = counter;
    while (produced < out_len) {
        usize n = out_len - produced;

        input[label_len + 1 + data_len] = counter++;
        hmac_sha1(key, key_len, input, label_len + 1 + data_len + 1,
                  digest);
        if (n > 20)
            n = 20;
        memcpy(out + produced, digest, n);
        produced += n;
    }
    return 0;
}

int wpa_derive_ptk(const u8 pmk[WPA_PMK_LEN],
                   const u8 authenticator[WPA_MAC_LEN],
                   const u8 supplicant[WPA_MAC_LEN],
                   const u8 anonce[WPA_NONCE_LEN],
                   const u8 snonce[WPA_NONCE_LEN],
                   u8 ptk[WPA_PTK_LEN])
{
    u8 data[76];
    int aa_first = memcmp(authenticator, supplicant, 6) < 0;
    int an_first = memcmp(anonce, snonce, 32) < 0;

    if (!pmk || !authenticator || !supplicant || !anonce || !snonce || !ptk)
        return -1;
    memcpy(data, aa_first ? authenticator : supplicant, 6);
    memcpy(data + 6, aa_first ? supplicant : authenticator, 6);
    memcpy(data + 12, an_first ? anonce : snonce, 32);
    memcpy(data + 44, an_first ? snonce : anonce, 32);
    return wpa_prf(pmk, WPA_PMK_LEN, "Pairwise key expansion", data,
                   sizeof(data), ptk, WPA_PTK_LEN);
}

int wpa_eapol_mic(const u8 kck[16], const u8 *frame, usize frame_len,
                  u8 mic[WPA_MIC_LEN])
{
    u8 digest[20];

    if (!kck || !frame || !mic)
        return -1;
    hmac_sha1(kck, 16, frame, frame_len, digest);
    memcpy(mic, digest, WPA_MIC_LEN);
    return 0;
}

int wpa_eapol_mic_check(const u8 kck[16], const u8 *frame, usize frame_len,
                        const u8 expect[WPA_MIC_LEN])
{
    u8 got[WPA_MIC_LEN];
    u8 diff = 0;

    if (wpa_eapol_mic(kck, frame, frame_len, got) != 0)
        return -1;
    for (int i = 0; i < WPA_MIC_LEN; i++)
        diff |= (u8)(got[i] ^ expect[i]);
    return diff ? -1 : 0;
}
/* ------------------------------------------------------------------ */
/* AES-128-CCM / CCMP for WPA2-PSK.                                    */

static void ccm_mac_block(const struct aes128_ctx *aes, u8 acc[16],
                          const u8 block[16])
{
    u8 out[16];

    for (int i = 0; i < 16; i++)
        acc[i] ^= block[i];
    aes128_encrypt(aes, acc, out);
    memcpy(acc, out, 16);
}

static void ccm_ctr_xor(const struct aes128_ctx *aes, const u8 nonce[13],
                        const u8 *in, u8 *out, usize len)
{
    u8 ctr[16];
    u8 stream[16];
    u16 counter = 1;
    usize off = 0;

    while (off < len) {
        usize n = len - off;

        if (n > 16)
            n = 16;
        memset(ctr, 0, sizeof(ctr));
        ctr[0] = 0x01; /* L'=1 */
        memcpy(ctr + 1, nonce, 13);
        ctr[14] = (u8)(counter >> 8);
        ctr[15] = (u8)counter;
        aes128_encrypt(aes, ctr, stream);
        for (usize i = 0; i < n; i++)
            out[off + i] = (u8)(in[off + i] ^ stream[i]);
        off += n;
        counter++;
    }
}

static int ccm_crypt(const u8 key[16], const u8 nonce[13],
                     const u8 *aad, usize aad_len,
                     const u8 *in, usize data_len,
                     u8 *out, u8 mic[WPA_CCMP_MIC_LEN], int decrypt)
{
    struct aes128_ctx aes;
    u8 b0[16];
    u8 acc[16];
    u8 s0[16];
    const u8 *mac_data;

    if (!key || !nonce || (!in && data_len) || (!out && data_len) || !mic ||
        data_len > 0xffff || aad_len > 0xffff)
        return -1;
    aes128_init(&aes, key);
    memset(b0, 0, sizeof(b0));
    b0[0] = 0x59; /* Adata=1, M'=3 (8-byte MIC), L'=1 (2-byte length) */
    memcpy(b0 + 1, nonce, 13);
    b0[14] = (u8)(data_len >> 8);
    b0[15] = (u8)data_len;

    if (decrypt) {
        ccm_ctr_xor(&aes, nonce, in, out, data_len);
        mac_data = out;
    } else {
        mac_data = in;
    }
    memset(acc, 0, sizeof(acc));
    ccm_mac_block(&aes, acc, b0);
    if (aad_len) {
        u8 blk[16];
        usize off = 0;
        int first = 1;

        while (off < aad_len) {
            usize pos = first ? 2 : 0;
            usize n = 16 - pos;

            if (n > aad_len - off)
                n = aad_len - off;
            memset(blk, 0, sizeof(blk));
            if (first) {
                blk[0] = (u8)(aad_len >> 8);
                blk[1] = (u8)aad_len;
            }
            memcpy(blk + pos, aad + off, n);
            ccm_mac_block(&aes, acc, blk);
            off += n;
            first = 0;
        }
    }
    for (usize off = 0; off < data_len; off += 16) {
        u8 blk[16];
        usize n = data_len - off;

        if (n > 16)
            n = 16;
        memset(blk, 0, sizeof(blk));
        memcpy(blk, mac_data + off, n);
        ccm_mac_block(&aes, acc, blk);
    }
    memset(s0, 0, sizeof(s0));
    s0[0] = 0x01;
    memcpy(s0 + 1, nonce, 13);
    aes128_encrypt(&aes, s0, s0);
    {
        u8 t[WPA_CCMP_MIC_LEN];

        for (int i = 0; i < WPA_CCMP_MIC_LEN; i++)
            t[i] = (u8)(acc[i] ^ s0[i]);
        if (decrypt) {
            u8 diff = 0;

            for (int i = 0; i < WPA_CCMP_MIC_LEN; i++)
                diff |= (u8)(t[i] ^ mic[i]);
            if (diff)
                return -1;
        } else {
            memcpy(mic, t, WPA_CCMP_MIC_LEN);
            if (data_len)
                ccm_ctr_xor(&aes, nonce, in, out, data_len);
        }
    }
    return 0;
}

static void ccmp_nonce(const u8 *hdr, u64 pn, u8 nonce[13])
{
    nonce[0] = 0;
    memcpy(nonce + 1, hdr + 10, 6); /* A2 */
    nonce[7] = (u8)(pn >> 40);
    nonce[8] = (u8)(pn >> 32);
    nonce[9] = (u8)(pn >> 24);
    nonce[10] = (u8)(pn >> 16);
    nonce[11] = (u8)(pn >> 8);
    nonce[12] = (u8)pn;
}

static void ccmp_aad(const u8 *hdr, u8 aad[22])
{
    aad[0] = (u8)(hdr[0] & 0x8f);
    aad[1] = (u8)(hdr[1] & 0xc7);
    memcpy(aad + 2, hdr + 4, 6);   /* A1 */
    memcpy(aad + 8, hdr + 10, 6);  /* A2 */
    memcpy(aad + 14, hdr + 16, 6); /* A3 */
    aad[20] = (u8)(hdr[22] & 0x0f);
    aad[21] = hdr[23];
}

int wpa_ccmp_encrypt(const u8 tk[16], const u8 *hdr, usize hdr_len,
                     const u8 *payload, usize len, u64 pn,
                     u8 *out, usize cap, usize *out_len)
{
    u8 nonce[13];
    u8 aad[22];
    u8 *ch;
    u8 *mic;

    if (!tk || !hdr || hdr_len < 24 || !out || !out_len ||
        len > 0xffff || cap < hdr_len + WPA_CCMP_HDR_LEN + len +
                              WPA_CCMP_MIC_LEN)
        return -1;
    memcpy(out, hdr, hdr_len);
    ch = out + hdr_len;
    ch[0] = (u8)pn;
    ch[1] = (u8)(pn >> 8);
    ch[2] = 0;
    ch[3] = 0x20; /* ExtIV */
    ch[4] = (u8)(pn >> 16);
    ch[5] = (u8)(pn >> 24);
    ch[6] = (u8)(pn >> 32);
    ch[7] = (u8)(pn >> 40);
    ccmp_nonce(hdr, pn, nonce);
    ccmp_aad(hdr, aad);
    mic = ch + WPA_CCMP_HDR_LEN + len;
    if (ccm_crypt(tk, nonce, aad, sizeof(aad), payload, len,
                  ch + WPA_CCMP_HDR_LEN, mic, 0) != 0)
        return -1;
    *out_len = hdr_len + WPA_CCMP_HDR_LEN + len + WPA_CCMP_MIC_LEN;
    return 0;
}

int wpa_ccmp_decrypt(const u8 tk[16], const u8 *frame, usize frame_len,
                     usize hdr_len, u8 *plain, usize cap,
                     usize *plain_len, u64 *pn_out)
{
    const u8 *ch;
    const u8 *mic;
    const u8 *cipher;
    usize len;
    u64 pn;
    u8 nonce[13];
    u8 aad[22];

    if (!tk || !frame || hdr_len < 24 || frame_len < hdr_len +
        WPA_CCMP_HDR_LEN + WPA_CCMP_MIC_LEN || !plain || !plain_len)
        return -1;
    ch = frame + hdr_len;
    if (!(ch[3] & 0x20))
        return -1;
    pn = (u64)ch[0] | ((u64)ch[1] << 8) | ((u64)ch[4] << 16) |
         ((u64)ch[5] << 24) | ((u64)ch[6] << 32) | ((u64)ch[7] << 40);
    len = frame_len - hdr_len - WPA_CCMP_HDR_LEN - WPA_CCMP_MIC_LEN;
    if (len > cap || len > 0xffff)
        return -1;
    cipher = ch + WPA_CCMP_HDR_LEN;
    mic = frame + frame_len - WPA_CCMP_MIC_LEN;
    ccmp_nonce(frame, pn, nonce);
    ccmp_aad(frame, aad);
    {
        u8 mic_copy[WPA_CCMP_MIC_LEN];

        memcpy(mic_copy, mic, sizeof(mic_copy));
        if (ccm_crypt(tk, nonce, aad, sizeof(aad), cipher, len, plain,
                      mic_copy, 1) != 0)
            return -1;
    }
    *plain_len = len;
    if (pn_out)
        *pn_out = pn;
    return 0;
}
