#include "fxlibc.h"
#include <setjmp.h>
#include <sys/time.h>
#include <time.h>
#include <stddef.h>
#include <stdint.h>
#include <uapi/freax/syscall.h>

int isatty(int fd)
{
    (void)fd;
    return 0;
}

int ftruncate(int fd, off_t length)
{
    return (int)fx_syscall3(FX_ftruncate, fd, length, 0);
}

int gettimeofday(struct timeval *tv, void *tz)
{
    struct timespec ts;

    (void)tz;
    if (!tv)
        return -1;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0)
        return -1;
    tv->tv_sec = ts.tv_sec;
    tv->tv_usec = ts.tv_nsec / 1000;
    return 0;
}

static void civil_from_days(long z, struct tm *tm)
{
    long era;
    unsigned long doe;
    unsigned long yoe;
    unsigned long y;
    unsigned long doy;
    unsigned long mp;
    unsigned long d;
    unsigned long m;

    z += 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = (unsigned long)(z - era * 146097);
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = yoe + era * 400;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    tm->tm_year = (int)y + (m <= 2) - 1900;
    tm->tm_mon = (int)m - 1;
    tm->tm_mday = (int)d;
}

struct tm *localtime(const time_t *t)
{
    static struct tm out;
    long days;
    long rem;
    long z;

    if (!t)
        return NULL;
    days = (long)(*t / 86400);
    rem = (long)(*t % 86400);
    if (rem < 0) {
        rem += 86400;
        days--;
    }
    civil_from_days(days, &out);
    out.tm_hour = (int)(rem / 3600);
    out.tm_min = (int)((rem % 3600) / 60);
    out.tm_sec = (int)(rem % 60);
    out.tm_wday = (int)((days + 4) % 7);
    if (out.tm_wday < 0)
        out.tm_wday += 7;
    out.tm_yday = 0;
    out.tm_isdst = 0;
    (void)z;
    return &out;
}

struct tm *gmtime(const time_t *t)
{
    return localtime(t);
}

time_t mktime(struct tm *tm)
{
    (void)tm;
    return 0;
}

static unsigned long long parse_uint(const char *s, char **end, int base)
{
    unsigned long long value = 0;
    int neg = 0;
    int any = 0;

    while (*s == ' ' || *s == '\t' || *s == '\n')
        s++;
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    if (base == 0) {
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
            base = 16;
            s += 2;
        } else if (s[0] == '0') {
            base = 8;
        } else {
            base = 10;
        }
    }
    for (int i = 0; i < 64; i++) {
        int digit;

        if (*s >= '0' && *s <= '9')
            digit = *s - '0';
        else if (*s >= 'a' && *s <= 'f')
            digit = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'F')
            digit = *s - 'A' + 10;
        else
            break;
        if (digit >= base)
            break;
        value = value * (unsigned long)base + (unsigned)digit;
        any = 1;
        s++;
    }
    if (end)
        *end = (char *)(any ? s : s);
    return neg ? (unsigned long long)(-(long long)value) : value;
}

long long strtoll(const char *s, char **end, int base)
{
    return (long long)parse_uint(s, end, base);
}

unsigned long long strtoull(const char *s, char **end, int base)
{
    return parse_uint(s, end, base);
}

double strtod(const char *s, char **end)
{
    double value = 0.0;
    double scale = 1.0;
    int neg = 0;
    int any = 0;

    while (*s == ' ' || *s == '\t')
        s++;
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    while (*s >= '0' && *s <= '9') {
        value = value * 10.0 + (*s - '0');
        any = 1;
        s++;
    }
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9') {
            scale /= 10.0;
            value += (*s - '0') * scale;
            any = 1;
            s++;
        }
    }
    if (end)
        *end = (char *)s;
    (void)any;
    return neg ? -value : value;
}

float strtof(const char *s, char **end)
{
    return (float)strtod(s, end);
}

long double strtold(const char *s, char **end)
{
    return (long double)strtod(s, end);
}

double ldexp(double x, int exp)
{
    while (exp > 0) {
        x *= 2.0;
        exp--;
    }
    while (exp < 0) {
        x /= 2.0;
        exp++;
    }
    return x;
}

double frexp(double x, int *exp)
{
    (void)x;
    if (exp)
        *exp = 0;
    return x;
}

double fabs(double x)
{
    return x < 0 ? -x : x;
}

double floor(double x)
{
    long v = (long)x;

    if ((double)v > x)
        v--;
    return (double)v;
}

double ceil(double x)
{
    long v = (long)x;

    if ((double)v < x)
        v++;
    return (double)v;
}

double pow(double x, double y)
{
    int n = (int)y;

    if (y != (double)n || n < 0)
        return x;
    double r = 1.0;
    for (int i = 0; i < n; i++)
        r *= x;
    return r;
}

double sqrt(double x)
{
    double r;

    if (x <= 0.0)
        return 0.0;
    r = x > 1.0 ? x : 1.0;
    for (int i = 0; i < 32; i++)
        r = 0.5 * (r + x / r);
    return r;
}

int remove(const char *path)
{
    return unlink(path);
}

int mkstemp(char *path)
{
    static unsigned long counter;
    int fd;

    if (!path)
        return -1;
    for (int attempt = 0; attempt < 100; attempt++) {
        unsigned long v = (unsigned long)getpid() * 7919 + counter++ + attempt;
        char *p = path + strlen(path);

        while (p > path && p[-1] == 'X')
            p--;
        snprintf(p, 7, "%06lu", v % 1000000);
        fd = open(path, O_CREAT | O_EXCL | O_RDWR, 0600);
        if (fd >= 0)
            return fd;
    }
    return -1;
}

char *realpath(const char *path, char *resolved)
{
    char *out = resolved;

    if (!out)
        out = malloc(256);
    if (!out)
        return NULL;
    if (getcwd(out, 256) == NULL)
        return NULL;
    if (path[0] == '/')
        snprintf(out, 256, "%s", path);
    else
        snprintf(out, 256, "%s/%s", out, path);
    return out;
}

int execvp(const char *file, char *const argv[])
{
    if (file[0] == '/')
        return execv(file, argv);
    char path[128];

    snprintf(path, sizeof(path), "/bin/%s", file);
    return execv(path, argv);
}

char *optarg;
int optind = 1;
int opterr = 1;
int optopt;

int getopt(int argc, char *const argv[], const char *optstring)
{
    static int pos;
    const char *arg;
    char *next;

    if (optind >= argc || !argv[optind])
        return -1;
    arg = argv[optind];
    if (arg[0] != '-' || arg[1] == 0)
        return -1;
    if (arg[1] == '-' && arg[2] == 0) {
        optind++;
        return -1;
    }
    if (pos == 0)
        pos = 1;
    optopt = (unsigned char)arg[pos];
    next = strchr(optstring, optopt);
    if (!next || optopt == ':') {
        pos++;
        if (arg[pos] == 0) {
            pos = 0;
            optind++;
        }
        return '?';
    }
    if (next[1] == ':') {
        if (arg[pos + 1]) {
            optarg = (char *)arg + pos + 1;
            pos = 0;
            optind++;
        } else {
            optind++;
            if (optind >= argc) {
                pos = 0;
                return '?';
            }
            optarg = (char *)argv[optind++];
            pos = 0;
        }
    } else {
        pos++;
        if (arg[pos] == 0) {
            pos = 0;
            optind++;
        }
    }
    return optopt;
}

int sscanf(const char *s, const char *fmt, ...)
{
    __builtin_va_list ap;
    int matched = 0;

    __builtin_va_start(ap, fmt);
    for (const char *f = fmt; *f; f++) {
        if (*f != '%' || f[1] != 'd')
            continue;
        while (*s == ' ' || *s == '\t')
            s++;
        int sign = 1;
        if (*s == '-') {
            sign = -1;
            s++;
        }
        int value = 0;
        if (*s < '0' || *s > '9')
            break;
        while (*s >= '0' && *s <= '9') {
            value = value * 10 + (*s - '0');
            s++;
        }
        int *out = __builtin_va_arg(ap, int *);
        if (out)
            *out = value * sign;
        matched++;
        f++;
    }
    __builtin_va_end(ap);
    return matched;
}
