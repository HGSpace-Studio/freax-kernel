#ifndef FREAX_NET_H
#define FREAX_NET_H

#include <freax/types.h>
#include <freax/netdev.h>

#define ETH_TYPE_IPV4 0x0800
#define ETH_TYPE_IPV6 0x86dd
#define ETH_TYPE_ARP  0x0806

#define IP_PROTO_ICMP 1
#define IP_PROTO_TCP  6
#define IP_PROTO_UDP  17

#define IP_ADDR(a, b, c, d) \
    (((u32)(a) << 24) | ((u32)(b) << 16) | ((u32)(c) << 8) | (u32)(d))

#define IP_ANY 0u

struct eth_hdr {
    u8 dst[6];
    u8 src[6];
    u16 type;
} __attribute__((packed));

struct arp_pkt {
    u16 htype;
    u16 ptype;
    u8 hlen;
    u8 plen;
    u16 op;
    u8 sha[6];
    u32 spa;
    u8 tha[6];
    u32 tpa;
} __attribute__((packed));

struct ipv4_hdr {
    u8 version_ihl;
    u8 tos;
    u16 total_len;
    u16 id;
    u16 frag_off;
    u8 ttl;
    u8 proto;
    u16 checksum;
    u32 src;
    u32 dst;
} __attribute__((packed));

struct icmp_hdr {
    u8 type;
    u8 code;
    u16 checksum;
    u16 id;
    u16 seq;
} __attribute__((packed));

struct udp_hdr {
    u16 sport;
    u16 dport;
    u16 len;
    u16 checksum;
} __attribute__((packed));

struct tcp_hdr {
    u16 sport;
    u16 dport;
    u32 seq;
    u32 ack;
    u8 off_flags;
    u8 flags;
    u16 window;
    u16 checksum;
    u16 urg;
} __attribute__((packed));

#define TCP_F_FIN 0x01
#define TCP_F_SYN 0x02
#define TCP_F_RST 0x04
#define TCP_F_PSH 0x08
#define TCP_F_ACK 0x10
#define TCP_F_URG 0x20

static inline u16 net_htons(u16 v)
{
    return (u16)((v >> 8) | (v << 8));
}

static inline u32 net_htonl(u32 v)
{
    return ((v & 0xFFu) << 24) | ((v & 0xFF00u) << 8) |
           ((v >> 8) & 0xFF00u) | ((v >> 24) & 0xFFu);
}

#define net_ntohs net_htons
#define net_ntohl net_htonl

u16 net_checksum(const void *data, usize len);
u16 net_checksum_pseudo(u32 src, u32 dst, u8 proto, const void *data, usize len);

void eth_input(struct netdev *dev, const void *frame, usize len);
int eth_send(struct netdev *dev, const u8 *dst, u16 type, const void *payload,
             usize len);
int eth_broadcast(struct netdev *dev, u16 type, const void *payload, usize len);

void arp_input(struct netdev *dev, const void *frame, usize len);
int arp_lookup(struct netdev *dev, u32 ip, u8 *mac);
int arp_request(struct netdev *dev, u32 ip);
void arp_show(void);
u32 arp_count(void);

void ipv4_input(struct netdev *dev, const void *frame, usize len);
int ipv4_send(struct netdev *dev, u32 dst, u8 proto, const void *payload,
              usize len);
void ipv4_configure(u32 ip, u32 mask, u32 gw);
u32 ipv4_local_ip(void);
u32 ipv4_netmask(void);
u32 ipv4_gateway(void);

void icmp_input(struct netdev *dev, u32 src, const void *data, usize len);
int icmp_ping(u32 dst, u16 seq);

void udp_input(struct netdev *dev, u32 src, u32 dst, const void *data,
               usize len);
int udp_bind(u16 port);
void udp_unbind(u16 port);
int udp_recv(u16 port, void *buf, usize cap, u32 *src_ip, u16 *src_port,
             u64 timeout_ms);
int udp_send(struct netdev *dev, u32 dst, u16 sport, u16 dport,
             const void *data, usize len);

void tcp_input(struct netdev *dev, u32 src, const void *data, usize len);
int tcp_connect(u32 dst, u16 dport);
int tcp_accept(int conn, u64 timeout_ms);
int tcp_close(int conn);
void tcp_peer(int conn, u32 *ip, u16 *port);
int tcp_listen(u16 port);
int tcp_send(int conn, const void *data, usize len);
int tcp_recv(int conn, void *buf, usize cap);
int tcp_recv_mode(int conn, void *buf, usize cap, bool blocking);

struct freax_sockaddr;
struct freax_netinfo;

long sys_socket(int type);
long sys_bind(long handle, u32 port);
long sys_connect(long handle, const struct freax_sockaddr *user);
long sys_getsockname(long handle, struct freax_sockaddr *user);
long sys_socket_shutdown(long handle, int how);
u32 fx_handle_ready(long handle);
long sys_setsockopt(long handle, int level, int optname, const void *uval, int len);
long sys_getsockopt(long handle, int level, int optname, void *uval, int *ulen);
long sys_getpeername(long handle, struct freax_sockaddr *user);
long sys_listen(long handle, int backlog);
long sys_accept(long handle);
long sys_send(long handle, const void *ubuf, usize len);
long sys_sendto(long handle, const void *ubuf, usize len,
                const struct freax_sockaddr *user);
long sys_recv(long handle, void *ubuf, usize cap);
long sys_recvfrom(long handle, void *ubuf, usize cap,
                  struct freax_sockaddr *user);
long sys_netinfo(struct freax_netinfo *user);
long sys_filter(long handle, const void *uprog, u32 count);
long sys_ping(u32 dst);
int sys_socket_close(long handle);
bool sys_socket_handle(long handle);
long sys_socket_fcntl(long handle, int cmd, long arg);
void sys_socket_release_pid(pid_t pid);

void net_socket_init(void);
int net_ping_test(u32 dst);

struct net_dhcp_lease {
    u32 ip;
    u32 mask;
    u32 gateway;
    u32 dns;
    u32 server;
    u32 lease_secs;
};

int net_dhcp_run(struct net_dhcp_lease *lease, u64 timeout_ms);
bool net_dhcp_have_lease(void);
void net_dhcp_get_lease(struct net_dhcp_lease *out);
void net_dhcp_clear(void);
u32 net_dns_server(void);
void net_dns_set_server(u32 server);
void ipv6_input(struct netdev *dev, const void *frame, usize len,
                const u8 *src_mac);
void ipv6_init(void);
int net_dns_resolve(const char *name, u32 server, u16 port, u64 timeout_ms,
                    u32 *out_ip);
int net_http_get(const char *host, u16 port, const char *path, char *out,
                 usize cap, usize *out_len, usize *header_len, int *status,
                 u64 timeout_ms);

extern volatile bool net_loopback_active;

#define FX_EPOLLIN  0x001u
#define FX_EPOLLOUT 0x004u
#define FX_EPOLLERR 0x008u
#define FX_EPOLLHUP 0x010u

struct fx_epoll_event {
    u32 events;
    u32 pad;
    u64 data;
};

int fx_epoll_create(int flags);
int fx_epoll_close(int ep);
int fx_epoll_ctl(int ep, int op, long handle, u32 events);
int fx_epoll_wait(int ep, struct fx_epoll_event *events, int maxevents,
                  int timeout_ms);
bool fx_epoll_handle(int ep);
void fx_epoll_release_pid(pid_t pid);
int sys_socket_ready(long handle, u32 *revents);
int tcp_poll_ready(int conn);
int tcp_connect_start(u32 dst, u16 dport);
int tcp_connect_status(int conn, int *err_out);
u16 tcp_local_port(int conn);
void tcp_timer_tick(void);
int udp_pending(u16 port);

#endif
