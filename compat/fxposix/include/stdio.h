#ifndef FX_POSIX_STDIO_H
#define FX_POSIX_STDIO_H
#include "fxlibc.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef long fpos_t;

#ifndef _IOFBF
#define _IOFBF 0
#endif
#ifndef _IOLBF
#define _IOLBF 1
#endif
#ifndef _IONBF
#define _IONBF 2
#endif
#ifndef SEEK_SET
#define SEEK_SET 0
#endif
#ifndef SEEK_CUR
#define SEEK_CUR 1
#endif
#ifndef SEEK_END
#define SEEK_END 2
#endif

int remove(const char *path);
int setvbuf(FILE *stream, char *buf, int mode, fx_size size);
void setbuf(FILE *stream, char *buf);
int fseeko(FILE *stream, off_t offset, int whence);
off_t ftello(FILE *stream);
int fgetpos(FILE *stream, fpos_t *pos);
int fsetpos(FILE *stream, const fpos_t *pos);
int vsscanf(const char *str, const char *fmt, va_list ap);
int sscanf(const char *str, const char *fmt, ...);
int vasprintf(char **out, const char *fmt, va_list ap);
int asprintf(char **out, const char *fmt, ...);
int vdprintf(int fd, const char *fmt, va_list ap);
int dprintf(int fd, const char *fmt, ...);
ssize_t getdelim(char **lineptr, fx_size *n, int delim, FILE *stream);

#ifdef __cplusplus
}
#endif
#endif
