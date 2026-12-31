#ifndef FREAX_IPC_H
#define FREAX_IPC_H

#include <freax/types.h>

#define FX_IPC_UNIX     1
#define FX_IPC_EVENTFD  2
#define FX_IPC_TIMERFD  3
#define FX_IPC_SIGNALFD 4
#define FX_IPC_EPOLL    5

struct ipc_hdr {
    u32 type;
    u32 refs;
    bool used;
};

/* Linux epoll objects are stored as IPC fds so close/dup share lifetime. */
void lx_epoll_ipc_release(void *obj);
int lx_epoll_ipc_poll(void *obj);
void lx_epoll_forget_fd(long fd, void *ident);

struct fx_sem;

void ipc_put(void *obj);
void ipc_get(void *obj);
int ipc_read(void *obj, u32 type, void *buf, usize len, int status);
int ipc_write(void *obj, u32 type, const void *buf, usize len, int status);
int ipc_poll(void *obj, u32 type);

long sys_unix_socket(int type);
long sys_unix_socketpair(int type, int *ufds);
long sys_unix_bind(int fd, const char *path);
long sys_unix_connect(int fd, const char *path);
long sys_unix_listen(int fd, int backlog);
long sys_unix_accept(int fd);
long sys_unix_send(int fd, const void *ubuf, usize len);
long sys_unix_recv(int fd, void *ubuf, usize len);
struct freax_fd;
long sys_unix_send_msg(int fd, const void *kbuf, usize len,
                       struct freax_fd **fds, int nfds);
long sys_unix_recv_msg(int fd, void *kbuf, usize maxlen,
                       struct freax_fd ***out_fds, int *out_nfds,
                       s32 *spid, u32 *suid, u32 *sgid, int *passcred);
long sys_unix_set_passcred(int fd, int on);
int sys_unix_get_passcred(int fd);
int sys_unix_debug_desc(void *obj, char *buf, usize cap);
long sys_unix_unlink(const char *path);
long sys_eventfd(int initval, int flags);
long sys_timerfd_create(int clockid, int flags);
long sys_timerfd_settime(int fd, u64 initial_ns, u64 interval_ns);
long sys_timerfd_gettime(int fd, u64 *remaining_ns, u64 *interval_ns);
long sys_timerfd_settime_abs(int fd, int flags, u64 value_ns, u64 interval_ns);
long sys_timerfd_gettime_ns(int fd, u64 *remaining_ns, u64 *interval_ns);
long sys_signalfd(int mask, int flags);
long sys_shm_open(const char *name, int flags);
long sys_ftruncate(int fd, u64 size);
long sys_shm_unlink(const char *name);
long sys_shm_attach(const char *name, u64 size, u32 prot);
void fx_shm_gc(void);
long sys_sem_open(const char *name, int initial);
long sys_sem_wait(int sem);
long sys_sem_trywait(int sem);
long sys_sem_post(int sem);
long sys_sem_unlink(const char *name);

#endif
