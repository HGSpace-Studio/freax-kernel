#ifndef FREAX_SIGNAL_H
#define FREAX_SIGNAL_H
typedef int sig_atomic_t;
typedef void (*sighandler_t)(int);
#define SIG_DFL ((sighandler_t)0)
#define SIG_IGN ((sighandler_t)1)
#define SIGINT 2
#define SIGTERM 15
#define SIGSEGV 11
#define SIGABRT 6
#define SIGFPE 8
#define SIGILL 4
sighandler_t signal(int, sighandler_t);
int raise(int);
int kill(int, int);
#endif
