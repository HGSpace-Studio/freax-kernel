#include "lib/fxlibc.h"
int posix_memalign(void **memptr, unsigned long alignment, unsigned long size);
void *aligned_alloc(unsigned long alignment, unsigned long size);
double strtod(const char *s, char **end);
long labs(long v);
int abs(int v);
#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif
