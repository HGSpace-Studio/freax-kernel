#ifndef FREAX_AES_H
#define FREAX_AES_H

struct aes128_ctx {
    unsigned int rk[44];
};

void aes128_init(struct aes128_ctx *ctx, const unsigned char key[16]);
void aes128_encrypt(const struct aes128_ctx *ctx, const unsigned char in[16],
                    unsigned char out[16]);
void aes128_decrypt(const struct aes128_ctx *ctx, const unsigned char in[16],
                    unsigned char out[16]);

void aes128_gcm_encrypt(const unsigned char key[16], const unsigned char iv[12],
                        const unsigned char *aad, unsigned long aad_len,
                        const unsigned char *in, unsigned long len,
                        unsigned char *out, unsigned char tag[16]);
int aes128_gcm_decrypt(const unsigned char key[16], const unsigned char iv[12],
                       const unsigned char *aad, unsigned long aad_len,
                       const unsigned char *in, unsigned long len,
                       unsigned char *out, const unsigned char tag[16]);

#endif
