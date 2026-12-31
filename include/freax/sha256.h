#ifndef FREAX_SHA256_H
#define FREAX_SHA256_H

struct sha256_ctx {
    unsigned int state[8];
    unsigned long total;
    unsigned int fill;
    unsigned char block[64];
};

void sha256_init(struct sha256_ctx *ctx);
void sha256_update(struct sha256_ctx *ctx, const void *data, unsigned long len);
void sha256_final(struct sha256_ctx *ctx, unsigned char out[32]);
void sha256_buf(const void *data, unsigned long len, unsigned char out[32]);

#endif
