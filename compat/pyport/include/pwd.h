#ifndef FREAX_PWD_H
#define FREAX_PWD_H
#include <stddef.h>
struct passwd { char *pw_name; char *pw_passwd; unsigned int pw_uid; unsigned int pw_gid; char *pw_gecos; char *pw_dir; char *pw_shell; };
struct passwd *getpwuid(unsigned int uid);
struct passwd *getpwnam(const char *name);
#endif
