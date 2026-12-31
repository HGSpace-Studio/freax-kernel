#ifndef FREAX_ERRNO_H
#define FREAX_ERRNO_H

#define EPERM        1
#define ENOENT       2
#define ESRCH        3
#define EINTR        4
#define EIO          5
#define ENXIO        6
#define E2BIG        7
#define ENOEXEC      8
#define EBADF        9
#define ECHILD      10
#define EAGAIN      11
#define ENAMETOOLONG 36
#define ENOMEM      12
#define EACCES      13
#define EFAULT      14
#define ENOTBLK     15
#define EBUSY       16
#define EEXIST      17
#define EXDEV       18
#define ENODEV      19
#define ENOTDIR     20
#define EISDIR      21
#define EINVAL      22
#define ENFILE      23
#define EMFILE      24
#define ENOTTY      25
#define ETXTBSY     26
#define EFBIG       27
#define ENOSPC      28
#define ESPIPE      29
#define EROFS       30
#define EMLINK      31
#define EPIPE       32
#define ERANGE      34
#define ENOSYS      38
#define ELOOP       40
#define EPROTO      71
#define EILSEQ      84
#define EOPNOTSUPP  95
#define ETIMEDOUT  110
#define EADDRINUSE  98
#define ECONNREFUSED 111
#define EHOSTUNREACH 113
#define EALREADY    114
#define EINPROGRESS 115
#define EMSGSIZE    90
#define EISCONN    106
#define ENOTCONN   107
#define ECONNABORTED 103
#define ENETDOWN   100
#define ENOBUFS    105
#define EOVERFLOW  75
#define ENOTSUP     95
#define ENOPROTOOPT 92

#define MAX_ERRNO 4095

#define IS_ERR_VALUE(x) ((u64)(x) >= (u64)-MAX_ERRNO)

#define EUCLEAN     117
#endif

#ifndef ENOTEMPTY
#define ENOTEMPTY 39
#define EUCLEAN     117
#endif
