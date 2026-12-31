#include <freax/types.h>
#include <freax/string.h>

struct fmt_out {
    char *buf;
    usize size;
    usize pos;
};

static void out_char(struct fmt_out *o, char c)
{
    if (o->pos + 1 < o->size)
        o->buf[o->pos] = c;
    o->pos++;
}

static void out_pad(struct fmt_out *o, char c, int count)
{
    while (count-- > 0)
        out_char(o, c);
}

static int utoa(char *tmp, u64 value, unsigned base, bool upper)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;

    if (value == 0) {
        tmp[n++] = '0';
        return n;
    }
    while (value) {
        tmp[n++] = digits[value % base];
        value /= base;
    }
    for (int i = 0; i < n / 2; i++) {
        char t = tmp[i];
        tmp[i] = tmp[n - 1 - i];
        tmp[n - 1 - i] = t;
    }
    return n;
}

static int itoa_signed(char *tmp, s64 value)
{
    u64 mag;
    int n = 0;

    if (value < 0) {
        tmp[n++] = '-';
        mag = (u64)(-(value + 1)) + 1;
    } else {
        mag = (u64)value;
    }
    n += utoa(tmp + n, mag, 10, false);
    return n;
}

int vsnprintf(char *buf, usize size, const char *fmt, __builtin_va_list ap)
{
    struct fmt_out o = { buf, size, 0 };
    char tmp[24];

    while (*fmt) {
        if (*fmt != '%') {
            out_char(&o, *fmt++);
            continue;
        }
        fmt++;
        bool left = false;
        bool zero = false;
        bool plus = false;
        bool space = false;
        bool alt = false;

        for (;;) {
            if (*fmt == '-')
                left = true;
            else if (*fmt == '0')
                zero = true;
            else if (*fmt == '+')
                plus = true;
            else if (*fmt == ' ')
                space = true;
            else if (*fmt == '#')
                alt = true;
            else
                break;
            fmt++;
        }

        int width = 0;
        if (*fmt == '*') {
            width = __builtin_va_arg(ap, int);
            if (width < 0) {
                left = true;
                width = -width;
            }
            fmt++;
        } else {
            while (*fmt >= '0' && *fmt <= '9')
                width = width * 10 + (*fmt++ - '0');
        }

        int prec = -1;
        if (*fmt == '.') {
            fmt++;
            prec = 0;
            if (*fmt == '*') {
                prec = __builtin_va_arg(ap, int);
                fmt++;
            } else {
                while (*fmt >= '0' && *fmt <= '9')
                    prec = prec * 10 + (*fmt++ - '0');
            }
        }

        int lng = 0;
        for (;;) {
            if (*fmt == 'l') {
                lng++;
                fmt++;
            } else if (*fmt == 'z') {
                lng = 2;
                fmt++;
            } else if (*fmt == 'h') {
                lng = -1;
                fmt++;
            } else if (*fmt == 'j' || *fmt == 't') {
                lng = 3;
                fmt++;
            } else {
                break;
            }
        }

        char conv = *fmt;
        if (!conv) {
            out_char(&o, '%');
            break;
        }
        fmt++;

        int len = 0;
        int pad = 0;
        char sign = 0;
        const char *str = tmp;
        int str_prec = -1;

        switch (conv) {
        case 'd':
        case 'i': {
            s64 v;
            if (lng >= 2)
                v = __builtin_va_arg(ap, s64);
            else if (lng == 1)
                v = __builtin_va_arg(ap, long);
            else
                v = __builtin_va_arg(ap, int);
            if (lng == -1)
                v = (s16)(int)v;
            if (v < 0)
                sign = '-';
            else if (plus)
                sign = '+';
            else if (space)
                sign = ' ';
            len = itoa_signed(tmp, v);
            if (sign == '-' || sign == '+') {
                str = tmp + 1;
                len--;
            }
            break;
        }
        case 'u':
        case 'x':
        case 'X':
        case 'o':
        case 'b':
        case 'p': {
            u64 v;
            unsigned base = 10;
            if (conv == 'p') {
                v = (u64)(uintptr_t)__builtin_va_arg(ap, void *);
                base = 16;
                alt = true;
            } else if (lng >= 2) {
                v = __builtin_va_arg(ap, u64);
            } else if (lng == 1) {
                v = __builtin_va_arg(ap, unsigned long);
            } else {
                v = __builtin_va_arg(ap, unsigned int);
            }
            if (lng == -1)
                v = (u16)(unsigned)v;
            if (conv == 'x' || conv == 'p')
                base = 16;
            else if (conv == 'X')
                base = 16;
            else if (conv == 'o')
                base = 8;
            else if (conv == 'b')
                base = 2;
            len = utoa(tmp, v, base, conv == 'X');
            if (prec > len) {
                int zeros = prec - len;
                memmove(tmp + zeros, tmp, len);
                memset(tmp, '0', zeros);
                len = prec;
            }
            if (alt && base == 16) {
                memmove(tmp + 2, tmp, len);
                tmp[0] = '0';
                tmp[1] = conv == 'X' ? 'X' : 'x';
                len += 2;
            }
            break;
        }
        case 'c': {
            tmp[0] = (char)__builtin_va_arg(ap, int);
            len = 1;
            break;
        }
        case 's': {
            str = __builtin_va_arg(ap, const char *);
            if (!str)
                str = "(null)";
            len = (int)strnlen(str, prec < 0 ? 4096 : (usize)prec);
            str_prec = prec;
            (void)str_prec;
            break;
        }
        case '%': {
            tmp[0] = '%';
            len = 1;
            break;
        }
        default: {
            tmp[0] = '%';
            tmp[1] = conv;
            len = 2;
            break;
        }
        }

        if (sign)
            len++;
        pad = width - len;
        if (pad < 0)
            pad = 0;
        if (!left) {
            if (zero && conv != 's')
                out_pad(&o, '0', pad);
            else
                out_pad(&o, ' ', pad);
        }
        if (sign)
            out_char(&o, sign);
        for (int i = 0; i < len - (sign ? 1 : 0); i++)
            out_char(&o, str[i]);
        if (left)
            out_pad(&o, ' ', pad);
    }

    if (o.size > 0) {
        usize end = o.pos < o.size ? o.pos : o.size - 1;
        o.buf[end] = 0;
    }
    return (int)o.pos;
}

int snprintf(char *buf, usize size, const char *fmt, ...)
{
    __builtin_va_list ap;
    int ret;

    __builtin_va_start(ap, fmt);
    ret = vsnprintf(buf, size, fmt, ap);
    __builtin_va_end(ap);
    return ret;
}

int vsprintf(char *buf, const char *fmt, __builtin_va_list ap)
{
    return vsnprintf(buf, (usize)-1, fmt, ap);
}

int sprintf(char *buf, const char *fmt, ...)
{
    __builtin_va_list ap;
    int ret;

    __builtin_va_start(ap, fmt);
    ret = vsnprintf(buf, (usize)-1, fmt, ap);
    __builtin_va_end(ap);
    return ret;
}
