#ifndef FX_POSIX_MATH_H
#define FX_POSIX_MATH_H

/*
 * Freax fxposix <math.h>
 *
 * C99 math API for native Freax FX ABI programs and source packages.
 * Double-precision implementations come from the MIT-licensed musl math
 * subset under third_party/musl_math (see COPYRIGHT there); sqrt/fabs/
 * exp2/ldexp/frexp/modf and the single-precision *f wrappers are provided
 * by usr/lib/fxposix_math.c.
 */

#ifdef __cplusplus
extern "C" {
#endif

typedef float float_t;
typedef double double_t;

/* Classification constants (C99 7.12). */
#ifndef FP_NAN
#define FP_NAN       0
#endif
#ifndef FP_INFINITE
#define FP_INFINITE  1
#endif
#ifndef FP_ZERO
#define FP_ZERO      2
#endif
#ifndef FP_SUBNORMAL
#define FP_SUBNORMAL 3
#endif
#ifndef FP_NORMAL
#define FP_NORMAL    4
#endif

#if defined(__GNUC__) && !defined(__TINYC__)
#define HUGE_VAL  (__builtin_huge_val())
#define HUGE_VALF (__builtin_huge_valf())
#define HUGE_VALL (__builtin_huge_vall())
#define INFINITY  (__builtin_inff())
#define NAN       (__builtin_nanf(""))
#else
/* TCC has no __builtin_* math constants; IEEE arithmetic yields inf/NaN. */
#define HUGE_VAL  (1.0 / 0.0)
#define HUGE_VALF (1.0f / 0.0f)
#define HUGE_VALL ((long double)HUGE_VAL)
#define INFINITY  (1.0f / 0.0f)
#define NAN       (0.0f / 0.0f)
#endif

#ifndef M_E
#define M_E        2.7182818284590452354
#endif
#ifndef M_LOG2E
#define M_LOG2E    1.4426950408889634074
#endif
#ifndef M_LOG10E
#define M_LOG10E   0.43429448190325182765
#endif
#ifndef M_LN2
#define M_LN2      0.69314718055994530942
#endif
#ifndef M_LN10
#define M_LN10     2.30258509299404568402
#endif
#ifndef M_PI
#define M_PI       3.14159265358979323846
#endif
#ifndef M_PI_2
#define M_PI_2     1.57079632679489661923
#endif
#ifndef M_PI_4
#define M_PI_4     0.78539816339744830962
#endif
#ifndef M_1_PI
#define M_1_PI     0.31830988618379067154
#endif
#ifndef M_2_PI
#define M_2_PI     0.63661977236758134308
#endif
#ifndef M_2_SQRTPI
#define M_2_SQRTPI 1.12837916709551257390
#endif
#ifndef M_SQRT2
#define M_SQRT2    1.41421356237309504880
#endif
#ifndef M_SQRT1_2
#define M_SQRT1_2  0.70710678118654752440
#endif

/* Bit-level classification helpers: portable to TCC and freestanding GCC. */
static inline int __fx_math_isnan(double x)
{
    union { double f; unsigned long long i; } u;
    u.f = x;
    return (u.i << 1) > 0xffe0000000000000ULL;
}

static inline int __fx_math_isinf(double x)
{
    union { double f; unsigned long long i; } u;
    u.f = x;
    return (u.i & 0x7fffffffffffffffULL) == 0x7ff0000000000000ULL;
}

static inline int __fx_math_isfinite(double x)
{
    union { double f; unsigned long long i; } u;
    u.f = x;
    return ((u.i >> 52) & 0x7ff) != 0x7ff;
}

static inline int __fx_math_isnormal(double x)
{
    union { double f; unsigned long long i; } u;
    unsigned long long e;
    u.f = x;
    e = (u.i >> 52) & 0x7ff;
    return e != 0 && e != 0x7ff;
}

static inline int __fx_math_signbit(double x)
{
    union { double f; unsigned long long i; } u;
    u.f = x;
    return (int)(u.i >> 63);
}

static inline int __fx_math_fpclassify(double x)
{
    union { double f; unsigned long long i; } u;
    unsigned long long e, m;
    u.f = x;
    e = (u.i >> 52) & 0x7ff;
    m = u.i & 0xfffffffffffffULL;
    if (e == 0)
        return m ? FP_SUBNORMAL : FP_ZERO;
    if (e == 0x7ff)
        return m ? FP_NAN : FP_INFINITE;
    return FP_NORMAL;
}

#define fpclassify(x) __fx_math_fpclassify((double)(x))
#define isfinite(x)   __fx_math_isfinite((double)(x))
#define isinf(x)      __fx_math_isinf((double)(x))
#define isnan(x)      __fx_math_isnan((double)(x))
#define isnormal(x)   __fx_math_isnormal((double)(x))
#define signbit(x)    __fx_math_signbit((double)(x))

/* Double-precision math functions. */
double fabs(double x);
double sqrt(double x);
double sin(double x);
double cos(double x);
double tan(double x);
double asin(double x);
double acos(double x);
double atan(double x);
double atan2(double y, double x);
double sinh(double x);
double cosh(double x);
double tanh(double x);
double asinh(double x);
double acosh(double x);
double atanh(double x);
double exp(double x);
double exp2(double x);
double expm1(double x);
double log(double x);
double log2(double x);
double log10(double x);
double log1p(double x);
double pow(double x, double y);
double cbrt(double x);
double hypot(double x, double y);
double floor(double x);
double ceil(double x);
double trunc(double x);
double round(double x);
double fmod(double x, double y);
double ldexp(double x, int exp);
double scalbn(double x, int n);
double frexp(double x, int *exp);
double modf(double x, double *iptr);
double copysign(double x, double y);

/* Single-precision wrappers. */
float fabsf(float x);
float sqrtf(float x);
float sinf(float x);
float cosf(float x);
float tanf(float x);
float asinf(float x);
float acosf(float x);
float atanf(float x);
float atan2f(float y, float x);
float sinhf(float x);
float coshf(float x);
float tanhf(float x);
float asinhf(float x);
float acoshf(float x);
float atanhf(float x);
float expf(float x);
float exp2f(float x);
float expm1f(float x);
float logf(float x);
float log2f(float x);
float log10f(float x);
float log1pf(float x);
float powf(float x, float y);
float cbrtf(float x);
float hypotf(float x, float y);
float floorf(float x);
float ceilf(float x);
float truncf(float x);
float roundf(float x);
float fmodf(float x, float y);
float ldexpf(float x, int exp);
float scalbnf(float x, int n);
float frexpf(float x, int *exp);
float modff(float x, float *iptr);
float copysignf(float x, float y);

#ifdef __cplusplus
}
#endif

#endif
