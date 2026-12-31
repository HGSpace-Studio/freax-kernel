#ifndef TCC_PORT_STDLIB_H
#define TCC_PORT_STDLIB_H
#include "fxlibc.h"
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#define RAND_MAX 32767
long long strtoll(const char *s, char **end, int base);
unsigned long long strtoull(const char *s, char **end, int base);
double strtod(const char *s, char **end);
float strtof(const char *s, char **end);
long double strtold(const char *s, char **end);
int mkstemp(char *path);
char *realpath(const char *path, char *resolved);
char *tmpnam(char *buf);
int system(const char *cmd);
#define L_tmpnam 64
#endif
