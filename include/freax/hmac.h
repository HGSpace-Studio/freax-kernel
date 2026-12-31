#ifndef FREAX_HMAC_H
#define FREAX_HMAC_H

#include <freax/sha256.h>

struct hmac_ctx {
    struct sha256_ctx inner;
    unsigned char opad[64];
};

void hmac_sha256_init(struct hmac_ctx *ctx, const void *key,
                      unsigned long key_len);
void hmac_sha256_update(struct hmac_ctx *ctx, const void *data,
                        unsigned long len);
void hmac_sha256_final(struct hmac_ctx *ctx, unsigned char out[32]);
void hmac_sha256(const void *key, unsigned long key_len, const void *data,
                 unsigned long len, unsigned char out[32]);

#endif
