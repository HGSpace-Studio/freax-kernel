#ifndef FX_POSIX_STRING_H
#define FX_POSIX_STRING_H
#include "fxlibc.h"

char *stpcpy(char *dst, const char *src);
fx_size strlcpy(char *dst, const char *src, fx_size size);
fx_size strlcat(char *dst, const char *src, fx_size size);
void *mempcpy(void *dst, const void *src, fx_size n);
int bcmp(const void *a, const void *b, fx_size n);
void explicit_bzero(void *p, fx_size n);
char *strerror_r(int err, char *buf, fx_size buflen);
char *strsignal(int sig);

#endif
