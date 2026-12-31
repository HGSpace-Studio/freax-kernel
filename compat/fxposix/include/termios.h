#ifndef FX_POSIX_TERMIOS_H
#define FX_POSIX_TERMIOS_H
#include "fxlibc.h"

typedef unsigned int tcflag_t;
typedef unsigned char cc_t;
typedef unsigned int speed_t;

#define NCCS 32
struct termios {
    tcflag_t c_iflag;
    tcflag_t c_oflag;
    tcflag_t c_cflag;
    tcflag_t c_lflag;
    cc_t c_line;
    cc_t c_cc[NCCS];
    speed_t c_ispeed;
    speed_t c_ospeed;
};

#ifndef TCSANOW
#define TCSANOW 0
#define TCSADRAIN 1
#define TCSAFLUSH 2
#endif
#ifndef ECHO
#define ECHO 0000010
#define ICANON 0000002
#define ISIG 0000001
#define IEXTEN 0100000
#define IXON 0002000
#define ICRNL 0000400
#define OPOST 0000001
#define VMIN 6
#define VTIME 5
#endif

int tcgetattr(int fd, struct termios *t);
int tcsetattr(int fd, int actions, const struct termios *t);
void cfmakeraw(struct termios *t);

#endif
