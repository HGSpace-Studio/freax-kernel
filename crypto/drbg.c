#include <freax/drbg.h>
#include <freax/string.h>

static bool nonzero(const u8 *buf, usize len)
{
    u8 bits = 0;

    for (usize i = 0; i < len; i++)
        bits |= buf[i];
    return bits != 0;
}

static u32 load32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

void drbg_invalidate(struct chacha_drbg *state)
{
    if (state)
        crypto_wipe(state, sizeof(*state));
}

static void derive(struct chacha_drbg *state, const u8 *material)
{
    u8 block[CHACHA20_BLOCK_BYTES];

    chacha20_block(material, material + CHACHA20_KEY_BYTES,
                   load32(material + CHACHA20_KEY_BYTES + CHACHA20_NONCE_BYTES), block);
    memcpy(state->key, block, sizeof(state->key));
    memcpy(state->nonce, block + sizeof(state->key), sizeof(state->nonce));
    state->counter = 0;
    state->generated = 0;
    state->ready = true;
    crypto_wipe(block, sizeof(block));
}

int drbg_seed(struct chacha_drbg *state, const u8 seed[DRBG_SEED_BYTES])
{
    u8 material[DRBG_SEED_BYTES];

    if (!state || !seed || !nonzero(seed, DRBG_SEED_BYTES))
        return -1;
    memcpy(material, seed, sizeof(material));
    drbg_invalidate(state);
    derive(state, material);
    crypto_wipe(material, sizeof(material));
    return 0;
}

int drbg_reseed(struct chacha_drbg *state, const u8 seed[DRBG_SEED_BYTES])
{
    u8 material[DRBG_SEED_BYTES];

    if (!state || !state->ready || !seed || !nonzero(seed, DRBG_SEED_BYTES))
        return -1;
    for (u32 i = 0; i < CHACHA20_KEY_BYTES; i++)
        material[i] = state->key[i] ^ seed[i];
    for (u32 i = 0; i < CHACHA20_NONCE_BYTES; i++)
        material[CHACHA20_KEY_BYTES + i] = state->nonce[i] ^ seed[CHACHA20_KEY_BYTES + i];
    u32 counter = state->counter ^ load32(seed + CHACHA20_KEY_BYTES + CHACHA20_NONCE_BYTES);

    for (u32 i = 0; i < 4; i++)
        material[CHACHA20_KEY_BYTES + CHACHA20_NONCE_BYTES + i] = (u8)(counter >> (8 * i));
    derive(state, material);
    crypto_wipe(material, sizeof(material));
    return 0;
}

int drbg_generate(struct chacha_drbg *state, u8 *out, usize len)
{
    u8 block[CHACHA20_BLOCK_BYTES];
    u8 rekey[CHACHA20_BLOCK_BYTES];

    if (!state || !state->ready || !out || !len || len > CHACHA20_BLOCK_BYTES ||
        state->generated > DRBG_RESEED_BYTES - len || state->counter >= U32_MAX - 1)
        return -1;
    uintptr_t address = (uintptr_t)out;
    uintptr_t state_address = (uintptr_t)state;

    if (address >= state_address ? address - state_address < sizeof(*state) :
        state_address - address < len)
        return -1;
    chacha20_block(state->key, state->nonce, state->counter, block);
    chacha20_block(state->key, state->nonce, state->counter + 1, rekey);
    memcpy(out, block, len);
    memcpy(state->key, rekey, sizeof(state->key));
    memcpy(state->nonce, rekey + sizeof(state->key), sizeof(state->nonce));
    state->counter = 0;
    state->generated += (u32)len;
    crypto_wipe(block, sizeof(block));
    crypto_wipe(rekey, sizeof(rekey));
    return 0;
}
