#ifndef TCC_PORT_MATH_H
#define TCC_PORT_MATH_H
#define HUGE_VAL 1e308
double ldexp(double x, int exp);
double frexp(double x, int *exp);
double fabs(double x);
double floor(double x);
double ceil(double x);
double pow(double x, double y);
double sqrt(double x);
double fmod(double x, double y);
double sin(double x);
double cos(double x);
double tan(double x);
double asin(double x);
double acos(double x);
double atan(double x);
double atan2(double y, double x);
double exp(double x);
double log(double x);
double log2(double x);
double log10(double x);
int isnan(double x);
int isfinite(double x);
double trunc(double x);
double round(double x);
long lrint(double x);
#endif
