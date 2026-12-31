#include <stddef.h>
#include <stdint.h>
#include <wchar.h>
#include <locale.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netdb.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <pwd.h>
#include <grp.h>
#include "fxlibc.h"
#include <pthread.h>
#include <time.h>

size_t wcslen(const wchar_t *s)
{
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

wchar_t *wcscpy(wchar_t *d, const wchar_t *s)
{
    wchar_t *r = d;
    while ((*d++ = *s++))
        ;
    return r;
}

wchar_t *wcsncpy(wchar_t *d, const wchar_t *s, size_t n)
{
    size_t i = 0;
    for (; i < n && s[i]; i++)
        d[i] = s[i];
    for (; i < n; i++)
        d[i] = 0;
    return d;
}

int wcscmp(const wchar_t *a, const wchar_t *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (int)*a - (int)*b;
}

int wcsncmp(const wchar_t *a, const wchar_t *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i])
            return (int)a[i] - (int)b[i];
        if (!a[i])
            return 0;
    }
    return 0;
}

wchar_t *wcschr(const wchar_t *s, wchar_t c)
{
    for (;; s++) {
        if (*s == c)
            return (wchar_t *)s;
        if (!*s)
            return NULL;
    }
}

wchar_t *wcsrchr(const wchar_t *s, wchar_t c)
{
    const wchar_t *r = NULL;
    for (;; s++) {
        if (*s == c)
            r = s;
        if (!*s)
            return (wchar_t *)r;
    }
}

wchar_t *wcsstr(const wchar_t *h, const wchar_t *n)
{
    if (!*n)
        return (wchar_t *)h;
    for (; *h; h++) {
        const wchar_t *a = h;
        const wchar_t *b = n;
        while (*a && *b && *a == *b) {
            a++;
            b++;
        }
        if (!*b)
            return (wchar_t *)h;
    }
    return NULL;
}

wchar_t *wmemcpy(wchar_t *d, const wchar_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        d[i] = s[i];
    return d;
}

wchar_t *wmemmove(wchar_t *d, const wchar_t *s, size_t n)
{
    if (d < s) {
        for (size_t i = 0; i < n; i++)
            d[i] = s[i];
    } else if (d > s) {
        for (size_t i = n; i > 0; i--)
            d[i - 1] = s[i - 1];
    }
    return d;
}

wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (s[i] == c)
            return (wchar_t *)(s + i);
    return NULL;
}

int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i])
            return (int)a[i] - (int)b[i];
    }
    return 0;
}

wchar_t *wmemset(wchar_t *s, wchar_t c, size_t n)
{
    for (size_t i = 0; i < n; i++)
        s[i] = c;
    return s;
}

size_t mbrtowc(wchar_t *pwc, const char *s, size_t n, mbstate_t *ps)
{
    unsigned char c;
    uint32_t cp;
    size_t need;
    (void)ps;
    if (!s)
        return 0;
    if (!n)
        return (size_t)-2;
    c = (unsigned char)s[0];
    if (c < 0x80) {
        if (pwc)
            *pwc = c;
        return c ? 1 : 0;
    }
    if ((c & 0xe0) == 0xc0) {
        need = 2;
        cp = c & 0x1f;
    } else if ((c & 0xf0) == 0xe0) {
        need = 3;
        cp = c & 0x0f;
    } else if ((c & 0xf8) == 0xf0) {
        need = 4;
        cp = c & 0x07;
    } else {
        return (size_t)-1;
    }
    if (n < need)
        return (size_t)-2;
    for (size_t i = 1; i < need; i++) {
        if (((unsigned char)s[i] & 0xc0) != 0x80)
            return (size_t)-1;
        cp = (cp << 6) | ((unsigned char)s[i] & 0x3f);
    }
    if (pwc)
        *pwc = (wchar_t)cp;
    return need;
}

size_t wcrtomb(char *s, wchar_t wc, mbstate_t *ps)
{
    uint32_t cp = (uint32_t)wc;
    (void)ps;
    if (!s)
        return 1;
    if (cp < 0x80) {
        s[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        s[0] = (char)(0xc0 | (cp >> 6));
        s[1] = (char)(0x80 | (cp & 0x3f));
        return 2;
    }
    if (cp < 0x10000) {
        s[0] = (char)(0xe0 | (cp >> 12));
        s[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
        s[2] = (char)(0x80 | (cp & 0x3f));
        return 3;
    }
    s[0] = (char)(0xf0 | (cp >> 18));
    s[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
    s[2] = (char)(0x80 | ((cp >> 6) & 0x3f));
    s[3] = (char)(0x80 | (cp & 0x3f));
    return 4;
}

size_t mbstowcs(wchar_t *dst, const char *src, size_t n)
{
    size_t count = 0;
    mbstate_t st = {0};
    while (*src) {
        wchar_t wc;
        size_t used = mbrtowc(&wc, src, 4, &st);
        if (used == (size_t)-1 || used == (size_t)-2)
            return (size_t)-1;
        if (dst && count < n)
            dst[count] = wc;
        count++;
        src += used;
    }
    if (dst && count < n)
        dst[count] = 0;
    return count;
}

size_t wcstombs(char *dst, const wchar_t *src, size_t n)
{
    size_t count = 0;
    mbstate_t st = {0};
    while (*src) {
        char buf[4];
        size_t used = wcrtomb(buf, *src, &st);
        if (dst && count + used <= n)
            memcpy(dst + count, buf, used);
        count += used;
        src++;
    }
    if (dst && count < n)
        dst[count] = 0;
    return count;
}

int iswspace(wint_t c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
int iswalpha(wint_t c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
int iswdigit(wint_t c) { return c >= '0' && c <= '9'; }
int iswalnum(wint_t c) { return iswalpha(c) || iswdigit(c); }
int iswprint(wint_t c) { return c >= 0x20 && c < 0x7f; }
int iswupper(wint_t c) { return c >= 'A' && c <= 'Z'; }
int iswlower(wint_t c) { return c >= 'a' && c <= 'z'; }
int iswcntrl(wint_t c) { return c < 0x20 || c == 0x7f; }
int iswpunct(wint_t c) { return iswprint(c) && !iswalnum(c) && !iswspace(c); }
wint_t towlower(wint_t c) { return iswupper(c) ? c + 32 : c; }
wint_t towupper(wint_t c) { return iswlower(c) ? c - 32 : c; }

char *setlocale(int category, const char *locale) { (void)category; (void)locale; return "C"; }
struct lconv *localeconv(void) { static struct lconv lc = {".", "", ""}; return &lc; }

int select(int nfds, fd_set *rd, fd_set *wr, fd_set *ex, struct timeval *tv)
{
    (void)nfds; (void)rd; (void)wr; (void)ex; (void)tv;
    errno = ENOSYS;
    return -1;
}

int socket(int d, int t, int p) { (void)d; (void)t; (void)p; errno = ENOSYS; return -1; }
int bind(int fd, const struct sockaddr *a, socklen_t l) { (void)fd; (void)a; (void)l; errno = ENOSYS; return -1; }
int connect(int fd, const struct sockaddr *a, socklen_t l) { (void)fd; (void)a; (void)l; errno = ENOSYS; return -1; }
int listen(int fd, int n) { (void)fd; (void)n; errno = ENOSYS; return -1; }
int accept(int fd, struct sockaddr *a, socklen_t *l) { (void)fd; (void)a; (void)l; errno = ENOSYS; return -1; }
int getsockname(int fd, struct sockaddr *a, socklen_t *l) { (void)fd; (void)a; (void)l; errno = ENOSYS; return -1; }
int setsockopt(int fd, int l, int n, const void *v, socklen_t ol) { (void)fd; (void)l; (void)n; (void)v; (void)ol; errno = ENOSYS; return -1; }
int shutdown(int fd, int how) { (void)fd; (void)how; errno = ENOSYS; return -1; }
int getaddrinfo(const char *n, const char *s, const struct addrinfo *h, struct addrinfo **r) { (void)n; (void)s; (void)h; (void)r; return -2; }
void freeaddrinfo(struct addrinfo *r) { (void)r; }
const char *gai_strerror(int e) { (void)e; return "not supported"; }
int getnameinfo(const struct sockaddr *a, unsigned int l, char *h, unsigned int hl, char *s, unsigned int sl, int f) { (void)a; (void)l; (void)h; (void)hl; (void)s; (void)sl; (void)f; return -2; }
struct hostent *gethostbyname(const char *n) { (void)n; return NULL; }

int tcgetattr(int fd, struct termios *t) { (void)fd; (void)t; return -1; }
int tcsetattr(int fd, int a, const struct termios *t) { (void)fd; (void)a; (void)t; return -1; }
int ioctl(int fd, unsigned long req, ...) { (void)fd; (void)req; errno = ENOTTY; return -1; }

static struct passwd pw = {"root", "x", 0, 0, "root", "/root", "/bin/sh"};
static struct group gr = {"root", "x", 0, NULL};
struct passwd *getpwuid(unsigned int uid) { return uid == 0 ? &pw : NULL; }
struct passwd *getpwnam(const char *name) { return name && name[0] == 'r' ? &pw : NULL; }
struct group *getgrgid(unsigned int gid) { return gid == 0 ? &gr : NULL; }
struct group *getgrnam(const char *name) { return name && name[0] == 'r' ? &gr : NULL; }

double fabs(double x) { return x < 0 ? -x : x; }
double floor(double x) { long v = (long)x; return (double)(v > x ? v - 1 : v); }
double ceil(double x) { long v = (long)x; return (double)(v < x ? v + 1 : v); }
double fmod(double x, double y) { if (!y) return 0; return x - (long)(x / y) * y; }
double ldexp(double x, int e) { while (e > 0) { x *= 2; e--; } while (e < 0) { x /= 2; e++; } return x; }
double frexp(double x, int *e) { if (e) *e = 0; return x; }
double pow(double x, double y) { (void)y; return x; }
double sqrt(double x) { (void)x; return x; }
double sin(double x) { (void)x; return 0; }
double cos(double x) { (void)x; return 1; }
double tan(double x) { (void)x; return 0; }
double exp(double x) { (void)x; return 1; }
double log(double x) { (void)x; return 0; }
double log10(double x) { (void)x; return 0; }
double acosh(double x) { (void)x; return 0; }
double asinh(double x) { (void)x; return 0; }
double atanh(double x) { (void)x; return 0; }
double erf(double x) { (void)x; return 0; }
double erfc(double x) { (void)x; return 0; }
double expm1(double x) { (void)x; return 0; }
double log1p(double x) { (void)x; return 0; }
double log2(double x) { (void)x; return 0; }

double atan2(double y,double x){(void)x;(void)y;return 0;}
double atan(double x){(void)x;return 0;}
double asin(double x){(void)x;return 0;}
double acos(double x){(void)x;return 0;}
double sinh(double x){(void)x;return 0;}
double cosh(double x){(void)x;return 1;}
double tanh(double x){(void)x;return 0;}
double cbrt(double x){(void)x;return x;}
double exp2(double x){(void)x;return 1;}
double logb(double x){(void)x;return 0;}
double scalbn(double x,int e){(void)e;return x;}
double nan(const char*s){(void)s;return 0;}

int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m,
                           const struct timespec *t)
{
    (void)t;
    return pthread_cond_wait(c, m);
}

int pthread_mutex_timedlock(pthread_mutex_t *m, const struct timespec *t)
{
    (void)t;
    return pthread_mutex_lock(m);
}

long wcstol(const wchar_t *s, wchar_t **e, int base)
{
    long v = 0; int neg = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    if (!base) base = 10;
    while (*s >= '0' && *s <= '9') { v = v * base + (*s - '0'); s++; }
    if (e) *e = (wchar_t *)s;
    return neg ? -v : v;
}

wchar_t *wcstok(wchar_t *s, const wchar_t *d, wchar_t **p)
{
    wchar_t *start;
    if (!s) s = *p;
    if (!s) return NULL;
    while (*s && wcschr(d, *s)) s++;
    if (!*s) { *p = NULL; return NULL; }
    start = s;
    while (*s && !wcschr(d, *s)) s++;
    if (*s) { *s = 0; *p = s + 1; } else *p = NULL;
    return start;
}

void setbuf(FILE *stream, char *buf) { (void)stream; (void)buf; }

struct tm *localtime_r(const time_t *t, struct tm *r) { struct tm *x = localtime(t); if (x && r) *r = *x; return r; }
struct tm *gmtime_r(const time_t *t, struct tm *r) { return localtime_r(t, r); }
int clock_getres(int id, struct timespec *ts) { (void)id; if (ts) { ts->tv_sec=0; ts->tv_nsec=1; } return 0; }
