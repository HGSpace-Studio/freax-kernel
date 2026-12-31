#ifndef FREAX_TIME_H
#define FREAX_TIME_H

#include <freax/types.h>

#define NSEC_PER_SEC  1000000000ull
#define NSEC_PER_MSEC 1000000ull
#define NSEC_PER_USEC 1000ull

#define HZ CONFIG_HZ

enum time_tick_source {
    TICK_SRC_PIT = 0,
    TICK_SRC_APIC = 1,
};

struct timespec64 {
    s64 tv_sec;
    s64 tv_nsec;
};

void time_init(void);
void time_pit_start(void);
void time_set_tick_source(enum time_tick_source src);
const char *time_tick_source_name(void);
u64 time_irq_latency_p99_us(void);
u64 time_irq_latency_baseline_us(void);
u64 time_irq_latency_max_us(void);
u64 time_irq_latency_samples(void);
void time_latency_refresh(void);
u64 time_uptime_ns(void);
u64 time_uptime_ms(void);
u64 time_tsc_hz(void);
u64 time_tsc_to_ns(u64 delta);
u64 time_monotonic_ns(void);
void time_add_ns(u64 ns);
void time_sleep_ms(u64 ms);
void time_sleep_us(u64 us);
void time_tick(void);
u64 time_ticks(void);
u64 time_cpu_irq_ticks(u32 cpu);
u64 time_wall_unix(void);
void time_set_wall_unix(u64 sec);
void time_note_drop(u64 ms);
u64 time_dropped_ms(void);
void time_jitter_start(void);
void time_jitter_stop(void);
bool time_jitter_stats(u64 *min_ns, u64 *max_ns, u64 *avg_ns, u64 *count,
                       u64 *span_ns);

#endif
