#include <freax/types.h>
#include <freax/string.h>

typedef unsigned long kword_t __attribute__((may_alias, aligned(1)));
#define K_HASZERO(x) (((x) - 0x0101010101010101UL) & \
                      ~(x) & 0x8080808080808080UL)

void *memset(void *dst, int c, usize n)
{
    u8 *d = dst;
    u8 v = (u8)c;
    kword_t word = (kword_t)v * 0x0101010101010101ull;

    while (n >= 32) {
        kword_t *dw = (kword_t *)d;

        dw[0] = word;
        dw[1] = word;
        dw[2] = word;
        dw[3] = word;
        d += 32;
        n -= 32;
    }
    while (n >= 8) {
        *(kword_t *)d = word;
        d += 8;
        n -= 8;
    }
    while (n--)
        *d++ = v;
    return dst;
}

void *memcpy(void *dst, const void *src, usize n)
{
    u8 *d = dst;
    const u8 *s = src;

    while (n >= 32) {
        kword_t *dw = (kword_t *)d;
        const kword_t *sw = (const kword_t *)s;

        dw[0] = sw[0];
        dw[1] = sw[1];
        dw[2] = sw[2];
        dw[3] = sw[3];
        d += 32;
        s += 32;
        n -= 32;
    }
    while (n >= 8) {
        *(kword_t *)d = *(const kword_t *)s;
        d += 8;
        s += 8;
        n -= 8;
    }
    while (n--)
        *d++ = *s++;
    return dst;
}

void *memmove(void *dst, const void *src, usize n)
{
    u8 *d = dst;
    const u8 *s = src;

    if (d == s || n == 0)
        return dst;
    if (d < s)
        return memcpy(dst, src, n);
    d += n;
    s += n;
    while (n >= 32) {
        kword_t *dw;
        const kword_t *sw;

        d -= 32;
        s -= 32;
        dw = (kword_t *)d;
        sw = (const kword_t *)s;
        /* Copy high words first so a forward-shifted destination cannot
         * overwrite source bytes that later words still need. */
        dw[3] = sw[3];
        dw[2] = sw[2];
        dw[1] = sw[1];
        dw[0] = sw[0];
        n -= 32;
    }
    while (n >= 8) {
        d -= 8;
        s -= 8;
        *(kword_t *)d = *(const kword_t *)s;
        n -= 8;
    }
    while (n--)
        *--d = *--s;
    return dst;
}

int memcmp(const void *a, const void *b, usize n)
{
    const u8 *pa = a;
    const u8 *pb = b;

    while (n >= 8) {
        kword_t wa = *(const kword_t *)pa;
        kword_t wb = *(const kword_t *)pb;

        if (wa != wb) {
            for (int i = 0; i < 8; i++) {
                if (pa[i] != pb[i])
                    return (int)pa[i] - (int)pb[i];
            }
        }
        pa += 8;
        pb += 8;
        n -= 8;
    }
    while (n--) {
        if (*pa != *pb)
            return (int)*pa - (int)*pb;
        pa++;
        pb++;
    }
    return 0;
}

void *memchr(const void *s, int c, usize n)
{
    const u8 *p = s;
    u8 target = (u8)c;
    kword_t mask = (kword_t)target * 0x0101010101010101ull;

    while (n && ((kword_t)p & 7)) {
        if (*p == target)
            return (void *)p;
        p++;
        n--;
    }
    while (n >= 8) {
        kword_t v = *(const kword_t *)p;
        kword_t x = v ^ mask;

        if (K_HASZERO(x)) {
            for (int i = 0; i < 8; i++) {
                if (p[i] == target)
                    return (void *)(p + i);
            }
        }
        p += 8;
        n -= 8;
    }
    while (n--) {
        if (*p == target)
            return (void *)p;
        p++;
    }
    return NULL;
}

usize strlen(const char *s)
{
    const char *p = s;

    while ((kword_t)p & 7) {
        if (!*p)
            return (usize)(p - s);
        p++;
    }
    for (;;) {
        kword_t v = *(const kword_t *)p;

        if (K_HASZERO(v))
            break;
        p += 8;
    }
    while (*p)
        p++;
    return (usize)(p - s);
}

usize strnlen(const char *s, usize max)
{
    usize n = 0;

    while (n < max && s[n])
        n++;
    return n;
}

int strcmp(const char *a, const char *b)
{
    while (((kword_t)a | (kword_t)b) & 7) {
        if (*a != *b || !*a)
            return (int)(u8)*a - (int)(u8)*b;
        a++;
        b++;
    }
    for (;;) {
        kword_t wa = *(const kword_t *)a;
        kword_t wb = *(const kword_t *)b;

        if (wa != wb) {
            for (int i = 0; i < 8; i++) {
                if (a[i] != b[i] || !a[i])
                    return (int)(u8)a[i] - (int)(u8)b[i];
            }
        }
        if (K_HASZERO(wa))
            return 0;
        a += 8;
        b += 8;
    }
}

int strncmp(const char *a, const char *b, usize n)
{
    while (n && *a && *a == *b) {
        a++;
        b++;
        n--;
    }
    if (n == 0)
        return 0;
    return (int)(u8)*a - (int)(u8)*b;
}

char *strcpy(char *dst, const char *src)
{
    char *d = dst;

    while ((*d++ = *src++) != 0)
        ;
    return dst;
}

char *strncpy(char *dst, const char *src, usize n)
{
    usize i = 0;

    for (; i < n && src[i]; i++)
        dst[i] = src[i];
    for (; i < n; i++)
        dst[i] = 0;
    return dst;
}

char *strcat(char *dst, const char *src)
{
    strcpy(dst + strlen(dst), src);
    return dst;
}

char *strchr(const char *s, int c)
{
    for (;; s++) {
        if (*s == (char)c)
            return (char *)s;
        if (!*s)
            return NULL;
    }
}

char *strrchr(const char *s, int c)
{
    const char *last = NULL;

    for (;; s++) {
        if (*s == (char)c)
            last = s;
        if (!*s)
            break;
    }
    return (char *)last;
}

char *strstr(const char *h, const char *n)
{
    usize nlen = strlen(n);

    if (!nlen)
        return (char *)h;
    for (; *h; h++) {
        if (*h == *n && strncmp(h, n, nlen) == 0)
            return (char *)h;
    }
    return NULL;
}

int atoi(const char *s)
{
    long v = strtol(s, NULL, 10);

    return (int)v;
}

long strtol(const char *s, char **end, int base)
{
    long value = 0;
    bool neg = false;
    const char *p = s;

    while (*p == ' ' || *p == '\t' || *p == '\n')
        p++;
    if (*p == '-') {
        neg = true;
        p++;
    } else if (*p == '+') {
        p++;
    }
    if (base == 0) {
        if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
            base = 16;
            p += 2;
        } else if (p[0] == '0') {
            base = 8;
            p++;
        } else {
            base = 10;
        }
    } else if (base == 16 && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
    }
    while (*p) {
        int d;
        if (*p >= '0' && *p <= '9')
            d = *p - '0';
        else if (*p >= 'a' && *p <= 'z')
            d = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'Z')
            d = *p - 'A' + 10;
        else
            break;
        if (d >= base)
            break;
        value = value * base + d;
        p++;
    }
    if (end)
        *end = (char *)p;
    return neg ? -value : value;
}

usize strlcpy(char *dst, const char *src, usize size)
{
    usize len = strlen(src);

    if (size == 0)
        return len;
    usize n = len < size - 1 ? len : size - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
    return len;
}
