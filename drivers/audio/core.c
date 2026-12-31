#include <freax/audio.h>
#include <freax/sched.h>
#include <freax/mm.h>
#include <freax/string.h>
#include <freax/spinlock.h>
#include <freax/wait.h>
#include <freax/errno.h>

#define AUDIO_QUEUE_SLOTS 64
#define AUDIO_QUEUE_MAX_BYTES (2 * 1024 * 1024)
#define AUDIO_BATCH_MAX (256 * 1024)

struct audio_chunk {
    u8 *data;
    usize len;
    u32 rate;
};

static struct audio_chunk audio_q[AUDIO_QUEUE_SLOTS];
static struct spinlock audio_q_lock = SPINLOCK_INITIALIZER("audioq");
static struct wait_queue audio_q_wait = WAIT_QUEUE_INITIALIZER(audio_q_wait);
static struct wait_queue audio_space_wait = WAIT_QUEUE_INITIALIZER(audio_space_wait);
static struct wait_queue audio_drain_wait = WAIT_QUEUE_INITIALIZER(audio_drain_wait);
static u32 audio_head;
static u32 audio_tail;
static u32 audio_count;
static u32 audio_queued_bytes;
static u32 audio_in_flight;
static u64 audio_submitted;
static u64 audio_flushed;
static bool audio_hw_ready;
static bool use_hda;
static bool use_sb16;
static bool use_es1371;

static int audio_hw_play(const void *buf, usize len, u32 rate)
{
    if (use_hda)
        return hda_play(buf, len, rate);
    if (use_sb16)
        return sb16_play(buf, len, rate);
    if (use_es1371)
        return es1371_play(buf, len, rate);
    return ac97_play(buf, len, rate);
}

static void audio_worker_main(void *arg)
{
    u8 *batch = kmalloc(AUDIO_BATCH_MAX);

    (void)arg;
    if (!batch)
        return;
    for (;;) {
        u64 flags = spin_lock_irqsave(&audio_q_lock);
        u32 rate;
        usize total = 0;

        while (audio_count == 0)
            wait_sleep_locked(&audio_q_wait, &audio_q_lock, &flags);
        rate = audio_q[audio_head].rate;
        while (audio_count > 0 && audio_q[audio_head].rate == rate &&
               total + audio_q[audio_head].len <= AUDIO_BATCH_MAX) {
            struct audio_chunk *chunk = &audio_q[audio_head];
            usize n = chunk->len;

            memcpy(batch + total, chunk->data, n);
            total += n;
            kfree(chunk->data);
            chunk->data = NULL;
            chunk->len = 0;
            if (audio_queued_bytes >= n)
                audio_queued_bytes -= (u32)n;
            audio_head = (audio_head + 1) % AUDIO_QUEUE_SLOTS;
            audio_count--;
        }
        audio_in_flight = (u32)total;
        spin_unlock_irqrestore(&audio_q_lock, flags);
        wait_queue_wake_all(&audio_space_wait);
        (void)audio_hw_play(batch, total, rate);
        flags = spin_lock_irqsave(&audio_q_lock);
        audio_in_flight = 0;
        if (audio_count == 0)
            wait_queue_wake_all(&audio_drain_wait);
        spin_unlock_irqrestore(&audio_q_lock, flags);
    }
}

int audio_init(void)
{
    if (ac97_init() == 0) {
        audio_hw_ready = true;
    } else if (hda_init() == 0) {
        use_hda = true;
        audio_hw_ready = true;
    } else if (sb16_init() == 0) {
        use_sb16 = true;
        audio_hw_ready = true;
    } else if (es1371_init() == 0) {
        use_es1371 = true;
        audio_hw_ready = true;
    }
    pcspk_init();
    if (!audio_hw_ready)
        return -1;
    if (!kthread_create("audiod", audio_worker_main, NULL))
        return -ENOMEM;
    return 0;
}

int audio_set_volume(int percent)
{
    if (use_hda)
        return hda_set_volume(percent);
    if (use_sb16)
        return sb16_set_volume(percent);
    if (use_es1371)
        return es1371_set_volume(percent);
    return ac97_set_volume(percent);
}

bool audio_present(void)
{
    if (use_hda)
        return hda_present();
    if (use_sb16)
        return sb16_present();
    if (use_es1371)
        return es1371_present();
    return ac97_present();
}

int audio_play(const void *buf, usize len, u32 rate)
{
    if (use_hda)
        return hda_play(buf, len, rate);
    if (use_sb16)
        return sb16_play(buf, len, rate);
    if (use_es1371)
        return es1371_play(buf, len, rate);
    return ac97_play(buf, len, rate);
}

int audio_submit(void *buf, usize len, u32 rate)
{
    u64 flags;

    if (!buf || !len || len > AUDIO_BATCH_MAX)
        return -EINVAL;
    if (!rate)
        rate = 48000;
    if (!audio_hw_ready)
        return -ENODEV;
    flags = spin_lock_irqsave(&audio_q_lock);
    while (audio_count >= AUDIO_QUEUE_SLOTS ||
           audio_queued_bytes + len > AUDIO_QUEUE_MAX_BYTES)
        wait_sleep_locked(&audio_space_wait, &audio_q_lock, &flags);
    audio_q[audio_tail].data = buf;
    audio_q[audio_tail].len = len;
    audio_q[audio_tail].rate = rate;
    audio_tail = (audio_tail + 1) % AUDIO_QUEUE_SLOTS;
    audio_count++;
    audio_queued_bytes += (u32)len;
    audio_submitted += len;
    spin_unlock_irqrestore(&audio_q_lock, flags);
    wait_queue_wake_one(&audio_q_wait);
    return 0;
}

int audio_drain(void)
{
    u64 flags;

    if (!audio_hw_ready)
        return -ENODEV;
    for (;;) {
        flags = spin_lock_irqsave(&audio_q_lock);
        if (audio_count == 0 && audio_in_flight == 0) {
            spin_unlock_irqrestore(&audio_q_lock, flags);
            return 0;
        }
        wait_sleep_locked(&audio_drain_wait, &audio_q_lock, &flags);
        spin_unlock_irqrestore(&audio_q_lock, flags);
    }
}

int audio_flush(void)
{
    u64 flags = spin_lock_irqsave(&audio_q_lock);
    u32 dropped = audio_count;
    bool empty;

    while (audio_count > 0) {
        struct audio_chunk *chunk = &audio_q[audio_head];

        kfree(chunk->data);
        chunk->data = NULL;
        chunk->len = 0;
        audio_head = (audio_head + 1) % AUDIO_QUEUE_SLOTS;
        audio_count--;
    }
    audio_tail = audio_head;
    audio_queued_bytes = 0;
    audio_flushed += dropped;
    empty = audio_count == 0 && audio_in_flight == 0;
    spin_unlock_irqrestore(&audio_q_lock, flags);
    wait_queue_wake_all(&audio_space_wait);
    if (empty)
        wait_queue_wake_all(&audio_drain_wait);
    return (int)dropped;
}

void audio_info(struct freax_audio_info *info)
{
    if (use_hda) {
        hda_info(info);
        return;
    }
    if (use_sb16) {
        sb16_info(info);
        return;
    }
    if (use_es1371) {
        es1371_info(info);
        return;
    }
    ac97_info(info);
}
