#include <freax/types.h>
#include <freax/time.h>
#include <freax/compiler.h>
#include <freax/printk.h>
#include <asm/io.h>
#include <asm/cpu.h>
#include <asm/percpu.h>

#define PIT_CMD          0x43
#define PIT_CH0          0x40
#define PIT_CH2          0x42
#define PORT61           0x61
#define PORT61_GATE2     0x01
#define PORT61_SPK_DATA  0x02
#define PORT61_OUT2      0x20
#define RTC_INDEX        0x70
#define RTC_DATA         0x71
#define RTC_REG_SEC      0x00
#define RTC_REG_MIN      0x02
#define RTC_REG_HOUR     0x04
#define RTC_REG_DAY      0x07
#define RTC_REG_MONTH    0x08
#define RTC_REG_YEAR     0x09
#define RTC_REG_CENTURY  0x32
#define RTC_REG_STATUS_A 0x0A
#define RTC_REG_STATUS_B 0x0B
#define RTC_UIP          0x80
#define RTC_BINARY       0x04
#define RTC_24H          0x02

#define PIT_FREQ         1193182ull
#define CALIBRATE_MS     20ull
#define CALIBRATE_COUNT  ((u16)(PIT_FREQ * CALIBRATE_MS / 1000ull))
#define PIT_WAIT_SPIN    2000000u
#define TSC_HZ_MIN       1000000ull
#define TSC_HZ_MAX       10000000000ull

extern u64 boot_tsc_entry;

/* 契约（硬件时序）：PIT 通道 2 用 mode 0，先写命令字再写计数低/高字节；
 * 通过 0x61 bit0 开门控、bit1 关扬声器，轮询 0x61 bit5 (OUT2) 由低变高判定到期，
 * 轮询上限 PIT_WAIT_SPIN，超时即判本次采样失败。通道 0 的 tick 除法因子
 * 等于 1193182/HZ，写入顺序与通道 2 相同。RTC 读取前必须等待 UIP=0。
 */
static u64 tsc_hz;
static u64 ns_per_sec_mult;
static u64 boot_tsc;
static u64 rtc_boot_sec;
static u64 extra_ns;
static volatile u64 ticks;
static u64 dropped_ms;

static volatile u64 jitter_on;
static u64 jitter_last_tsc;
static u64 jitter_min;
static u64 jitter_max;
static u64 jitter_sum;
static u64 jitter_count;

static enum time_tick_source tick_src;

DEFINE_PER_CPU(u64, irq_tick_count);

u64 time_cpu_irq_ticks(u32 cpu)
{
    return *per_cpu_ptr(irq_tick_count, cpu);
}

#define LAT_BUCKETS 4096u
static u32 lat_hist[LAT_BUCKETS];
static u64 lat_total;
static u64 lat_overflow;
static u64 lat_max_ns;
static u64 lat_last_tsc;
#define GAP_BUCKETS 2048u
static u32 gap_hist[GAP_BUCKETS];
static u32 gap_baseline_us;
static u64 lat_gap_count;
static u32 lat_warmup = 1024;

static volatile u32 gap_recalc;

static void gap_baseline_update(void)
{
    u32 best = 0, best_i = 0;

    gap_recalc = 0;
    for (u32 i = 1; i < GAP_BUCKETS; i++) {
        if (gap_hist[i] > best) {
            best = gap_hist[i];
            best_i = i;
        }
    }
    if (best >= 16)
        gap_baseline_us = best_i;
}

void time_latency_refresh(void)
{
    if (gap_recalc)
        gap_baseline_update();
}

static bool pit2_wait_out2(void)
{
    for (u32 spin = 0; spin < PIT_WAIT_SPIN; spin++) {
        if (inb(PORT61) & PORT61_OUT2)
            return true;
        cpu_relax();
    }
    return false;
}

static bool pit2_start(u16 count)
{
    u8 gate = inb(PORT61);

    outb(PORT61, (u8)((gate & ~PORT61_SPK_DATA) | PORT61_GATE2));
    outb(PIT_CMD, 0xB0);
    outb(PIT_CH2, (u8)(count & 0xFF));
    outb(PIT_CH2, (u8)(count >> 8));
    return (inb(PORT61) & PORT61_OUT2) == 0;
}

static void pit0_start_tick(void)
{
    u32 divisor = (u32)(PIT_FREQ / HZ);

    if (divisor == 0)
        divisor = 1;
    if (divisor > 0xFFFF)
        divisor = 0xFFFF;
    outb(PIT_CMD, 0x36);
    outb(PIT_CH0, (u8)(divisor & 0xFF));
    outb(PIT_CH0, (u8)(divisor >> 8));
}

static u64 cpuid_tsc_hz(void)
{
    u32 a, b, c, d;

    cpuid_leaf(0x16, &a, &b, &c, &d);
    if (a != 0 && a != 0xFFFFFFFFu)
        return (u64)a * 1000000ull;
    cpuid_leaf(0x15, &a, &b, &c, &d);
    if (a && b && c && c != 0xFFFFFFFFu)
        return (u64)c * b / a;
    return 0;
}

static u64 measure_once(bool *ok)
{
    u64 t0, t1;

    *ok = false;
    if (!pit2_start(CALIBRATE_COUNT))
        return 0;
    t0 = read_tsc();
    if (!pit2_wait_out2())
        return 0;
    t1 = read_tsc();
    if (t1 <= t0)
        return 0;
    *ok = true;
    return (t1 - t0) * 1000ull / CALIBRATE_MS;
}

static u64 calibrate_tsc(void)
{
    u64 samples[3];
    u32 n = 0;

    for (u32 i = 0; i < 3; i++) {
        bool ok;
        u64 hz = measure_once(&ok);

        if (ok && hz > TSC_HZ_MIN && hz < TSC_HZ_MAX)
            samples[n++] = hz;
    }
    if (n == 0) {
        u64 cpu = cpuid_tsc_hz();

        return cpu ? cpu : 2000000000ull;
    }
    for (u32 i = 1; i < n; i++) {
        u64 v = samples[i];
        u32 j = i;

        while (j > 0 && samples[j - 1] > v) {
            samples[j] = samples[j - 1];
            j--;
        }
        samples[j] = v;
    }
    return samples[n / 2];
}

static u8 rtc_read(u8 reg)
{
    outb(RTC_INDEX, reg);
    return inb(RTC_DATA);
}

static bool rtc_updating(void)
{
    return (rtc_read(RTC_REG_STATUS_A) & RTC_UIP) != 0;
}

static u32 bcd_to_bin(u32 v)
{
    return (v & 0x0F) + ((v >> 4) * 10);
}

static u64 days_from_civil(s64 y, u32 m, u32 d)
{
    y -= m <= 2;
    s64 era = (y >= 0 ? y : y - 399) / 400;
    u32 yoe = (u32)(y - era * 400);
    u32 doy = (153u * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    u32 doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;

    return (u64)(era * 146097 + (s64)doe - 719468);
}

static u64 rtc_seconds(void)
{
    u32 spin = 0;

    while (rtc_updating() && spin++ < 100000)
        cpu_relax();
    u8 sec = rtc_read(RTC_REG_SEC);
    u8 min = rtc_read(RTC_REG_MIN);
    u8 hour = rtc_read(RTC_REG_HOUR);
    u8 day = rtc_read(RTC_REG_DAY);
    u8 month = rtc_read(RTC_REG_MONTH);
    u8 year = rtc_read(RTC_REG_YEAR);
    u8 century = rtc_read(RTC_REG_CENTURY);
    u8 status_b = rtc_read(RTC_REG_STATUS_B);

    if (!(status_b & RTC_BINARY)) {
        sec = (u8)bcd_to_bin(sec);
        min = (u8)bcd_to_bin(min);
        hour = (u8)bcd_to_bin((u8)(hour & 0x7F));
        day = (u8)bcd_to_bin(day);
        month = (u8)bcd_to_bin(month);
        year = (u8)bcd_to_bin(year);
    }
    u32 full_year = 2000u + year;

    if (century >= 19 && century <= 99) {
        u32 c = (status_b & RTC_BINARY) ? century : bcd_to_bin(century);

        if (c >= 19 && c <= 99)
            full_year = c * 100u + year;
    }
    if (month < 1 || month > 12 || day < 1 || day > 31)
        return 0;
    u64 days = days_from_civil((s64)full_year, month, day);

    return days * 86400ull + (u64)hour * 3600ull + (u64)min * 60ull + sec;
}

static u64 tsc_to_ns(u64 delta)
{
    unsigned __int128 v;

    if (!ns_per_sec_mult)
        return 0;
    v = (unsigned __int128)delta * ns_per_sec_mult;
    return (u64)(v >> 32);
}

u64 time_tsc_to_ns(u64 delta)
{
    return tsc_to_ns(delta);
}

void time_init(void)
{
    tsc_hz = calibrate_tsc();
    boot_tsc = boot_tsc_entry ? boot_tsc_entry : read_tsc();
    if (read_tsc() < boot_tsc)
        boot_tsc = read_tsc();
    rtc_boot_sec = rtc_seconds();
    if (tsc_hz)
        ns_per_sec_mult =
            (u64)(((unsigned __int128)NSEC_PER_SEC << 32) / tsc_hz);
    pr_debug("time: tsc=%lu Hz rtc=%lu\n", tsc_hz, rtc_boot_sec);
}

void time_pit_start(void)
{
    pit0_start_tick();
    tick_src = TICK_SRC_PIT;
}

const char *time_tick_source_name(void)
{
    return tick_src == TICK_SRC_APIC ? "apic" : "pit";
}

void time_set_tick_source(enum time_tick_source src)
{
    tick_src = src;
}

u64 time_tsc_hz(void)
{
    return tsc_hz;
}

u64 time_uptime_ns(void)
{
    u64 delta;

    if (!tsc_hz)
        return extra_ns;
    delta = read_tsc() - boot_tsc;
    return tsc_to_ns(delta) + extra_ns;
}

u64 time_uptime_ms(void)
{
    return time_uptime_ns() / NSEC_PER_MSEC;
}

u64 time_monotonic_ns(void)
{
    return time_uptime_ns();
}

u64 time_wall_unix(void)
{
    if (!rtc_boot_sec)
        return 0;
    return rtc_boot_sec + time_uptime_ns() / NSEC_PER_SEC;
}

void time_set_wall_unix(u64 sec)
{
    u64 up = time_uptime_ns() / NSEC_PER_SEC;

    rtc_boot_sec = sec > up ? sec - up : 0;
}

void time_add_ns(u64 ns)
{
    extra_ns += ns;
}

static void latency_note(u64 now)
{
    u64 gap, us, late_us;

    if (!tsc_hz) {
        lat_last_tsc = now;
        return;
    }
    if (!lat_last_tsc) {
        lat_last_tsc = now;
        return;
    }
    gap = now - lat_last_tsc;
    lat_last_tsc = now;
    us = tsc_to_ns(gap) / NSEC_PER_USEC;
    if (us < GAP_BUCKETS)
        gap_hist[us]++;
    lat_gap_count++;
    if ((lat_gap_count & 0xFF) == 0)
        gap_recalc = 1;
    if (lat_warmup) {
        lat_warmup--;
        return;
    }
    if (!gap_baseline_us)
        return;
    late_us = us > gap_baseline_us ? us - gap_baseline_us : 0;
    if (late_us >= LAT_BUCKETS) {
        lat_overflow++;
        late_us = LAT_BUCKETS - 1;
    }
    lat_hist[late_us]++;
    lat_total++;
    if (late_us * NSEC_PER_USEC > lat_max_ns)
        lat_max_ns = late_us * NSEC_PER_USEC;
}

u64 time_irq_latency_p99_us(void)
{
    u64 target, acc = 0;

    if (!lat_total)
        return 0;
    target = lat_total * 99ull / 100ull;
    if (!target)
        target = 1;
    for (u32 i = 0; i < LAT_BUCKETS; i++) {
        acc += lat_hist[i];
        if (acc >= target)
            return i;
    }
    return LAT_BUCKETS - 1;
}

u64 time_irq_latency_baseline_us(void)
{
    return gap_baseline_us;
}

u64 time_irq_latency_max_us(void)
{
    return lat_max_ns / NSEC_PER_USEC;
}

u64 time_irq_latency_samples(void)
{
    return lat_total;
}

void time_tick(void)
{
    u64 now = read_tsc();
    u32 cpu = percpu_cpu_id();

    (*this_cpu_ptr(irq_tick_count))++;
    if (cpu != 0)
        return;
    ticks++;
    latency_note(now);
    if (jitter_on) {
        u64 gap = now - jitter_last_tsc;

        jitter_last_tsc = now;
        if (jitter_count == 0 || gap < jitter_min)
            jitter_min = gap;
        if (gap > jitter_max)
            jitter_max = gap;
        jitter_sum += gap;
        jitter_count++;
    }
}

void time_jitter_start(void)
{
    jitter_min = ~0ull;
    jitter_max = 0;
    jitter_sum = 0;
    jitter_count = 0;
    jitter_last_tsc = read_tsc();
    jitter_on = 1;
}

void time_jitter_stop(void)
{
    jitter_on = 0;
}

bool time_jitter_stats(u64 *min_ns, u64 *max_ns, u64 *avg_ns, u64 *count,
                       u64 *span_ns)
{
    if (!jitter_count)
        return false;
    if (min_ns)
        *min_ns = tsc_to_ns(jitter_min);
    if (max_ns)
        *max_ns = tsc_to_ns(jitter_max);
    if (avg_ns)
        *avg_ns = tsc_to_ns(jitter_sum / jitter_count);
    if (count)
        *count = jitter_count;
    if (span_ns)
        *span_ns = tsc_to_ns(jitter_sum);
    return true;
}

u64 time_ticks(void)
{
    return ticks;
}

void time_note_drop(u64 ms)
{
    dropped_ms += ms;
}

u64 time_dropped_ms(void)
{
    return dropped_ms;
}

void time_sleep_us(u64 us)
{
    u64 hz = tsc_hz ? tsc_hz : 2000000000ull;
    u64 target = us * hz / 1000000ull;
    u64 start = read_tsc();

    while (read_tsc() - start < target)
        cpu_relax();
}

void time_sleep_ms(u64 ms)
{
    time_sleep_us(ms * 1000ull);
}