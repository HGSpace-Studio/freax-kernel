#include <freax/random_source.h>
#include <freax/errno.h>

static int source_seed(struct random_source *source, u8 seed[DRBG_SEED_BYTES])
{
    u64 previous = source->last_word;
    bool have_previous = source->have_last_word;
    u64 bits = 0;

    if (!source->available(source->context))
        goto fail;
    for (u32 i = 0; i < DRBG_SEED_BYTES / sizeof(u64); i++) {
        u64 word = 0;
        bool success = false;

        for (u32 attempt = 0; attempt < RANDOM_RDRAND_RETRIES; attempt++) {
            if (source->read_word(source->context, &word)) {
                success = true;
                break;
            }
        }
        if (!success || (have_previous && word == previous))
            goto fail;
        for (u32 j = 0; j < sizeof(u64); j++)
            seed[i * sizeof(u64) + j] = (u8)(word >> (8 * j));
        bits |= word;
        previous = word;
        have_previous = true;
    }
    if (!bits)
        goto fail;
    source->last_word = previous;
    source->have_last_word = true;
    return 0;
fail:
    crypto_wipe(seed, DRBG_SEED_BYTES);
    return -EAGAIN;
}

int random_seed_from_source(struct chacha_drbg *state, struct random_source *source)
{
    u8 seed[DRBG_SEED_BYTES];
    int ret;

    if (!state || !source || !source->available || !source->read_word)
        return -EINVAL;
    drbg_invalidate(state);
    ret = source_seed(source, seed);
    if (!ret && drbg_seed(state, seed))
        ret = -EAGAIN;
    crypto_wipe(seed, sizeof(seed));
    return ret;
}

int random_generate_from_source(struct chacha_drbg *state, struct random_source *source,
                                u8 *out, usize len)
{
    u8 seed[DRBG_SEED_BYTES];
    int ret;

    if (!state || !source || !source->available || !source->read_word ||
        !out || !len || len > CHACHA20_BLOCK_BYTES)
        return -EINVAL;
    if (!state->ready)
        return -EAGAIN;
    ret = source_seed(source, seed);
    if (!ret && drbg_reseed(state, seed))
        ret = -EAGAIN;
    crypto_wipe(seed, sizeof(seed));
    if (!ret && drbg_generate(state, out, len))
        ret = -EAGAIN;
    if (ret)
        drbg_invalidate(state);
    return ret;
}
