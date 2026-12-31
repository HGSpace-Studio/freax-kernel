#ifndef FREAX_RANDOM_SOURCE_H
#define FREAX_RANDOM_SOURCE_H

#include <freax/drbg.h>

#define RANDOM_RDRAND_RETRIES 10u

struct random_source {
    bool (*available)(void *context);
    bool (*read_word)(void *context, u64 *word);
    void *context;
    u64 last_word;
    bool have_last_word;
};

int random_seed_from_source(struct chacha_drbg *state, struct random_source *source);
int random_generate_from_source(struct chacha_drbg *state, struct random_source *source,
                                u8 *out, usize len);

#endif
