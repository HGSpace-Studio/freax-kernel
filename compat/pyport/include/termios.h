#ifndef FREAX_TERMIOS_H
#define FREAX_TERMIOS_H
typedef unsigned int tcflag_t;
typedef unsigned char cc_t;
typedef unsigned int speed_t;
#define NCCS 32
struct termios { tcflag_t c_iflag, c_oflag, c_cflag, c_lflag; cc_t c_line; cc_t c_cc[NCCS]; speed_t c_ispeed, c_ospeed; };
#define TCSANOW 0
#define TCSADRAIN 1
#define TCSAFLUSH 2
#define ECHO 8
#define ICANON 2
#define ISIG 1
int tcgetattr(int fd, struct termios *t);
int tcsetattr(int fd, int a, const struct termios *t);
#endif
