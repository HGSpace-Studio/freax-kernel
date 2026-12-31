#ifndef FREAX_MBEDTLS_CCM_H
#define FREAX_MBEDTLS_CCM_H
#include <stddef.h>
#include <stdint.h>

enum { MBEDTLS_CIPHER_ID_AES = 2 };
struct mbedtls_ccm_context {
    unsigned char key[16];
    unsigned int keybits;
};
void mbedtls_ccm_init(struct mbedtls_ccm_context *ctx);
void mbedtls_ccm_free(struct mbedtls_ccm_context *ctx);
int mbedtls_ccm_setkey(struct mbedtls_ccm_context *ctx, int cipher,
                       const unsigned char *key, unsigned int keybits);
int mbedtls_ccm_encrypt_and_tag(struct mbedtls_ccm_context *ctx,
                                size_t length, const unsigned char *nonce,
                                size_t nonce_len, const unsigned char *aad,
                                size_t aad_len, const unsigned char *input,
                                unsigned char *output, unsigned char *tag,
                                size_t tag_len);
int mbedtls_ccm_auth_decrypt(struct mbedtls_ccm_context *ctx,
                             size_t length, const unsigned char *nonce,
                             size_t nonce_len, const unsigned char *aad,
                             size_t aad_len, const unsigned char *input,
                             unsigned char *output, const unsigned char *tag,
                             size_t tag_len);
#endif
