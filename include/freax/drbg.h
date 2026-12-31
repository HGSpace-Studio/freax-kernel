#ifndef FREAX_DRBG_H
#define FREAX_DRBG_H

#include <freax/types.h>

#define CHACHA20_KEY_BYTES 32u
#define CHACHA20_NONCE_BYTES 12u
#define CHACHA20_BLOCK_BYTES 64u
#define DRBG_SEED_BYTES 48u
#define DRBG_RESEED_BYTES (1u << 20)

struct chacha_drbg {
    u8 key[CHACHA20_KEY_BYTES];
    u8 nonce[CHACHA20_NONCE_BYTES];
    u32 counter;
    u32 generated;
    bool ready;
};

void crypto_wipe(void *ptr, usize len);
void chacha20_block(const u8 key[CHACHA20_KEY_BYTES],
                    const u8 nonce[CHACHA20_NONCE_BYTES], u32 counter,
                    u8 out[CHACHA20_BLOCK_BYTES]);
int drbg_seed(struct chacha_drbg *state, const u8 seed[DRBG_SEED_BYTES]);
int drbg_reseed(struct chacha_drbg *state, const u8 seed[DRBG_SEED_BYTES]);
int drbg_generate(struct chacha_drbg *state, u8 *out, usize len);
void drbg_invalidate(struct chacha_drbg *state);

#endif
