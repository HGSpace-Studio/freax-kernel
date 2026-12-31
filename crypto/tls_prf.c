#include <freax/tls_prf.h>
#include <freax/hmac.h>
#include <freax/string.h>

static void prf_round(const void *secret, unsigned long secret_len,
                      const char *label, const void *seed, unsigned long seed_len,
                      const unsigned char a[32], unsigned char out[32])
{
    struct hmac_ctx ctx;

    hmac_sha256_init(&ctx, secret, secret_len);
    hmac_sha256_update(&ctx, a, 32);
    hmac_sha256_update(&ctx, label, strlen(label));
    hmac_sha256_update(&ctx, seed, seed_len);
    hmac_sha256_final(&ctx, out);
}

void tls_prf_sha256(const void *secret, unsigned long secret_len,
                    const char *label, const void *seed, unsigned long seed_len,
                    void *out, unsigned long out_len)
{
    unsigned char a[32];
    unsigned char block[32];
    unsigned char *dst = out;
    struct hmac_ctx ctx;

    hmac_sha256_init(&ctx, secret, secret_len);
    hmac_sha256_update(&ctx, label, strlen(label));
    hmac_sha256_update(&ctx, seed, seed_len);
    hmac_sha256_final(&ctx, a);
    while (out_len) {
        unsigned long n = out_len < 32 ? out_len : 32;

        prf_round(secret, secret_len, label, seed, seed_len, a, block);
        memcpy(dst, block, n);
        dst += n;
        out_len -= n;
        hmac_sha256(secret, secret_len, a, 32, a);
    }
    memset(a, 0, sizeof(a));
    memset(block, 0, sizeof(block));
}
