#ifndef FREAX_GRP_H
#define FREAX_GRP_H
struct group { char *gr_name; char *gr_passwd; unsigned int gr_gid; char **gr_mem; };
struct group *getgrgid(unsigned int gid);
struct group *getgrnam(const char *name);
#endif
