#ifndef FREAX_SECURITY_H
#define FREAX_SECURITY_H

#include <freax/types.h>

struct task;

enum security_inode_op {
    SECURITY_CREATE,
    SECURITY_MKDIR,
    SECURITY_UNLINK,
    SECURITY_CHMOD,
    SECURITY_CHOWN,
};

int security_inode_change(const char *path, enum security_inode_op op);
int security_file_open(const char *path, int flags);
bool security_file_protected(const char *path);
int security_file_write(bool protected_file);
int security_task_signal(const struct task *target);
int security_socket_bind(u32 port);

#endif
