#ifndef FREAX_MBEDTLS_NIST_KW_H
#define FREAX_MBEDTLS_NIST_KW_H
#include <stddef.h>
enum { MBEDTLS_KW_MODE_KW = 0 };
struct mbedtls_nist_kw_context {
    unsigned char key[16];
    unsigned int keybits;
};
void mbedtls_nist_kw_init(struct mbedtls_nist_kw_context *ctx);
void mbedtls_nist_kw_free(struct mbedtls_nist_kw_context *ctx);
int mbedtls_nist_kw_setkey(struct mbedtls_nist_kw_context *ctx, int cipher,
                           const unsigned char *key, unsigned int keybits,
                           int is_wrap);
int mbedtls_nist_kw_unwrap(struct mbedtls_nist_kw_context *ctx, int mode,
                           const unsigned char *input, size_t in_len,
                           unsigned char *output, size_t *out_len,
                           size_t out_size);
#endif
