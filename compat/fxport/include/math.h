#define HUGE_VAL (__builtin_huge_val())
#define INFINITY (__builtin_inff())
#define NAN (__builtin_nanf(""))
double fabs(double); double floor(double); double ceil(double); double trunc(double);
double sqrt(double); double pow(double,double); double fmod(double,double);
double sin(double); double cos(double); double tan(double); double asin(double);
double acos(double); double atan(double); double atan2(double,double);
double exp(double); double log(double); double log10(double); double log2(double);
double exp2(double); double round(double); double rint(double); double fdim(double,double);
double frexp(double,int*);
double ldexp(double,int); double modf(double,double*); double fmin(double,double);
double fmax(double,double); double copysign(double,double); double scalbn(double,int);
