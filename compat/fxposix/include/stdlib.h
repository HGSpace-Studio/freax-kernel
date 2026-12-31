#ifndef FX_POSIX_STDLIB_H
#define FX_POSIX_STDLIB_H
#include "fxlibc.h"

#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif
#ifndef RAND_MAX
#define RAND_MAX 0x7fffffff
#endif
#ifndef MB_CUR_MAX
#define MB_CUR_MAX 4
#endif

long long strtoll(const char *s, char **end, int base);
unsigned long long strtoull(const char *s, char **end, int base);
double strtod(const char *s, char **end);
float strtof(const char *s, char **end);
int mkstemp(char *template_name);
char *mkdtemp(char *template_name);
char *realpath(const char *path, char *resolved);
int posix_memalign(void **memptr, fx_size alignment, fx_size size);
void *aligned_alloc(fx_size alignment, fx_size size);
long random(void);
void srandom(unsigned int seed);
char *getenv(const char *name);

#endif
