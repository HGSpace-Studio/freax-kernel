#ifndef TCC_PORT_UNISTD_H
#define TCC_PORT_UNISTD_H
#include "fxlibc.h"
off_t lseek(int fd, off_t offset, int whence);
int isatty(int fd);
int ftruncate(int fd, off_t length);
int execvp(const char *file, char *const argv[]);
int getopt(int argc, char *const argv[], const char *optstring);
extern char *optarg;
extern int optind;
extern int opterr;
extern int optopt;
#endif
