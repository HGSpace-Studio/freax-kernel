#ifndef FX_POSIX_NETINET_IN_H
#define FX_POSIX_NETINET_IN_H
#include "fxlibc.h"
#include <sys/socket.h>

typedef unsigned short in_port_t;
typedef unsigned int in_addr_t;

struct in_addr {
    in_addr_t s_addr;
};

struct sockaddr_in {
    sa_family_t sin_family;
    in_port_t sin_port;
    struct in_addr sin_addr;
    unsigned char sin_zero[8];
};

#ifndef IPPROTO_TCP
#define IPPROTO_IP 0
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
#endif
#ifndef INADDR_ANY
#define INADDR_ANY 0u
#define INADDR_LOOPBACK 0x7f000001u
#define INADDR_BROADCAST 0xffffffffu
#define INADDR_NONE 0xffffffffu
#define INET_ADDRSTRLEN 16
#endif

static inline unsigned short htons(unsigned short v)
{
    return (unsigned short)((v << 8) | (v >> 8));
}
static inline unsigned short ntohs(unsigned short v)
{
    return htons(v);
}
static inline unsigned int htonl(unsigned int v)
{
    return ((v & 0xffu) << 24) | ((v & 0xff00u) << 8) |
           ((v >> 8) & 0xff00u) | (v >> 24);
}
static inline unsigned int ntohl(unsigned int v)
{
    return htonl(v);
}

int inet_pton(int af, const char *src, void *dst);
const char *inet_ntop(int af, const void *src, char *dst, socklen_t size);
int inet_aton(const char *cp, struct in_addr *inp);
char *inet_ntoa(struct in_addr in);

struct hostent {
    char *h_name;
    char **h_aliases;
    int h_addrtype;
    int h_length;
    char **h_addr_list;
};
struct hostent *gethostbyname(const char *name);

#endif
