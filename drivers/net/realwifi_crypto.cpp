// SPDX-License-Identifier: Apache-2.0
// Freestanding compatibility layer for the mbedtls primitives used by the
// Freax-derived iwlwifi 8260 supplicant (CCM, MD/HMAC, NIST KW, PKCS5,
// constant-time compare and zeroize). Backed by Freax crypto primitives.
#include <stddef.h>
#include <stdint.h>
#include <mbedtls/ccm.h>
#include <mbedtls/md.h>
#include <mbedtls/nist_kw.h>
#include <mbedtls/pkcs5.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/constant_time.h>

extern "C"
{
#include <freax/aes.h>
#include <freax/wifi.h>
}

static const mbedtls_md_info_t sha1_info = { MBEDTLS_MD_SHA1 };

const mbedtls_md_info_t *mbedtls_md_info_from_type(mbedtls_md_type_t type)
{
    return type == MBEDTLS_MD_SHA1 ? &sha1_info : nullptr;
}

int mbedtls_md_hmac(const mbedtls_md_info_t *md_info,
                    const unsigned char *key, size_t keylen,
                    const unsigned char *input, size_t ilen,
                    unsigned char *output)
{
    if (!md_info || md_info->type != MBEDTLS_MD_SHA1 || !output ||
        (keylen && !key) || (ilen && !input))
        return -1;
    return wpa_hmac_sha1(key, keylen, input, ilen, output) == 0 ? 0 : -1;
}

int mbedtls_pkcs5_pbkdf2_hmac_ext(mbedtls_md_type_t md_type,
                                  const unsigned char *password, size_t plen,
                                  const unsigned char *salt, size_t slen,
                                  uint32_t iteration_count,
                                  size_t key_length,
                                  unsigned char *output_key)
{
    uint8_t u[20], t[20], salt_block[64];
    size_t produced = 0;
    uint32_t block = 1;
    unsigned char *key = output_key;
    size_t keylen = key_length;

    if (md_type != MBEDTLS_MD_SHA1 || !key || !keylen || !iteration_count ||
        (plen && !password) || (slen && !salt) || slen > sizeof(salt_block) - 4)
        return -1;
    while (produced < keylen) {
        if (!block)
            return -1;
        if (slen)
            __builtin_memcpy(salt_block, salt, slen);
        salt_block[slen + 0] = (uint8_t)(block >> 24);
        salt_block[slen + 1] = (uint8_t)(block >> 16);
        salt_block[slen + 2] = (uint8_t)(block >> 8);
        salt_block[slen + 3] = (uint8_t)block;
        if (wpa_hmac_sha1(password, plen, salt_block, slen + 4, u) != 0)
            return -1;
        __builtin_memcpy(t, u, sizeof(t));
        for (uint32_t i = 1; i < iteration_count; i++) {
            if (wpa_hmac_sha1(password, plen, u, sizeof(u), u) != 0)
                return -1;
            for (unsigned j = 0; j < sizeof(t); j++)
                t[j] ^= u[j];
        }
        size_t take = keylen - produced < sizeof(t) ? keylen - produced : sizeof(t);
        __builtin_memcpy(key + produced, t, take);
        produced += take;
        block++;
    }
    volatile uint8_t *p = u;
    for (unsigned i = 0; i < sizeof(u); i++)
        p[i] = 0;
    p = t;
    for (unsigned i = 0; i < sizeof(t); i++)
        p[i] = 0;
    return 0;
}

void mbedtls_platform_zeroize(void *buf, size_t len)
{
    volatile uint8_t *p = static_cast<volatile uint8_t *>(buf);

    if (!p)
        return;
    while (len--)
        *p++ = 0;
}

extern "C" int mbedtls_ct_memcmp(const void *a, const void *b, size_t n)
{
    const volatile uint8_t *pa = static_cast<const volatile uint8_t *>(a);
    const volatile uint8_t *pb = static_cast<const volatile uint8_t *>(b);
    uint8_t diff = 0;

    for (size_t i = 0; i < n; i++)
        diff |= (uint8_t)(pa[i] ^ pb[i]);
    return diff;
}

// ---- AES-CCM (RFC 3610), AES-128 only ------------------------------------

static void ccm_ctr_block(const struct aes128_ctx *aes,
                          const uint8_t *nonce, size_t nonce_len,
                          uint32_t counter, uint8_t out[16])
{
    uint8_t block[16] = {};
    size_t l = 15 - nonce_len;

    block[0] = (uint8_t)(l - 1);
    __builtin_memcpy(block + 1, nonce, nonce_len);
    for (size_t i = 0; i < l && i < 4; i++)
        block[15 - i] = (uint8_t)(counter >> (8 * i));
    aes128_encrypt(aes, block, out);
}

static void ccm_mac_block(const struct aes128_ctx *aes, uint8_t mac[16],
                          const uint8_t block[16])
{
    uint8_t tmp[16];

    for (unsigned i = 0; i < 16; i++)
        tmp[i] = mac[i] ^ block[i];
    aes128_encrypt(aes, tmp, mac);
}

static void ccm_mac_bytes(const struct aes128_ctx *aes, uint8_t mac[16],
                          const uint8_t *data, size_t len)
{
    uint8_t block[16];

    while (len >= 16) {
        ccm_mac_block(aes, mac, data);
        data += 16;
        len -= 16;
    }
    if (len) {
        __builtin_memset(block, 0, sizeof(block));
        __builtin_memcpy(block, data, len);
        ccm_mac_block(aes, mac, block);
    }
}

static int ccm_calc_mac(const uint8_t key[16], const uint8_t *nonce,
                        size_t nonce_len, const uint8_t *aad, size_t aad_len,
                        const uint8_t *plain, size_t len, size_t tag_len,
                        uint8_t tag[16])
{
    struct aes128_ctx aes;
    uint8_t mac[16] = {};
    uint8_t b0[16] = {};
    uint8_t aad_buf[2 + 64 + 6];
    size_t l = 15 - nonce_len;

    if (nonce_len < 7 || nonce_len > 13 || tag_len < 4 || tag_len > 16 ||
        (tag_len & 1) || aad_len > 64 || len >= (1ull << (8 * l)))
        return -1;
    aes128_init(&aes, key);
    b0[0] = (uint8_t)((aad_len ? 0x40 : 0) | (((tag_len - 2) / 2) << 3) |
                      (l - 1));
    __builtin_memcpy(b0 + 1, nonce, nonce_len);
    for (size_t i = 0; i < l && i < 4; i++)
        b0[15 - i] = (uint8_t)(len >> (8 * i));
    ccm_mac_block(&aes, mac, b0);
    if (aad_len) {
        size_t off = 0;
        if (aad_len < 0xff00) {
            aad_buf[0] = (uint8_t)(aad_len >> 8);
            aad_buf[1] = (uint8_t)aad_len;
            off = 2;
        } else {
            aad_buf[0] = 0xff;
            aad_buf[1] = 0xfe;
            aad_buf[2] = (uint8_t)(aad_len >> 24);
            aad_buf[3] = (uint8_t)(aad_len >> 16);
            aad_buf[4] = (uint8_t)(aad_len >> 8);
            aad_buf[5] = (uint8_t)aad_len;
            off = 6;
        }
        __builtin_memcpy(aad_buf + off, aad, aad_len);
        ccm_mac_bytes(&aes, mac, aad_buf, off + aad_len);
    }
    ccm_mac_bytes(&aes, mac, plain, len);
    uint8_t s0[16];

    ccm_ctr_block(&aes, nonce, nonce_len, 0, s0);
    for (size_t i = 0; i < tag_len; i++)
        tag[i] = (uint8_t)(mac[i] ^ s0[i]);
    return 0;
}

static void ccm_crypt(const uint8_t key[16], const uint8_t *nonce,
                      size_t nonce_len, const uint8_t *in, uint8_t *out,
                      size_t len)
{
    struct aes128_ctx aes;
    uint8_t stream[16];
    uint32_t counter = 1;

    aes128_init(&aes, key);
    while (len) {
        ccm_ctr_block(&aes, nonce, nonce_len, counter++, stream);
        size_t n = len < 16 ? len : 16;

        for (size_t i = 0; i < n; i++)
            out[i] = (uint8_t)(in[i] ^ stream[i]);
        in += n;
        out += n;
        len -= n;
    }
}

void mbedtls_ccm_init(struct mbedtls_ccm_context *ctx)
{
    if (ctx)
        __builtin_memset(ctx, 0, sizeof(*ctx));
}

void mbedtls_ccm_free(struct mbedtls_ccm_context *ctx)
{
    if (ctx)
        mbedtls_platform_zeroize(ctx, sizeof(*ctx));
}

int mbedtls_ccm_setkey(struct mbedtls_ccm_context *ctx, int cipher,
                       const unsigned char *key, unsigned int keybits)
{
    if (!ctx || !key || cipher != MBEDTLS_CIPHER_ID_AES || keybits != 128)
        return -1;
    __builtin_memcpy(ctx->key, key, 16);
    ctx->keybits = keybits;
    return 0;
}

int mbedtls_ccm_encrypt_and_tag(struct mbedtls_ccm_context *ctx,
                                size_t length, const unsigned char *nonce,
                                size_t nonce_len, const unsigned char *aad,
                                size_t aad_len, const unsigned char *input,
                                unsigned char *output, unsigned char *tag,
                                size_t tag_len)
{
    if (!ctx || !ctx->keybits || !nonce || !tag || (length && !input) ||
        (length && !output) || (aad_len && !aad))
        return -1;
    if (ccm_calc_mac(ctx->key, nonce, nonce_len, aad, aad_len, input, length,
                     tag_len, tag) != 0)
        return -2;
    if (length)
        ccm_crypt(ctx->key, nonce, nonce_len, input, output, length);
    return 0;
}

int mbedtls_ccm_auth_decrypt(struct mbedtls_ccm_context *ctx,
                             size_t length, const unsigned char *nonce,
                             size_t nonce_len, const unsigned char *aad,
                             size_t aad_len, const unsigned char *input,
                             unsigned char *output, const unsigned char *tag,
                             size_t tag_len)
{
    uint8_t expected[16], diff = 0;

    if (!ctx || !ctx->keybits || !nonce || !tag || (length && !input) ||
        (length && !output) || (aad_len && !aad))
        return -1;
    if (length)
        ccm_crypt(ctx->key, nonce, nonce_len, input, output, length);
    if (ccm_calc_mac(ctx->key, nonce, nonce_len, aad, aad_len, output, length,
                     tag_len, expected) != 0)
        return -2;
    for (size_t i = 0; i < tag_len; i++)
        diff |= (uint8_t)(expected[i] ^ tag[i]);
    if (diff) {
        mbedtls_platform_zeroize(output, length);
        return -3;
    }
    return 0;
}

// ---- NIST AES key unwrap (RFC 3394) --------------------------------------

void mbedtls_nist_kw_init(struct mbedtls_nist_kw_context *ctx)
{
    if (ctx)
        __builtin_memset(ctx, 0, sizeof(*ctx));
}

void mbedtls_nist_kw_free(struct mbedtls_nist_kw_context *ctx)
{
    if (ctx)
        mbedtls_platform_zeroize(ctx, sizeof(*ctx));
}

int mbedtls_nist_kw_setkey(struct mbedtls_nist_kw_context *ctx, int cipher,
                           const unsigned char *key, unsigned int keybits,
                           int is_wrap)
{
    (void)is_wrap;
    if (!ctx || !key || cipher != MBEDTLS_CIPHER_ID_AES || keybits != 128)
        return -1;
    __builtin_memcpy(ctx->key, key, 16);
    ctx->keybits = keybits;
    return 0;
}

int mbedtls_nist_kw_unwrap(struct mbedtls_nist_kw_context *ctx, int mode,
                           const unsigned char *input, size_t in_len,
                           unsigned char *output, size_t *out_len,
                           size_t out_size)
{
    struct aes128_ctx aes;
    uint8_t a[8];
    uint8_t block[16];
    size_t n;

    if (!ctx || !ctx->keybits || mode != MBEDTLS_KW_MODE_KW || !input ||
        !output || !out_len || in_len < 24 || (in_len & 7))
        return -1;
    n = in_len / 8 - 1;
    if (n * 8 > out_size)
        return -2;
    __builtin_memcpy(a, input, 8);
    __builtin_memcpy(output, input + 8, n * 8);
    aes128_init(&aes, ctx->key);
    for (int j = 5; j >= 0; j--) {
        for (size_t i = n; i >= 1; i--) {
            uint64_t t = (uint64_t)n * (uint64_t)j + i;
            __builtin_memcpy(block, a, 8);
            for (unsigned k = 0; k < 8; k++)
                block[7 - k] ^= (uint8_t)(t >> (8 * k));
            __builtin_memcpy(block + 8, output + (i - 1) * 8, 8);
            aes128_decrypt(&aes, block, block);
            __builtin_memcpy(a, block, 8);
            __builtin_memcpy(output + (i - 1) * 8, block + 8, 8);
        }
    }
    static const uint8_t icv[8] = {
        0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6
    };
    uint8_t diff = 0;

    for (unsigned i = 0; i < 8; i++)
        diff |= (uint8_t)(a[i] ^ icv[i]);
    if (diff) {
        mbedtls_platform_zeroize(output, n * 8);
        return -3;
    }
    *out_len = n * 8;
    return 0;
}
