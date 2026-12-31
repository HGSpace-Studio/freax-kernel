#ifndef FX_POSIX_DIRENT_H
#define FX_POSIX_DIRENT_H
#include "fxlibc.h"

#ifndef DT_UNKNOWN
#define DT_UNKNOWN 0
#define DT_FIFO 1
#define DT_CHR 2
#define DT_BLK 6
#define DT_DIR 4
#define DT_LNK 10
#define DT_SOCK 12
#define DT_REG 8
#endif

DIR *opendir(const char *name);
struct dirent *readdir(DIR *dir);
int closedir(DIR *dir);

#endif
