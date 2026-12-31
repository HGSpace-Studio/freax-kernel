#ifndef FREAX_MATH_H
#define FREAX_MATH_H
#define HUGE_VAL (__builtin_huge_val())
double acosh(double); double asinh(double); double atanh(double);
double erf(double); double erfc(double); double expm1(double);
double log1p(double); double log2(double); double ldexp(double,int);
double frexp(double,int*); double fabs(double); double floor(double);
double ceil(double); double pow(double,double); double sqrt(double);
double sin(double); double cos(double); double tan(double);
double exp(double); double log(double); double log10(double);
double fmod(double,double); double modf(double,double*);
double lgamma(double); double tgamma(double); double copysign(double,double);
double nextafter(double,double); double fmax(double,double); double fmin(double,double);
double trunc(double); double round(double); double hypot(double,double);
#endif

#define NAN (__builtin_nan(""))
#define INFINITY (__builtin_inf())

#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x) __builtin_signbit(x)

double atan2(double,double); double atan(double); double asin(double); double acos(double); double sinh(double); double cosh(double); double tanh(double); double cbrt(double); double exp2(double); double logb(double); double scalbn(double,int); double nan(const char*);
