#include <freax/security.h>
#include <freax/sched.h>
#include <freax/fs.h>
#include <freax/errno.h>
#include <freax/audit.h>
#include <freax/string.h>

/* Each policy can only deny; a later policy cannot override an earlier denial.
 * DAC and the syscall allowlist remain separate, additional checks.
 */
struct policy_ops {
    int (*inode)(const char *path, enum security_inode_op op);
    int (*file)(const char *path, int flags);
    int (*file_write)(bool protected_file);
    int (*task)(const struct task *target);
    int (*socket)(u32 port);
};

static bool privileged(void)
{
    struct task *t = sched_current();

    return !t || !(t->flags & TF_USER) || t->uid == 0;
}

static bool protected_path(const char *path)
{
    char canon[FS_PATH_MAX];
    usize len = 1;

    if (!path || path[0] != '/')
        return true;
    canon[0] = '/';
    canon[1] = 0;
    while (*path) {
        const char *start;
        usize n = 0;

        while (*path == '/')
            path++;
        if (!*path)
            break;
        start = path;
        while (*path && *path != '/') {
            path++;
            n++;
        }
        if (n == 1 && start[0] == '.')
            continue;
        if (n == 2 && start[0] == '.' && start[1] == '.') {
            while (len > 1 && canon[len - 1] != '/')
                len--;
            if (len > 1)
                len--;
            canon[len] = 0;
            continue;
        }
        if (len + n + (len > 1 ? 1 : 0) >= sizeof(canon))
            return true;
        if (len > 1)
            canon[len++] = '/';
        memcpy(canon + len, start, n);
        len += n;
        canon[len] = 0;
    }
    static const char *const roots[] = { "/bin", "/etc", "/lib", "/proc", "/sys" };

    for (u32 i = 0; i < ARRAY_SIZE(roots); i++) {
        usize n = strlen(roots[i]);

        if (!strncmp(canon, roots[i], n) && (canon[n] == '/' || !canon[n]))
            return true;
    }
    return false;
}

bool security_file_protected(const char *path)
{
    return protected_path(path);
}

static int system_inode(const char *path, enum security_inode_op op)
{
    (void)op;
    return !privileged() && protected_path(path) ? -EACCES : 0;
}

static int system_file(const char *path, int flags)
{
    return !privileged() && flags != FS_O_RDONLY && protected_path(path) ?
           -EACCES : 0;
}

static int system_file_write(bool protected_file)
{
    return !privileged() && protected_file ? -EACCES : 0;
}

static int owner_task(const struct task *target)
{
    struct task *t = sched_current();

    return !privileged() && t->uid != target->uid ? -EPERM : 0;
}

static int reserved_port(u32 port)
{
    return !privileged() && port < 1024 ? -EACCES : 0;
}

static const struct policy_ops policies[] = {
    { .inode = system_inode, .file = system_file, .file_write = system_file_write },
    { .task = owner_task, .socket = reserved_port },
};

int security_inode_change(const char *path, enum security_inode_op op)
{
    static const char *const names[] = { "create", "mkdir", "unlink", "chmod", "chown" };

    if ((u32)op >= ARRAY_SIZE(names))
        return -EINVAL;
    for (u32 i = 0; i < ARRAY_SIZE(policies); i++) {
        int ret = policies[i].inode ? policies[i].inode(path, op) : 0;

        if (ret) {
            audit_log("policy deny inode %s %s errno=%d", names[op], path, -ret);
            return ret;
        }
    }
    return 0;
}

int security_file_open(const char *path, int flags)
{
    for (u32 i = 0; i < ARRAY_SIZE(policies); i++) {
        int ret = policies[i].file ? policies[i].file(path, flags) : 0;

        if (ret) {
            audit_log("policy deny file open %s errno=%d", path, -ret);
            return ret;
        }
    }
    return 0;
}

int security_file_write(bool protected_file)
{
    for (u32 i = 0; i < ARRAY_SIZE(policies); i++) {
        int ret = policies[i].file_write ? policies[i].file_write(protected_file) : 0;

        if (ret) {
            audit_log("policy deny file write protected fd errno=%d", -ret);
            return ret;
        }
    }
    return 0;
}

int security_task_signal(const struct task *target)
{
    for (u32 i = 0; i < ARRAY_SIZE(policies); i++) {
        int ret = policies[i].task ? policies[i].task(target) : 0;

        if (ret) {
            audit_log("policy deny task signal pid=%d errno=%d", target->pid, -ret);
            return ret;
        }
    }
    return 0;
}

int security_socket_bind(u32 port)
{
    for (u32 i = 0; i < ARRAY_SIZE(policies); i++) {
        int ret = policies[i].socket ? policies[i].socket(port) : 0;

        if (ret) {
            audit_log("policy deny socket bind port=%u errno=%d", port, -ret);
            return ret;
        }
    }
    return 0;
}
