#ifndef FX_POSIX_SYS_UIO_H
#define FX_POSIX_SYS_UIO_H
#include "fxlibc.h"

struct iovec {
    void *iov_base;
    fx_size iov_len;
};

ssize_t readv(int fd, const struct iovec *iov, int iovcnt);
ssize_t writev(int fd, const struct iovec *iov, int iovcnt);
ssize_t preadv(int fd, const struct iovec *iov, int iovcnt, off_t offset);
ssize_t pwritev(int fd, const struct iovec *iov, int iovcnt, off_t offset);

#endif
