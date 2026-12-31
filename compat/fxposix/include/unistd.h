#ifndef FX_POSIX_UNISTD_H
#define FX_POSIX_UNISTD_H
#include "fxlibc.h"
#include <sys/types.h>

int isatty(int fd);
char *ttyname(int fd);
long sysconf(int name);
int getpagesize(void);

int getopt(int argc, char *const argv[], const char *optstring);
extern char *optarg;
extern int optind, opterr, optopt;

pid_t getpgid(pid_t pid);
int setpgid(pid_t pid, pid_t pgid);
pid_t getpgrp(void);
pid_t getsid(pid_t pid);
pid_t setsid(void);
int geteuid(void);
int getegid(void);

int truncate(const char *path, off_t length);
ssize_t pread(int fd, void *buf, fx_size count, off_t offset);
ssize_t pwrite(int fd, const void *buf, fx_size count, off_t offset);
int pipe2(int fds[2], int flags);
int dup3(int oldfd, int newfd, int flags);
int close_range(unsigned int first, unsigned int last, int flags);
ssize_t getrandom(void *buf, fx_size buflen, unsigned int flags);
int linkat(int olddirfd, const char *oldpath, int newdirfd,
           const char *newpath, int flags);
int symlinkat(const char *target, int newdirfd, const char *linkpath);
ssize_t readlinkat(int dirfd, const char *path, char *buf, fx_size bufsiz);
int unlinkat(int dirfd, const char *path, int flags);
int mkdirat(int dirfd, const char *path, mode_t mode);
int fstatat(int dirfd, const char *path, struct stat *st, int flags);
int renameat(int olddirfd, const char *oldpath, int newdirfd,
             const char *newpath);
int faccessat(int dirfd, const char *path, int mode, int flags);
int fchmodat(int dirfd, const char *path, mode_t mode, int flags);
int fchownat(int dirfd, const char *path, uid_t owner, gid_t group, int flags);
int fchmod(int fd, mode_t mode);
int fchown(int fd, uid_t owner, gid_t group);
int fchdir(int fd);
int chown(const char *path, uid_t owner, gid_t group);

int execvp(const char *file, char *const argv[]);
int execvpe(const char *file, char *const argv[], char *const envp[]);
int execlp(const char *file, const char *arg, ...);
unsigned int alarm(unsigned int seconds);
int pause(void);
int sigsuspend(const sigset_t *mask);

#define _SC_PAGESIZE 30
#define _SC_PAGE_SIZE _SC_PAGESIZE
#define _SC_CLK_TCK 2
#define _SC_OPEN_MAX 4
#define _SC_ARG_MAX 0
#define _SC_NPROCESSORS_ONLN 84
#define _SC_PHYS_PAGES 85

#endif
