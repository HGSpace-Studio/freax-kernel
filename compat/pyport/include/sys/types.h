#ifndef FREAX_SYS_TYPES_H
#define FREAX_SYS_TYPES_H
typedef unsigned long dev_t; typedef unsigned long ino_t;
typedef long off_t; typedef int pid_t; typedef unsigned int uid_t;
typedef unsigned int gid_t; typedef unsigned int mode_t;
typedef long ssize_t; typedef unsigned long size_t; typedef long time_t;
#endif

#define SSIZE_MAX 9223372036854775807L
