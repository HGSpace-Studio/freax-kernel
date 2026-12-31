#ifndef FX_POSIX_SYS_IOCTL_H
#define FX_POSIX_SYS_IOCTL_H
#include "fxlibc.h"

#define TIOCGWINSZ 0x5413
#define TIOCSWINSZ 0x5414

struct winsize {
    unsigned short ws_row;
    unsigned short ws_col;
    unsigned short ws_xpixel;
    unsigned short ws_ypixel;
};

int ioctl(int fd, unsigned long request, void *arg);

#endif
