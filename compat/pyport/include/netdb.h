#ifndef FREAX_NETDB_H
#define FREAX_NETDB_H
#include <stddef.h>
struct addrinfo { int ai_flags; int ai_family; int ai_socktype; int ai_protocol; size_t ai_addrlen; struct sockaddr *ai_addr; char *ai_canonname; struct addrinfo *ai_next; };
struct hostent { char *h_name; char **h_aliases; int h_addrtype; int h_length; char **h_addr_list; };
struct servent { char *s_name; char **s_aliases; int s_port; char *s_proto; };
#define AI_PASSIVE 1
#define AI_CANONNAME 2
#define NI_MAXHOST 1025
#define NI_MAXSERV 32
int getaddrinfo(const char *n, const char *s, const struct addrinfo *h, struct addrinfo **r);
void freeaddrinfo(struct addrinfo *r);
const char *gai_strerror(int e);
int getnameinfo(const struct sockaddr *a, unsigned int l, char *h, unsigned int hl, char *s, unsigned int sl, int f);
struct hostent *gethostbyname(const char *n);
#endif
