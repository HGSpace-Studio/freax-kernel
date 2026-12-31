#include <freax/drbg.h>

void crypto_wipe(void *ptr, usize len)
{
    volatile u8 *p = ptr;

    while (len--)
        *p++ = 0;
}

static u32 load32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void store32(u8 *p, u32 v)
{
    for (u32 i = 0; i < 4; i++)
        p[i] = (u8)(v >> (i * 8));
}

static u32 rotl(u32 v, u32 n)
{
    return (v << n) | (v >> (32 - n));
}

static void quarter(u32 *a, u32 *b, u32 *c, u32 *d)
{
    *a += *b;
    *d = rotl(*d ^ *a, 16);
    *c += *d;
    *b = rotl(*b ^ *c, 12);
    *a += *b;
    *d = rotl(*d ^ *a, 8);
    *c += *d;
    *b = rotl(*b ^ *c, 7);
}

void chacha20_block(const u8 key[CHACHA20_KEY_BYTES],
                    const u8 nonce[CHACHA20_NONCE_BYTES], u32 counter,
                    u8 out[CHACHA20_BLOCK_BYTES])
{
    static const u32 constant[4] = { 0x61707865, 0x3320646e, 0x79622d32, 0x6b206574 };
    u32 state[16], work[16];

    for (u32 i = 0; i < 4; i++)
        state[i] = constant[i];
    for (u32 i = 0; i < 8; i++)
        state[i + 4] = load32(key + 4 * i);
    state[12] = counter;
    for (u32 i = 0; i < 3; i++)
        state[i + 13] = load32(nonce + 4 * i);
    for (u32 i = 0; i < 16; i++)
        work[i] = state[i];

    for (u32 round = 0; round < 10; round++) {
        quarter(&work[0], &work[4], &work[8], &work[12]);
        quarter(&work[1], &work[5], &work[9], &work[13]);
        quarter(&work[2], &work[6], &work[10], &work[14]);
        quarter(&work[3], &work[7], &work[11], &work[15]);
        quarter(&work[0], &work[5], &work[10], &work[15]);
        quarter(&work[1], &work[6], &work[11], &work[12]);
        quarter(&work[2], &work[7], &work[8], &work[13]);
        quarter(&work[3], &work[4], &work[9], &work[14]);
    }
    for (u32 i = 0; i < 16; i++)
        store32(out + 4 * i, work[i] + state[i]);
    crypto_wipe(state, sizeof(state));
    crypto_wipe(work, sizeof(work));
}
