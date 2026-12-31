#ifndef FREAX_TLS_PRF_H
#define FREAX_TLS_PRF_H

void tls_prf_sha256(const void *secret, unsigned long secret_len,
                    const char *label, const void *seed, unsigned long seed_len,
                    void *out, unsigned long out_len);

#endif
