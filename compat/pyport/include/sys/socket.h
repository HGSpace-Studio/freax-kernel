#ifndef FREAX_SYS_SOCKET_H
#define FREAX_SYS_SOCKET_H
#include <stddef.h>
typedef unsigned int socklen_t;
typedef unsigned short sa_family_t;
struct sockaddr { sa_family_t sa_family; char sa_data[14]; };
struct sockaddr_storage { sa_family_t ss_family; char __pad[126]; };
#define AF_UNSPEC 0
#define AF_UNIX 1
#define AF_INET 2
#define AF_INET6 10
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOL_SOCKET 1
#define SO_REUSEADDR 2
int socket(int d, int t, int p);
int bind(int fd, const struct sockaddr *a, socklen_t l);
int connect(int fd, const struct sockaddr *a, socklen_t l);
int listen(int fd, int n);
int accept(int fd, struct sockaddr *a, socklen_t *l);
int getsockname(int fd, struct sockaddr *a, socklen_t *l);
int setsockopt(int fd, int l, int n, const void *v, socklen_t ol);
int shutdown(int fd, int how);
#endif
