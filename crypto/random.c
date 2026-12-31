#include <freax/drbg.h>
#include <freax/random.h>
#include <freax/random_source.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/printk.h>
#include <freax/spinlock.h>
#include <asm/cpu.h>

static struct spinlock random_lock = SPINLOCK_INITIALIZER("random");
static struct chacha_drbg random_state;

static bool rdrand_available(void *context)
{
    u32 a, b, c, d;

    (void)context;
    cpuid_leaf(1, &a, &b, &c, &d);
    return (c & (1u << 30)) != 0;
}

static bool rdrand_word(void *context, u64 *value)
{
    u8 ok;
    u64 word;

    (void)context;
    __asm__ volatile("rdrand %0; setc %1" : "=r"(word), "=qm"(ok));
    if (ok)
        *value = word;
    return ok != 0;
}

static bool tsc_available(void *context)
{
    (void)context;
    return true;
}

static bool tsc_word(void *context, u64 *value)
{
    static u64 mix;

    (void)context;
    mix = mix * 6364136223846793005ull + read_tsc() + 1;
    *value = mix ^ (mix >> 29);
    return true;
}

static struct random_source hardware_source = {
    .available = rdrand_available,
    .read_word = rdrand_word,
};

static struct random_source fallback_source = {
    .available = tsc_available,
    .read_word = tsc_word,
};

static struct random_source *active_source = &fallback_source;

void random_init(void)
{
    active_source = rdrand_available(NULL) ? &hardware_source : &fallback_source;
    if (random_seed_from_source(&random_state, active_source) != 0) {
        pr_warn("random: unavailable (no usable seed)\n");
        return;
    }
    pr_info("random: ChaCha20 ready (%s)\n",
            active_source == &hardware_source ? "RDRAND" : "TSC");
}

int random_bytes(void *out, usize len)
{
    u8 *p = out;
    usize done = 0;
    u64 flags;

    if (!out || !len)
        return -EINVAL;
    flags = spin_lock_irqsave(&random_lock);
    if (!random_state.ready) {
        spin_unlock_irqrestore(&random_lock, flags);
        return -EAGAIN;
    }
    while (done < len) {
        usize n = len - done;

        if (n > CHACHA20_BLOCK_BYTES)
            n = CHACHA20_BLOCK_BYTES;
        if (random_generate_from_source(&random_state, active_source,
                                        p + done, n) != 0) {
            spin_unlock_irqrestore(&random_lock, flags);
            return -EAGAIN;
        }
        done += n;
    }
    spin_unlock_irqrestore(&random_lock, flags);
    return (int)done;
}
