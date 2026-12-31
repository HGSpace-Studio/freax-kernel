#ifndef TCC_PORT_STDIO_H
#define TCC_PORT_STDIO_H
#include "fxlibc.h"
int remove(const char *path);
FILE *fdopen(int fd, const char *mode);
FILE *tmpfile(void);
FILE *freopen(const char *path, const char *mode, FILE *stream);
#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2
int setvbuf(FILE *stream, char *buf, int mode, fx_size size);
void setbuf(FILE *stream, char *buf);
int fgetpos(FILE *stream, long *pos);
int fsetpos(FILE *stream, const long *pos);
int sscanf(const char *s, const char *fmt, ...);
#endif
