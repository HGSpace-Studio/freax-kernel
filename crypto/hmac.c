#include <freax/hmac.h>
#include <freax/string.h>

void hmac_sha256_init(struct hmac_ctx *ctx, const void *key,
                      unsigned long key_len)
{
    unsigned char k[64];
    unsigned char ipad[64];
    unsigned char digest[32];
    unsigned long i;

    memset(k, 0, sizeof(k));
    if (key_len > sizeof(k)) {
        sha256_buf(key, key_len, digest);
        memcpy(k, digest, sizeof(digest));
    } else if (key_len) {
        memcpy(k, key, key_len);
    }
    for (i = 0; i < sizeof(k); i++) {
        ipad[i] = (unsigned char)(k[i] ^ 0x36);
        ctx->opad[i] = (unsigned char)(k[i] ^ 0x5c);
    }
    sha256_init(&ctx->inner);
    sha256_update(&ctx->inner, ipad, sizeof(ipad));
    memset(k, 0, sizeof(k));
    memset(ipad, 0, sizeof(ipad));
    memset(digest, 0, sizeof(digest));
}

void hmac_sha256_update(struct hmac_ctx *ctx, const void *data,
                        unsigned long len)
{
    sha256_update(&ctx->inner, data, len);
}

void hmac_sha256_final(struct hmac_ctx *ctx, unsigned char out[32])
{
    unsigned char digest[32];
    struct sha256_ctx outer;

    sha256_final(&ctx->inner, digest);
    sha256_init(&outer);
    sha256_update(&outer, ctx->opad, sizeof(ctx->opad));
    sha256_update(&outer, digest, sizeof(digest));
    sha256_final(&outer, out);
    memset(digest, 0, sizeof(digest));
}

void hmac_sha256(const void *key, unsigned long key_len, const void *data,
                 unsigned long len, unsigned char out[32])
{
    struct hmac_ctx ctx;

    hmac_sha256_init(&ctx, key, key_len);
    hmac_sha256_update(&ctx, data, len);
    hmac_sha256_final(&ctx, out);
    memset(&ctx, 0, sizeof(ctx));
}
