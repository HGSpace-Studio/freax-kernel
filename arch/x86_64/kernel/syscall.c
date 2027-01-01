#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/sched.h>
#include <freax/vfs.h>
#include <freax/module.h>
#include <freax/net.h>
#include <freax/netfilter.h>
#include <freax/keyboard.h>
#include <freax/usbmouse.h>
#include <freax/tty.h>
#include <freax/wait.h>
#include <freax/panic.h>
#include <freax/audit.h>
#include <freax/security.h>
#include <freax/syscall.h>
#include <freax/user.h>
#include <freax/mm_types.h>
#include <freax/mm.h>
#include <freax/fs.h>
#include <freax/audio.h>
#include <freax/gpu.h>
#include <freax/net.h>
#include <freax/ipc.h>
#include <freax/pidns.h>
#include <freax/time.h>
#include <freax/random.h>
#include <freax/futex.h>
#include <freax/version.h>
#include <asm/percpu.h>
#include <asm/smp.h>

static bool rlimit_as_blocks(struct task *t, u64 add);
static long rlimit_read(struct task *t, int resource, struct freax_rlimit *out);
static long rlimit_write(struct task *t, int resource,
                         const struct freax_rlimit *in);
#include <freax/signal.h>
#include <freax/version.h>
#include <asm/percpu.h>
#include <asm/cpu.h>
#include <asm/gdt.h>
#include <asm/idt.h>
#include <asm/console.h>
#include <asm/serial.h>
#include <asm/percpu.h>

static char sys_hostname[65] = "freax";

/* 契约（单 CPU 入口栈）：syscall_user_rsp 只在 SYSCALL 入口到切栈之间有效，
 * syscall_kstack 在每次返回用户态前由 syscall_prepare_return 重写为当前任务
 * 内核栈顶；二者都是全局槽，因为当前内核只启用一个 CPU 且只跑一个用户任务。
 * 一旦打开多 CPU 或并发用户任务，必须改为 GS 基址上的每 CPU 变量。
 */
static inline void percpu_write(u32 off, u64 value)
{
    __asm__ volatile("movq %0, %%gs:(%1)" : : "r"(value), "r"((u64)off) : "memory");
}

extern void syscall_entry(void);
static pid_t tty_pgrp = 1;
static bool tty_ctty;

#define SYSCALL_RFLAGS_MASK 0x47700ull

_Static_assert(sizeof(struct pt_regs) == 176,
               "syscall entry frame must match struct pt_regs");

void syscall_set_user_context(u64 kstack_top)
{
    if (!kstack_top)
        return;
    if (percpu_ready()) {
        percpu_write(PERCPU_OFF_SYSCALL_KSTACK, kstack_top);
        percpu_write(PERCPU_OFF_SYSCALL_RSP, 0);
    }
    gdt_set_kernel_stack(kstack_top);
}

void syscall_init(void)
{
    u64 efer = read_msr(MSR_EFER);
    u64 star = ((u64)GDT_KERNEL_CODE << 32) | ((u64)GDT_KERNEL_CODE << 48);

    write_msr(MSR_EFER, efer | EFER_SCE);
    write_msr(MSR_STAR, star);
    write_msr(MSR_LSTAR, (u64)(uintptr_t)syscall_entry);
    write_msr(MSR_FMASK, SYSCALL_RFLAGS_MASK);
}

void syscall_prepare_return(void)
{
    struct task *t = sched_current();

    if (t && (t->flags & TF_USER)) {
        int sig;
        struct pt_regs *regs = (struct pt_regs *)t->syscall_regs;

        if (regs)
            signal_deliver(t, regs);
        sig = sched_fatal_signal(t);
        if (sig && !signal_has_handler(t, sig)) {
            syscall_set_user_context(t->kstack_top);
            write_msr(MSR_FS_BASE, t->fs_base);
            sched_exit(128 + sig);
        }
        syscall_set_user_context(t->kstack_top);
        write_msr(MSR_FS_BASE, t->fs_base);
    }
}

static bool user_range_ok(u64 va, usize len)
{
    struct task *t = sched_current();
    bool ok = true;

    if (!t || !t->mm || (len && (va >= USER_TOP || len > USER_TOP - va)))
        return false;
    mm_lock();
    for (u64 page = va & PAGE_MASK; len && page < va + len; page += PAGE_SIZE)
        if (!mm_find_vma(t->mm, page)) {
            ok = false;
            break;
        }
    mm_unlock();
    return ok;
}

static bool user_range_writable(u64 va, usize len)
{
    struct task *t = sched_current();
    bool ok = true;

    if (!t || !t->mm || (len && (va >= USER_TOP || len > USER_TOP - va)))
        return false;
    mm_lock();
    for (u64 page = va & PAGE_MASK; len && page < va + len; page += PAGE_SIZE) {
        const struct vm_area *vma = mm_find_vma(t->mm, page);

        if (!vma || (vma->flags & (VM_USER | VM_WRITE)) !=
                        (VM_USER | VM_WRITE)) {
            ok = false;
            break;
        }
    }
    mm_unlock();
    return ok;
}

/* 契约（用户输出）：write 直接落到 8250 与控制台字形缓冲，不走 printk 环形缓冲，
 * 因此不受 loglevel 影响，也不会因控制台 trylock 竞争丢字节；代价是不进入内核
 * 日志，与内核自身输出按字节交错。 */
static long sys_write(int fd, const void *buf, usize len)
{
    char stackbuf[512];
    char *tmp = stackbuf;
    usize cap = sizeof(stackbuf);
    usize done = 0;
    long result;

    if (len > 0x7ffff000ull)
        return -EINVAL;
    if (len > cap) {
        cap = len > (1u << 20) ? (1u << 20) : len;
        tmp = kmalloc(cap);
        if (!tmp)
            return -ENOMEM;
    }
    while (done < len) {
        usize n = len - done;
        int ret;

        if (n > cap)
            n = cap;
        if (copy_from_user(tmp, (const u8 *)buf + done, n) != 0) {
            result = done ? (long)done : -EFAULT;
            goto out;
        }
        if ((fd == 1 || fd == 2) && !fs_fd_redirected(fd)) {
            serial_write(tmp, n);
            console_write(tmp, n);
        } else if (fd > 0) {
            ret = fs_write(fd, tmp, n);
            if (ret < 0) {
                result = done ? (long)done : ret;
                goto out;
            }
            done += (usize)ret;
            if ((usize)ret < n)
                break;
            continue;
        } else {
            result = done ? (long)done : -EBADF;
            goto out;
        }
        done += n;
    }
    result = (long)done;
out:
    if (tmp != stackbuf)
        kfree(tmp);
    return result;
}

static long sys_read(int fd, void *buf, usize len)
{
    char stackbuf[512];
    char *tmp = stackbuf;
    usize cap = sizeof(stackbuf);
    usize done = 0;
    int ret;

    if (fd == 0 && !fs_fd_redirected(0)) {
        if (len > 0x7ffff000ull)
            return -EINVAL;
        if (!user_range_writable((u64)(uintptr_t)buf, len))
            return -EFAULT;
        if (len == 0)
            return 0;
        for (usize n = 0; n < len; n++) {
            int c;

            for (;;) {
                struct wait_node node;
                u64 irq = irq_save();

                c = keyboard_getchar();
                if (c < 0)
                    c = serial_read_byte();
                if (c >= 0) {
                    irq_restore(irq);
                    break;
                }
                if (!sched_current()) {
                    irq_restore(irq);
                    panic("tty: no current task");
                }
                if (sched_fatal_signal(sched_current())) {
                    irq_restore(irq);
                    return done ? (long)done : -EINTR;
                }
                if (!wait_prepare_block(&console_input_wait, &node)) {
                    irq_restore(irq);
                    continue;
                }
                irq_restore(irq);
                sched_sleep_ms(1);
                wait_cancel(&console_input_wait, &node);
            }
            {
                struct task *t = sched_current();

                if (t && t->tty_raw) {
                    char raw = (char)c;

                    if (copy_to_user((char *)buf, &raw, 1) != 0)
                        return -EFAULT;
                    return 1;
                }
            }
            if (c == '\r')
                c = '\n';
            char value = (char)c;

            if (copy_to_user((char *)buf + n, &value, 1) != 0)
                return n ? (long)n : -EFAULT;
            if (c == '\n')
                return (long)n + 1;
        }
        return (long)len;
    }
    if (fd < 0 || len > 0x7ffff000ull)
        return -EINVAL;
    if (len > cap) {
        cap = len > (1u << 20) ? (1u << 20) : len;
        tmp = kmalloc(cap);
        if (!tmp)
            return -ENOMEM;
    }
    while (done < len) {
        usize n = len - done;

        if (n > cap)
            n = cap;
        ret = fs_read(fd, tmp, n);
        if (ret < 0) {
            if (done)
                ret = (int)done;
            goto out;
        }
        if (ret == 0)
            break;
        if (copy_to_user((u8 *)buf + done, tmp, (usize)ret) != 0) {
            if (!done)
                ret = -EFAULT;
            goto out;
        }
        done += (usize)ret;
        if ((usize)ret < n)
            break;
    }
    ret = (int)done;
out:
    if (tmp != stackbuf)
        kfree(tmp);
    return ret;
}

static int open_flags_kernel(int flags);

static long open_path_flags(const char *path, int flags)
{
    long fd;

    if ((flags & 0x200) && (flags & 3) == 0)
        return -EINVAL;
    fd = fs_open(path, open_flags_kernel(flags));

    if (fd < 0)
        return fd;
    if (flags & 0x200) {
        long ret = sys_ftruncate((int)fd, 0);

        if (ret != 0) {
            fs_close((int)fd);
            return ret;
        }
    }
    if ((flags & 0x400) && fs_fd_set_append((int)fd) != 0) {
        fs_close((int)fd);
        return -EBADF;
    }
    return fd;
}

static long sys_open(const char *path, int flags, int mode)
{
    char kbuf[FS_PATH_MAX];
    usize i;

    (void)mode;
    if (!path)
        return -EINVAL;
    for (i = 0; i < FS_PATH_MAX - 1; i++) {
        char c;

        if (!user_range_ok((u64)(uintptr_t)(path + i), 1))
            return -EFAULT;
        c = path[i];
        kbuf[i] = c;
        if (c == 0)
            break;
    }
    if (i == FS_PATH_MAX - 1)
        return -ENAMETOOLONG;
    kbuf[i] = 0;
    return open_path_flags(kbuf, flags);
}

static int copy_path(const char *upath, char *kbuf, usize cap)
{
    usize i;

    if (!upath)
        return -EINVAL;
    for (i = 0; i < cap - 1; i++) {
        char c;

        if (!user_range_ok((u64)(uintptr_t)(upath + i), 1))
            return -EFAULT;
        c = upath[i];
        kbuf[i] = c;
        if (c == 0)
            return 0;
    }
    return -ENAMETOOLONG;
}

static int open_flags_kernel(int flags)
{
    int acc = flags & 3;
    int kernel_flags;

    if (acc == 0)
        kernel_flags = FS_O_RDONLY;
    else if (acc == 2)
        kernel_flags = FS_O_RDWR;
    else if (acc == 1)
        kernel_flags = FS_O_WRONLY;
    else
        return -EINVAL;

    flags &= ~(int)FX_O_NOFOLLOW;
    if (flags & 0x40)
        kernel_flags |= FS_O_CREAT;
    if (flags & 0x80)
        kernel_flags |= FS_O_EXCL;
    return kernel_flags;
}

static int dirfd_base(struct task *task, int dirfd, char *base, usize cap)
{
    struct freax_fd *fd;
    struct vfs_node *node;

    if (!task)
        return -ESRCH;
    if (dirfd == FX_AT_FDCWD) {
        strlcpy(base, task->cwd, cap);
        return 0;
    }
    if (dirfd < 0 || dirfd >= FS_MAX_FDS)
        return -EBADF;
    fd = &task->fds[dirfd];
    if (!fd->used)
        return -EBADF;
    node = fd->vnode;
    if (!node || node->type != VFS_DIR)
        return -ENOTDIR;
    strlcpy(base, node->path, cap);
    return 0;
}

static long sys_openat(int dirfd, const char *path, int flags, int mode)
{
    char upath[FS_PATH_MAX];
    char base[FS_PATH_MAX];
    char full[FS_PATH_MAX];
    int ret;

    ret = copy_path(path, upath, sizeof(upath));
    if (ret)
        return ret;
    if (upath[0] == '/')
        return open_path_flags(upath, flags);
    ret = dirfd_base(sched_current(), dirfd, base, sizeof(base));
    if (ret)
        return ret;
    (void)mode;
    if (snprintf(full, sizeof(full), "%s/%s", base, upath) <= 0)
        return -ENAMETOOLONG;
    return open_path_flags(full, flags);
}

static long stat_path_kernel(const char *path, struct freax_stat *out)
{
    struct freax_stat st;

    if (fs_stat_ex(path, &st) != 0)
        return -ENOENT;
    if (copy_to_user(out, &st, sizeof(st)) != 0)
        return -EFAULT;
    return 0;
}

static long sys_fstatat(int dirfd, const char *path, struct freax_stat *out,
                        int flags)
{
    char upath[FS_PATH_MAX];
    char base[FS_PATH_MAX];
    char full[FS_PATH_MAX];
    int ret;

    (void)flags;
    if (!out)
        return -EINVAL;
    ret = copy_path(path, upath, sizeof(upath));
    if (ret)
        return ret;
    if (upath[0] == '/')
        return stat_path_kernel(upath, out);
    ret = dirfd_base(sched_current(), dirfd, base, sizeof(base));
    if (ret)
        return ret;
    if (snprintf(full, sizeof(full), "%s/%s", base, upath) <= 0)
        return -ENAMETOOLONG;
    return stat_path_kernel(full, out);
}

static long sys_getdents64(const char *upath, u32 index, void *ubuf, usize len)
{
    char path[FS_PATH_MAX];
    char name[FS_NAME_MAX];
    usize used = 0;
    int ret;

    ret = copy_path(upath, path, sizeof(path));
    if (ret)
        return ret;
    while (used < len) {
        struct freax_dirent64 *dirent;
        u32 vtype = 0;
        usize namelen, reclen;
        u8 tmp[sizeof(struct freax_dirent64) + FS_NAME_MAX];

        ret = fs_readdir(path, index, name, sizeof(name), &vtype);
        if (ret < 0)
            break;
        namelen = strlen(name) + 1;
        reclen = (sizeof(struct freax_dirent64) + namelen + 7) & ~7ull;
        if (used + reclen > len)
            break;
        dirent = (struct freax_dirent64 *)tmp;
        memset(tmp, 0, sizeof(tmp));
        dirent->ino = 0;
        dirent->off = (s64)index + 1;
        dirent->reclen = (u16)reclen;
        dirent->type = vtype == VFS_DIR ? 4 : 8;
        memcpy(dirent->name, name, namelen);
        if (copy_to_user((u8 *)ubuf + used, tmp, reclen) != 0)
            return used ? (long)used : -EFAULT;
        used += reclen;
        index++;
    }
    return (long)used;
}

static long sys_mkdir(const char *path)
{
    char kbuf[FS_PATH_MAX];
    usize i;

    if (!path)
        return -EINVAL;
    for (i = 0; i < FS_PATH_MAX - 1; i++) {
        char c;

        if (!user_range_ok((u64)(uintptr_t)(path + i), 1))
            return -EFAULT;
        c = path[i];
        kbuf[i] = c;
        if (c == 0)
            break;
    }
    if (i == FS_PATH_MAX - 1)
        return -ENAMETOOLONG;
    kbuf[i] = 0;
    return fs_mkdir(kbuf);
}

static long sys_chmod(const char *path, u32 mode)
{
    char kbuf[FS_PATH_MAX];
    usize i;

    if (!path)
        return -EINVAL;
    if (mode & ~0777u)
        return -EINVAL;
    for (i = 0; i < FS_PATH_MAX - 1; i++) {
        char c;

        if (!user_range_ok((u64)(uintptr_t)(path + i), 1))
            return -EFAULT;
        c = path[i];
        kbuf[i] = c;
        if (c == 0)
            break;
    }
    if (i == FS_PATH_MAX - 1)
        return -ENAMETOOLONG;
    kbuf[i] = 0;
    return fs_chmod(kbuf, mode);
}

static long linux_getcwd_call(char *ubuf, usize cap)
{
    char kbuf[FS_PATH_MAX];
    usize len;

    if (!ubuf || cap == 0)
        return -EINVAL;
    if (fs_getcwd(kbuf, sizeof(kbuf)) != 0)
        return -ENOENT;
    len = strlen(kbuf) + 1;
    if (len > cap)
        return -ERANGE;
    if (copy_to_user(ubuf, kbuf, len) != 0)
        return -EFAULT;
    return (long)len;
}

static long sys_chdir(const char *path)
{
    char kbuf[FS_PATH_MAX];
    usize i;

    if (!path)
        return -EINVAL;
    for (i = 0; i < FS_PATH_MAX - 1; i++) {
        char c;

        if (!user_range_ok((u64)(uintptr_t)(path + i), 1))
            return -EFAULT;
        c = path[i];
        kbuf[i] = c;
        if (c == 0)
            break;
    }
    if (i == FS_PATH_MAX - 1)
        return -ENAMETOOLONG;
    kbuf[i] = 0;
    return fs_chdir(kbuf);
}

static long sys_getcwd(char *ubuf, usize cap)
{
    char kbuf[FS_PATH_MAX];

    if (!ubuf || cap == 0)
        return -EINVAL;
    if (cap > sizeof(kbuf))
        cap = sizeof(kbuf);
    if (fs_getcwd(kbuf, cap) != 0)
        return -EINVAL;
    if (copy_to_user(ubuf, kbuf, strlen(kbuf) + 1) != 0)
        return -EFAULT;
    return 0;
}

static long copy_user_string(char *kbuf, const char *path);

static long sys_rename(const char *oldpath, const char *newpath)
{
    char kop[FS_PATH_MAX];
    char knp[FS_PATH_MAX];
    int ret;

    ret = copy_user_string(kop, oldpath);
    if (ret)
        return ret;
    ret = copy_user_string(knp, newpath);
    if (ret)
        return ret;
    return fs_rename(kop, knp);
}

static long sys_renameat(int olddirfd, const char *oldpath, int newdirfd,
                         const char *newpath)
{
    char base[FS_PATH_MAX];
    char full[FS_PATH_MAX];
    char kop[FS_PATH_MAX];
    char knp[FS_PATH_MAX];
    int ret;

    ret = copy_user_string(kop, oldpath);
    if (ret)
        return ret;
    ret = copy_user_string(knp, newpath);
    if (ret)
        return ret;
    if (olddirfd != FX_AT_FDCWD) {
        ret = dirfd_base(sched_current(), olddirfd, base, sizeof(base));
        if (ret)
            return ret;
        snprintf(full, sizeof(full), "%s/%s", base, kop);
        strlcpy(kop, full, sizeof(kop));
    }
    if (newdirfd != FX_AT_FDCWD) {
        ret = dirfd_base(sched_current(), newdirfd, base, sizeof(base));
        if (ret)
            return ret;
        snprintf(full, sizeof(full), "%s/%s", base, knp);
        strlcpy(knp, full, sizeof(knp));
    }
    return fs_rename(kop, knp);
}

static long sys_unlink(const char *path)
{
    char kbuf[FS_PATH_MAX];
    usize i;

    if (!path)
        return -EINVAL;
    for (i = 0; i < FS_PATH_MAX - 1; i++) {
        char c;

        if (!user_range_ok((u64)(uintptr_t)(path + i), 1))
            return -EFAULT;
        c = path[i];
        kbuf[i] = c;
        if (c == 0)
            break;
    }
    if (i == FS_PATH_MAX - 1)
        return -ENAMETOOLONG;
    kbuf[i] = 0;
    return fs_unlink(kbuf);
}

static long sys_readdir(const char *path, u32 index, char *name)
{
    char kbuf[FS_PATH_MAX];
    char kname[FS_NAME_MAX];
    u32 ktype = 0;
    usize i;
    int ret;

    if (!path || !name)
        return -EINVAL;
    for (i = 0; i < FS_PATH_MAX - 1; i++) {
        char c;

        if (!user_range_ok((u64)(uintptr_t)(path + i), 1))
            return -EFAULT;
        c = path[i];
        kbuf[i] = c;
        if (c == 0)
            break;
    }
    if (i == FS_PATH_MAX - 1)
        return -ENAMETOOLONG;
    kbuf[i] = 0;
    ret = fs_readdir(kbuf, index, kname, FS_NAME_MAX, &ktype);
    if (ret < 0)
        return ret;
    if (copy_to_user(name, kname, strlen(kname) + 1) != 0)
        return -EFAULT;
    return (long)ktype;
}

static long sys_close(int fd)
{
    if (sys_socket_handle((long)fd))
        return sys_socket_close((long)fd);
    return fs_close(fd);
}

static long copy_user_string(char *kbuf, const char *path)
{
    usize i;

    if (!path)
        return -EINVAL;
    for (i = 0; i < FS_PATH_MAX - 1; i++) {
        char c;

        if (!user_range_ok((u64)(uintptr_t)(path + i), 1))
            return -EFAULT;
        c = path[i];
        kbuf[i] = c;
        if (c == 0)
            break;
    }
    if (i == FS_PATH_MAX - 1)
        return -ENAMETOOLONG;
    kbuf[i] = 0;
    return 0;
}

static long sys_mount(const char *source, const char *target)
{
    char ksrc[FS_PATH_MAX];
    char kdst[FS_PATH_MAX];
    long ret;

    ret = copy_user_string(ksrc, source);
    if (ret != 0)
        return ret;
    ret = copy_user_string(kdst, target);
    if (ret != 0)
        return ret;
    if (!sched_current() || sched_current()->uid != 0)
        return -EPERM;
    ret = ext2_mount_dev(ksrc, kdst);
    if (ret == 0)
        return 0;
    ret = fat32_mount_dev(ksrc, kdst);
    if (ret == 0)
        return 0;
    ret = iso9660_mount_dev(ksrc, kdst);
    if (ret == 0)
        return 0;
    ret = exfat_mount_dev(ksrc, kdst);
    if (ret == 0)
        return 0;
    return ret;
}

static long sys_umount(const char *target)
{
    char kdst[FS_PATH_MAX];
    long ret;

    ret = copy_user_string(kdst, target);
    if (ret != 0)
        return ret;
    if (!sched_current() || sched_current()->uid != 0)
        return -EPERM;
    ret = ext2_umount(kdst);
    if (ret == 0)
        return 0;
    ret = fat32_umount(kdst);
    if (ret == 0)
        return 0;
    ret = iso9660_umount(kdst);
    if (ret == 0)
        return 0;
    return exfat_umount(kdst);
}

static long sys_chown(const char *path, u32 uid, u32 gid)
{
    char kbuf[FS_PATH_MAX];
    usize i;

    if (!path)
        return -EINVAL;
    for (i = 0; i < FS_PATH_MAX - 1; i++) {
        char c;

        if (!user_range_ok((u64)(uintptr_t)(path + i), 1))
            return -EFAULT;
        c = path[i];
        kbuf[i] = c;
        if (c == 0)
            break;
    }
    if (i == FS_PATH_MAX - 1)
        return -ENAMETOOLONG;
    kbuf[i] = 0;
    return fs_chown(kbuf, uid, gid);
}

static long sys_stat_path(const char *path, struct freax_stat *out)
{
    char kbuf[FS_PATH_MAX];
    usize i;

    if (!path || !out)
        return -EINVAL;
    for (i = 0; i < FS_PATH_MAX - 1; i++) {
        char c;

        if (!user_range_ok((u64)(uintptr_t)(path + i), 1))
            return -EFAULT;
        c = path[i];
        kbuf[i] = c;
        if (c == 0)
            break;
    }
    if (i == FS_PATH_MAX - 1)
        return -ENAMETOOLONG;
    kbuf[i] = 0;
    return stat_path_kernel(kbuf, out);
}

static void sys_exit(int code) __noreturn;

static void sys_exit(int code)
{
    struct task *t = sched_current();

    if (t)
        pr_info("[user] pid %d exited with code %d\n", t->pid, code);
    sched_exit(code);
}

static long sys_getppid(void)
{
    struct task *t = sched_current();

    if (!t)
        return -ESRCH;
    if (!t->pid_ns || !t->ppid)
        return (long)t->ppid;
    if (!pidns_contains(t->pid_ns, t->ppid))
        return 0;
    return (long)pidns_to_local(t->pid_ns, t->ppid);
}

static long sys_fork(struct pt_regs *regs)
{
    struct task *t = sched_current();

    if (!t || !(t->flags & TF_USER))
        return -EINVAL;
    return user_fork_current(regs);
}

static long sys_ioctl(int fd, unsigned long cmd, unsigned long arg)
{
    struct task *t = sched_current();
    int pgrp;

    (void)fd;
    if (!t)
        return -ESRCH;
    if (cmd == FX_TIOCSCTTY) {
        tty_ctty = true;
        return 0;
    }
    if (cmd == FX_TIOCGPGRP) {
        pgrp = (int)tty_pgrp;
        return copy_to_user((void *)(uintptr_t)arg, &pgrp, sizeof(pgrp)) == 0 ? 0 : -EFAULT;
    }
    if (cmd == FX_TIOCSPGRP) {
        if (copy_from_user(&pgrp, (const void *)(uintptr_t)arg, sizeof(pgrp)) != 0)
            return -EFAULT;
        if (pgrp <= 0)
            return -EINVAL;
        tty_pgrp = (pid_t)pgrp;
        return 0;
    }
    if (cmd == FX_TIOCGWINSZ) {
        struct freax_winsize ws;
        struct fb_info *fb = console_fb();

        memset(&ws, 0, sizeof(ws));
        ws.ws_col = (u16)console_text_cols();
        ws.ws_row = (u16)console_text_rows();
        if (fb) {
            ws.ws_xpixel = fb->width > 0xffffu ? 0xffffu : (u16)fb->width;
            ws.ws_ypixel = fb->height > 0xffffu ? 0xffffu : (u16)fb->height;
        }
        return copy_to_user((void *)(uintptr_t)arg, &ws, sizeof(ws)) == 0 ? 0 : -EFAULT;
    }
    return -ENOTTY;
}

static long sys_fb_info(struct freax_fb_info *out)
{
    struct fb_info *fb = console_fb();
    struct freax_fb_info info;

    if (!fb || !out)
        return -ENODEV;
    memset(&info, 0, sizeof(info));
    info.width = fb->width;
    info.height = fb->height;
    info.pitch = fb->pitch;
    info.bpp = fb->bpp;
    return copy_to_user(out, &info, sizeof(info)) == 0 ? 0 : -EFAULT;
}

static long sys_fb_blit(u32 x, u32 y, u32 w, u32 h, const u32 *pixels)
{
    u32 *buf;
    long ret;

    if (!pixels || !w || !h)
        return -EINVAL;
    if ((u64)w * h > (4u << 20))
        return -E2BIG;
    ret = console_blit_user(x, y, w, h, pixels);
    if (ret == 0) {
        gpu_damage(x, y, w, h);
        return 0;
    }
    if (ret != -ENOTSUP)
        return ret;
    buf = kmalloc((usize)w * h * sizeof(u32));
    if (!buf) {
        u32 *row = kmalloc((usize)w * sizeof(u32));

        if (!row)
            return -ENOMEM;
        for (u32 r = 0; r < h; r++) {
            if (copy_from_user(row, pixels + (u64)r * w,
                               (usize)w * sizeof(u32)) != 0) {
                kfree(row);
                return -EFAULT;
            }
            if (console_blit(x, y + r, w, 1, row) != 0) {
                kfree(row);
                return -EINVAL;
            }
        }
        kfree(row);
        gpu_damage(x, y, w, h);
        return 0;
    }
    if (copy_from_user(buf, pixels, (usize)w * h * sizeof(u32)) != 0) {
        kfree(buf);
        return -EFAULT;
    }
    ret = console_blit(x, y, w, h, buf) == 0 ? 0 : -EINVAL;
    kfree(buf);
    if (ret == 0)
        gpu_damage(x, y, w, h);
    return ret;
}

static long sys_overlay_mount(const char *lower, const char *upper,
                              const char *target)
{
    char lo[FS_PATH_MAX];
    char up[FS_PATH_MAX];
    char tg[FS_PATH_MAX];
    struct task *t = sched_current();

    if (!t || t->uid != 0)
        return -EPERM;
    if (copy_user_string(lo, lower) != 0 ||
        copy_user_string(up, upper) != 0 ||
        copy_user_string(tg, target) != 0)
        return -EFAULT;
    return overlay_mount(lo, up, tg);
}

static long sys_tty_raw(int enable)
{
    struct task *t = sched_current();
    int old;

    if (!t)
        return -EINVAL;
    old = t->tty_raw ? 1 : 0;
    t->tty_raw = enable != 0;
    return old;
}

static long sys_tcgetpgrp(int fd)
{
    int pgrp = (int)tty_pgrp;

    (void)fd;
    return pgrp;
}

static long sys_tcsetpgrp(int fd, pid_t pgrp)
{
    (void)fd;
    if (pgrp <= 0)
        return -EINVAL;
    tty_pgrp = pgrp;
    return 0;
}

static long sys_rt_sigaction(int sig, const struct freax_sigaction *act,
                             struct freax_sigaction *old)
{
    return signal_action(sched_current(), sig, act, old);
}

static long sys_rt_sigprocmask(int how, const u32 *set, u32 *old)
{
    return signal_procmask(sched_current(), how, set, old);
}

static long sys_sigaltstack(const struct freax_stack *stack,
                            struct freax_stack *old)
{
    return signal_altstack(sched_current(), stack, old);
}

static long sys_futex(u64 uaddr, int op, u32 value, u64 arg4, u64 uaddr2)
{
    struct task *t = sched_current();

    if (!t || !t->mm)
        return -ESRCH;
    if ((uaddr & 3) || !user_range_ok(uaddr, sizeof(int)))
        return -EFAULT;
    op &= ~(int)FX_FUTEX_PRIVATE;
    if (op == FX_FUTEX_WAIT)
        return futex_wait(t->mm, uaddr, value, false);
    if (op == FX_FUTEX_WAKE)
        return futex_wake(t->mm, uaddr, value, false);
    if (op == FX_FUTEX_WAIT_TIMEOUT)
        return futex_wait_timeout(t->mm, uaddr, value, arg4, false);
    if (op == FX_FUTEX_REQUEUE)
        return futex_requeue(t->mm, uaddr, value, uaddr2, false);
    return -EINVAL;
}

static long sys_set_robust_list(u64 head)
{
    struct task *t = sched_current();

    if (!t)
        return -ESRCH;
    if (head && !user_range_ok(head, sizeof(struct freax_robust_list)))
        return -EFAULT;
    return futex_set_robust_list(t, head);
}

static long sys_clone(struct pt_regs *regs, u64 flags, u64 stack, u64 tls, u64 ptid,
                     u64 ctid)
{
    struct task *t = sched_current();

    if (!t || !(t->flags & TF_USER))
        return -EINVAL;
    if ((!(flags & FX_CLONE_VFORK) && !stack) ||
        (stack && (stack < 16 || !user_range_ok(stack - 16, 16))))
        return -EFAULT;
    if (ptid && !user_range_writable(ptid, sizeof(pid_t)))
        return -EFAULT;
    if (ctid && !user_range_writable(ctid, sizeof(pid_t)))
        return -EFAULT;
    return user_clone_current(regs, flags, stack, tls, ptid, ctid);
}

#define EXEC_ARGV_MAX 64
#define EXEC_ARGV_BYTES 2048
#define EXEC_ENV_MAX 64
#define EXEC_ENV_BYTES 4096

static int copy_user_str(const char *u, char *out, usize cap)
{
    usize i;

    for (i = 0; i < cap - 1; i++) {
        char c;

        if (!user_range_ok((u64)(uintptr_t)(u + i), 1))
            return -EFAULT;
        c = u[i];
        out[i] = c;
        if (c == 0)
            return 0;
    }
    out[cap - 1] = 0;
    return -ENAMETOOLONG;
}

static long sys_execve(struct pt_regs *regs, const char *path)
{
    struct task *t = sched_current();
    char kbuf[FS_PATH_MAX];
    char *iobuf = NULL;
    char *argbuf;
    char *envbuf;
    char *kargv[EXEC_ARGV_MAX];
    char *kenvp[EXEC_ENV_MAX];
    usize i;
    long ret;
    const char *uargv = (const char *)(uintptr_t)regs->rsi;
    const char *uenvp = (const char *)(uintptr_t)regs->rdx;
    int argc = 0;
    int envc = 0;
    usize used = 0;
    usize envused = 0;

    if (!t || !path)
        return -EINVAL;
    for (i = 0; i < FS_PATH_MAX - 1; i++) {
        char c;

        if (!user_range_ok((u64)(uintptr_t)(path + i), 1))
            return -EFAULT;
        c = path[i];
        kbuf[i] = c;
        if (c == 0)
            break;
    }
    if (i == FS_PATH_MAX - 1)
        return -ENAMETOOLONG;
    kbuf[i] = 0;
    iobuf = kmalloc(EXEC_ARGV_BYTES + EXEC_ENV_BYTES);
    if (!iobuf)
        return -ENOMEM;
    argbuf = iobuf;
    envbuf = iobuf + EXEC_ARGV_BYTES;
    if (uargv) {
        for (int a = 0; a < EXEC_ARGV_MAX; a++) {
            u64 slot;
            const char *us;

            if (!user_range_ok((u64)(uintptr_t)(uargv + (u64)a * 8), 8))
                break;
            if (copy_from_user(&slot, uargv + (u64)a * 8, 8) != 0)
                break;
            if (!slot)
                break;
            us = (const char *)(uintptr_t)slot;
            if (used >= EXEC_ARGV_BYTES - 1)
                break;
            kargv[argc] = argbuf + used;
            if (copy_user_str(us, argbuf + used, EXEC_ARGV_BYTES - used) != 0)
                break;
            used += strlen(argbuf + used) + 1;
            argc++;
        }
    }
    if (uenvp) {
        for (int a = 0; a < EXEC_ENV_MAX - 1; a++) {
            u64 slot;
            const char *us;

            if (!user_range_ok((u64)(uintptr_t)(uenvp + (u64)a * 8), 8))
                break;
            if (copy_from_user(&slot, uenvp + (u64)a * 8, 8) != 0)
                break;
            if (!slot)
                break;
            us = (const char *)(uintptr_t)slot;
            if (envused >= EXEC_ENV_BYTES - 1)
                break;
            kenvp[envc] = envbuf + envused;
            if (copy_user_str(us, envbuf + envused,
                              EXEC_ENV_BYTES - envused) != 0)
                break;
            envused += strlen(envbuf + envused) + 1;
            envc++;
        }
    }
    kenvp[envc] = NULL;
    if (argc > 0 || envc > 0)
        ret = user_exec_path_env(kbuf, argc > 0 ? kargv : NULL, argc,
                                 envc > 0 ? kenvp : NULL, envc);
    else
        ret = user_exec_path(kbuf);
    kfree(iobuf);
    if (ret < 0)
        return ret;
    regs->rip = t->user_rip;
    regs->rsp = t->user_rsp;
    regs->rbp = 0;
    regs->rbx = 0;
    regs->rdi = 0;
    regs->rsi = 0;
    regs->rdx = 0;
    regs->r8 = 0;
    regs->r9 = 0;
    regs->r10 = 0;
    regs->r12 = 0;
    regs->r13 = 0;
    regs->r14 = 0;
    regs->r15 = 0;
    return 0;
}

static long sys_map(struct freax_map_args *uargs)
{
    struct task *t = sched_current();
    struct freax_map_args a;
    u64 addr;

    if (!t || !t->mm || !uargs)
        return -EINVAL;
    if (copy_from_user(&a, uargs, sizeof(a)) != 0)
        return -EFAULT;
    if (a.length == 0 || a.length > (u64)(USER_TOP >> 1))
        return -EINVAL;
    if (!(a.flags & FREAX_MAP_ANONYMOUS))
        return -ENOSYS;
    if (rlimit_as_blocks(t, a.length))
        return -ENOMEM;
    addr = mm_mmap(t->mm, a.addr, a.length, (u32)a.prot, a.flags);
    if (!addr)
        return -ENOMEM;
    return (long)addr;
}

static long sys_mmap_file_addr(u64 hint, int fd, u64 offset, u64 len,
                               u64 prot, u64 flags)
{
    struct task *t = sched_current();
    char path[FS_PATH_MAX];
    u64 addr;
    u64 at;

    if (!t || !t->mm)
        return -EINVAL;
    if (fs_fd_path(fd, path, sizeof(path)) != 0)
        return -EBADF;
    if (!len || (offset & (PAGE_SIZE - 1)))
        return -EINVAL;
    if (rlimit_as_blocks(t, len))
        return -ENOMEM;
    if (!strcmp(path, "/dev/dri/renderD128"))
        return vgpu_drm_mmap(hint, offset, len, prot, flags);
    at = (flags & FREAX_MAP_FIXED) ? hint : 0;
    addr = mm_mmap_file_at(t->mm, at, path, offset, len, (u32)prot, flags,
                           fs_fd_inode_keep(fd));
    return addr ? (long)addr : -ENOMEM;
}

static long sys_mmap_file(int fd, u64 offset, u64 len, u64 prot, u64 flags)
{
    return sys_mmap_file_addr(0, fd, offset, len, prot, flags);
}

static long sys_msync(u64 addr, u64 len, u32 flags)
{
    struct task *t = sched_current();

    if (!t || !t->mm)
        return -EINVAL;
    return mm_msync(t->mm, addr, len, flags) == 0 ? 0 : -EINVAL;
}

static long sys_mremap(u64 old_addr, u64 old_len, u64 new_len, u64 flags,
                       u64 new_addr)
{
    struct task *t = sched_current();
    u64 addr;

    if (!t || !t->mm)
        return -EINVAL;
    addr = mm_mremap(t->mm, old_addr, old_len, new_len, flags, new_addr);
    return addr ? (long)addr : -ENOMEM;
}

static long sys_madvise(u64 addr, u64 len, int advice)
{
    struct task *t = sched_current();

    if (!t || !t->mm)
        return -EINVAL;
    return mm_madvise(t->mm, addr, len, advice) == 0 ? 0 : -EINVAL;
}

static long sys_mincore(u64 addr, u64 len, u8 *vec)
{
    struct task *t = sched_current();
    u64 pages;

    if (!t || !t->mm)
        return -EINVAL;
    if (!vec || addr + len < addr)
        return -EFAULT;
    pages = (len + PAGE_SIZE - 1) / PAGE_SIZE;
    if (!user_range_writable((u64)(uintptr_t)vec, pages))
        return -EFAULT;
    return mm_mincore(t->mm, addr, len, vec) == 0 ? 0 : -EINVAL;
}

static long sys_unmap(u64 addr, u64 len)
{
    struct task *t = sched_current();

    if (!t || !t->mm)
        return -EINVAL;
    if (mm_munmap(t->mm, addr, len) != 0)
        return -EINVAL;
    fx_shm_gc();
    return 0;
}

static long sys_protect(u64 addr, u64 len, u64 prot)
{
    struct task *t = sched_current();

    if (!t || !t->mm)
        return -EINVAL;
    if (mm_mprotect(t->mm, addr, len, (u32)prot) != 0)
        return -EINVAL;
    return 0;
}

static long sys_kill(pid_t pid, int sig)
{
    struct task *t;

    if (sig < 0 || sig > 31)
        return -EINVAL;
    if (pid > 0) {
        struct task *self = sched_current();

        if (self && !pidns_lookup_global(self->pid_ns, pid, &pid))
            return -ESRCH;
    }
    t = sched_find_task(pid);
    if (!t)
        return -ESRCH;
    if (!(t->flags & TF_USER) || t->pid <= 1) {
        sched_put_task(t);
        return -EPERM;
    }
    int rc = security_task_signal(t);

    if (rc == 0)
        sched_kill(t, sig);
    sched_put_task(t);
    return rc;
}

static void fx_copy(char *dst, const char *src, usize cap)
{
    usize i = 0;

    while (src[i] && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static long sys_sysinfo(struct freax_sysinfo *out)
{
    struct freax_sysinfo k;
    struct meminfo mi;

    if (!out)
        return -EFAULT;
    mm_get_info(&mi);
    memset(&k, 0, sizeof(k));
    k.abi_major = FREAX_ABI_MAJOR;
    k.abi_minor = FREAX_ABI_MINOR;
    k.cpu_count = percpu_ready() ? percpu_cpu_count() : 1;
    k.page_size = (u32)PAGE_SIZE;
    k.mem_total = mi.total_bytes;
    k.mem_free = mi.free_bytes;
    k.uptime_ns = time_uptime_ns();
    fx_copy(k.name, FREAX_NAME, sizeof(k.name));
    fx_copy(k.version, FREAX_VERSION_STRING, sizeof(k.version));
    fx_copy(k.arch, "x86_64", sizeof(k.arch));
    fx_copy(k.author, FREAX_AUTHOR, sizeof(k.author));
    if (copy_to_user(out, &k, sizeof(k)) != 0)
        return -EFAULT;
    return 0;
}

static long sys_set_tls(u64 base)
{
    struct task *t = sched_current();

    if (!t)
        return -ESRCH;
    t->fs_base = base;
    write_msr(MSR_FS_BASE, base);
    return 0;
}

static long sys_random(void *buf, usize len)
{
    u8 tmp[64];
    usize done = 0;

    if (!len)
        return -EINVAL;
    while (done < len) {
        usize n = len - done;
        int ret;

        if (n > sizeof(tmp))
            n = sizeof(tmp);
        ret = random_bytes(tmp, n);
        if (ret < 0)
            return ret;
        if (copy_to_user((u8 *)buf + done, tmp, n) != 0)
            return -EFAULT;
        done += n;
    }
    return (long)done;
}

static long sys_uname(struct freax_utsname *out)
{
    struct freax_utsname u;

    if (!out)
        return -EFAULT;
    memset(&u, 0, sizeof(u));
    strlcpy(u.sysname, FREAX_NAME, sizeof(u.sysname));
    strlcpy(u.nodename, sys_hostname, sizeof(u.nodename));
    strlcpy(u.release, FREAX_VERSION_STRING, sizeof(u.release));
    strlcpy(u.version, FREAX_VERSION_TAG, sizeof(u.version));
    strlcpy(u.machine, "x86_64", sizeof(u.machine));
    strlcpy(u.domainname, "local", sizeof(u.domainname));
    if (copy_to_user(out, &u, sizeof(u)) != 0)
        return -EFAULT;
    return 0;
}

static long sys_audio_info(struct freax_audio_info *user)
{
    struct freax_audio_info info;

    if (!user)
        return -EINVAL;
    audio_info(&info);
    if (copy_to_user(user, &info, sizeof(info)) != 0)
        return -EFAULT;
    return 0;
}

static long sys_audio_volume(int percent)
{
    return audio_set_volume(percent);
}

static long sys_audio_play(const void *user, usize len, u32 rate)
{
    u8 *buf;
    long ret;

    if (!user || !len || len > 262144)
        return -EINVAL;
    buf = kmalloc(len);
    if (!buf)
        return -ENOMEM;
    if (copy_from_user(buf, user, len) != 0) {
        kfree(buf);
        return -EFAULT;
    }
    ret = audio_play(buf, len, rate);
    kfree(buf);
    return ret;
}

static long sys_audio_submit(const void *user, usize len, u32 rate)
{
    u8 *buf;
    long ret;

    if (!user || !len || len > 262144)
        return -EINVAL;
    buf = kmalloc(len);
    if (!buf)
        return -ENOMEM;
    if (copy_from_user(buf, user, len) != 0) {
        kfree(buf);
        return -EFAULT;
    }
    ret = audio_submit(buf, len, rate);
    if (ret < 0)
        kfree(buf);
    return ret;
}

static long sys_gettimeofday(struct freax_timeval *tv, void *tz)
{
    struct freax_timeval val;
    u64 ns = time_uptime_ns();
    u64 wall = time_wall_unix();

    (void)tz;
    val.sec = (freax_s64)wall;
    val.usec = (freax_s64)((ns % 1000000000ull) / 1000ull);
    if (!tv)
        return 0;
    if (copy_to_user(tv, &val, sizeof(val)) != 0)
        return -EFAULT;
    return 0;
}

static long sys_access(const char *path, int mode)
{
    char kbuf[FS_PATH_MAX];
    int ret;

    if (mode & ~(FX_R_OK | FX_W_OK | FX_X_OK))
        return -EINVAL;
    ret = copy_path(path, kbuf, sizeof(kbuf));
    if (ret != 0)
        return ret;
    return fs_access(kbuf, mode);
}

static long sys_sync(void)
{
    return fs_sync_all();
}

static long sys_pipe(int *out);
static long sys_clock(u32 clockid, struct freax_timespec *out);
static long sys_nanosleep(const struct freax_timespec *req,
                          struct freax_timespec *rem);

static int at_path(int dirfd, const char *upath, char *out, usize cap);
static long sys_memfd_create(const char *uname, int flags)
{
    static u32 seq;
    char path[FS_PATH_MAX];
    char name[64];
    struct task *t = sched_current();
    long fd;
    int ret;

    if (flags & ~FX_MFD_CLOEXEC)
        return -EINVAL;
    if (!t)
        return -ESRCH;
    if (uname && copy_user_string(name, uname) < 0)
        return -EFAULT;
    snprintf(path, sizeof(path), "/tmp/.memfd-%d-%u", (int)t->pid,
             (unsigned int)seq++);
    fd = fs_open(path, FS_O_RDWR | FS_O_CREAT | FS_O_TRUNC);
    if (fd < 0)
        return fd;
    ret = fs_fd_unlink_on_close((int)fd);
    if (ret < 0) {
        sys_close((int)fd);
        return ret;
    }
    if (flags & FX_MFD_CLOEXEC)
        fs_fd_set_cloexec((int)fd, 1);
    return fd;
}

static long sys_restrict(const u16 *unumbers, usize count);

static long sys_seccomp(const u16 *unumbers, usize count)
{
    return sys_restrict(unumbers, count);
}

static long sys_exit_group(int code)
{
    sched_exit_group(code);
}

static long sys_symlink(const char *target, const char *path)
{
    char tbuf[FS_PATH_MAX];
    char pbuf[FS_PATH_MAX];
    int ret;

    if (copy_user_string(tbuf, target) < 0 ||
        copy_path(path, pbuf, sizeof(pbuf)) != 0)
        return -EFAULT;
    ret = fs_symlink(tbuf, pbuf);
    return ret;
}

static long sys_readlink(const char *path, char *buf, usize cap)
{
    char kbuf[FS_PATH_MAX];
    char target[FS_PATH_MAX];
    int n;

    if (!buf || !cap)
        return -EINVAL;
    if (copy_path(path, kbuf, sizeof(kbuf)) != 0)
        return -EFAULT;
    if (cap > sizeof(target))
        cap = sizeof(target);
    n = fs_readlink(kbuf, target, cap);
    if (n < 0)
        return n;
    if (copy_to_user(buf, target, (usize)n) != 0)
        return -EFAULT;
    return n;
}

static long sys_readlinkat(int dirfd, const char *path, char *buf, usize cap)
{
    char full[FS_PATH_MAX];
    char target[FS_PATH_MAX];
    int n;

    if (!buf || !cap)
        return -EINVAL;
    {
        int ret = at_path(dirfd, path, full, sizeof(full));

        if (ret)
            return ret;
    }
    if (cap > sizeof(target))
        cap = sizeof(target);
    n = fs_readlink(full, target, cap);
    if (n < 0)
        return n;
    if (copy_to_user(buf, target, (usize)n) != 0)
        return -EFAULT;
    return n;
}

static long sys_link(const char *oldpath, const char *newpath)
{
    char obuf[FS_PATH_MAX];
    char nbuf[FS_PATH_MAX];

    if (copy_path(oldpath, obuf, sizeof(obuf)) != 0 ||
        copy_path(newpath, nbuf, sizeof(nbuf)) != 0)
        return -EFAULT;
    return fs_link(obuf, nbuf);
}

static long sys_mlock(u64 addr, u64 len)
{
    struct task *t = sched_current();

    if (!t || !t->mm)
        return -EINVAL;
    return mm_mlock(t->mm, addr, len);
}

static long sys_munlock(u64 addr, u64 len)
{
    struct task *t = sched_current();

    if (!t || !t->mm)
        return -EINVAL;
    return mm_munlock(t->mm, addr, len);
}

static long sys_mlockall(int flags)
{
    struct task *t = sched_current();

    if (!t || !t->mm || (flags & ~(FX_MCL_CURRENT | FX_MCL_FUTURE)) ||
        !(flags & FX_MCL_CURRENT))
        return -EINVAL;
    return mm_mlockall(t->mm);
}

static long sys_munlockall(void)
{
    struct task *t = sched_current();

    if (!t || !t->mm)
        return -EINVAL;
    return mm_munlockall(t->mm);
}

static long sys_sigqueue(pid_t tid, int sig, s64 value)
{
    struct task *t;

    if (tid <= 0 || sig <= 0 || sig > 31)
        return -EINVAL;
    t = sched_find_task(tid);
    if (!t)
        return -ESRCH;
    if (!(t->flags & TF_USER) || t->pid <= 1 ||
        security_task_signal(t) != 0) {
        sched_put_task(t);
        return -EPERM;
    }
    t->sig_value[sig - 1] = value;
    sched_kill(t, sig);
    sched_put_task(t);
    return 0;
}

static long sys_sigtimedwait(const freax_u64 *uset, struct freax_siginfo *uinfo,
                             const struct freax_timespec *uts)
{
    struct task *t = sched_current();
    freax_u64 set;
    struct freax_timespec ts;
    u64 deadline = 0;
    int infinite = !uts;

    if (!t)
        return -ESRCH;
    if (!uset || copy_from_user(&set, uset, sizeof(set)) != 0)
        return -EFAULT;
    if (!set)
        return -EINVAL;
    if (uts) {
        u64 ns;

        if (copy_from_user(&ts, uts, sizeof(ts)) != 0)
            return -EFAULT;
        if (ts.sec < 0 || ts.nsec < 0 || ts.nsec >= 1000000000)
            return -EINVAL;
        ns = (u64)ts.sec * 1000000000ull + (u64)ts.nsec;
        deadline = time_uptime_ms() + (ns + 999999ull) / 1000000ull;
    }
    for (;;) {
        u64 pend = (u64)t->sig_pending & set;
        int sig = 0;

        if (pend) {
            for (int i = 1; i <= 31; i++)
                if (pend & (1ull << (i - 1))) {
                    sig = i;
                    break;
                }
            t->sig_pending &= ~(1u << (sig - 1));
            if (uinfo) {
                struct freax_siginfo info;

                memset(&info, 0, sizeof(info));
                info.signo = sig;
                info.status = (freax_u32)t->sig_value[sig - 1];
                info.pid = t->pid;
                info.uid = (freax_u32)t->uid;
                if (copy_to_user(uinfo, &info, sizeof(info)) != 0)
                    return -EFAULT;
            }
            return sig;
        }
        if (!infinite && time_uptime_ms() >= deadline)
            return -EAGAIN;
        sched_sleep_ms(10);
    }
}

static long sys_rt_sigqueueinfo(pid_t tid, int sig,
                                 const struct freax_siginfo *uinfo)
{
    struct task *t;
    struct freax_siginfo info;

    if (tid <= 0 || sig <= 0 || sig > 31 || !uinfo)
        return -EINVAL;
    if (copy_from_user(&info, uinfo, sizeof(info)) != 0)
        return -EFAULT;
    t = sched_find_task(tid);
    if (!t)
        return -ESRCH;
    if (!(t->flags & TF_USER) || t->pid <= 1 ||
        security_task_signal(t) != 0) {
        sched_put_task(t);
        return -EPERM;
    }
    t->sig_value[sig - 1] = (s64)info.status;
    sched_kill(t, sig);
    sched_put_task(t);
    return 0;
}

static long sys_finit_module(int fd, const char *uparams, int flags)
{
    char path[FS_PATH_MAX];
    char name[MODULE_NAME_MAX];
    void *image;
    long size;
    long len;
    const char *base;
    long ret;

    (void)uparams;
    if (!sched_current() ||
        !(sched_current()->capabilities & FREAX_CAP_SYS_MODULE))
        return -EPERM;
    if (flags != 0 || fd < 0)
        return -EINVAL;
    if (fs_fd_path(fd, path, sizeof(path)) != 0)
        return -EBADF;
    size = fs_lseek(fd, 0, 2);
    if (size <= 0)
        return size < 0 ? size : -EINVAL;
    if ((usize)size > MODULE_IMAGE_MAX)
        return -EINVAL;
    if (fs_lseek(fd, 0, 0) != 0)
        return -EIO;
    image = kmalloc((usize)size);
    if (!image)
        return -ENOMEM;
    len = fs_read(fd, image, (usize)size);
    if (len != size) {
        kfree(image);
        return len < 0 ? len : -EIO;
    }
    base = strrchr(path, '/');
    strlcpy(name, base ? base + 1 : path, sizeof(name));
    ret = module_load(name, image, (usize)len);
    kfree(image);
    return ret;
}

static long sys_statfs(const char *path, struct freax_statfs *out)
{
    char full[FS_PATH_MAX];
    struct freax_statfs st;
    int ret;

    if (!out)
        return -EFAULT;
    ret = copy_path(path, full, sizeof(full));
    if (ret)
        return ret;
    ret = fs_statfs(full, &st);
    if (ret)
        return ret;
    if (copy_to_user(out, &st, sizeof(st)) != 0)
        return -EFAULT;
    return 0;
}

static long sys_fstatfs(int fd, struct freax_statfs *out)
{
    struct freax_statfs st;
    int ret;

    if (!out)
        return -EFAULT;
    ret = fs_fstatfs(fd, &st);
    if (ret)
        return ret;
    if (copy_to_user(out, &st, sizeof(st)) != 0)
        return -EFAULT;
    return 0;
}

static long poll_kernel(struct freax_pollfd *fds, unsigned int nfds,
                        int timeout_ms);

static long select_kernel(int nfds, struct freax_fd_set *rd,
                          struct freax_fd_set *wr, struct freax_fd_set *er,
                          int timeout_ms)
{
    struct freax_pollfd pfds[64];
    int count = 0;
    long ret;

    for (int fd = 0; fd < nfds; fd++) {
        int bit = fd / 64;
        int off = fd % 64;
        short events = 0;

        if (rd && (rd->bits[bit] & (1ull << off)))
            events |= FX_POLLIN;
        if (wr && (wr->bits[bit] & (1ull << off)))
            events |= FX_POLLOUT;
        if (er && (er->bits[bit] & (1ull << off)))
            events |= FX_POLLERR;
        if (!events)
            continue;
        pfds[count].fd = fd;
        pfds[count].events = events;
        pfds[count].revents = 0;
        count++;
    }
    if (!count) {
        if (timeout_ms > 0)
            sched_sleep_ms((u64)timeout_ms);
        return 0;
    }
    ret = poll_kernel(pfds, (unsigned int)count, timeout_ms);
    if (ret < 0)
        return ret;
    if (rd)
        memset(rd, 0, sizeof(*rd));
    if (wr)
        memset(wr, 0, sizeof(*wr));
    if (er)
        memset(er, 0, sizeof(*er));
    for (int i = 0; i < count; i++) {
        int fd = pfds[i].fd;
        int bit = fd / 64;
        int off = fd % 64;

        if (rd && (pfds[i].revents & FX_POLLIN))
            rd->bits[bit] |= 1ull << off;
        if (wr && (pfds[i].revents & FX_POLLOUT))
            wr->bits[bit] |= 1ull << off;
        if (er && (pfds[i].revents & FX_POLLERR))
            er->bits[bit] |= 1ull << off;
    }
    return ret;
}

static long sys_select(int nfds, struct freax_fd_set *rfds,
                       struct freax_fd_set *wfds, struct freax_fd_set *efds,
                       const struct freax_timeval *utv)
{
    struct freax_fd_set rd, wr, er;
    int timeout_ms = -1;
    long ret;

    if (nfds < 0 || nfds > 64)
        return -EINVAL;
    if (!rfds && !wfds && !efds) {
        if (utv) {
            struct freax_timeval tv;

            if (copy_from_user(&tv, utv, sizeof(tv)) != 0)
                return -EFAULT;
            if (tv.sec < 0 || tv.usec < 0)
                return -EINVAL;
            sched_sleep_ms((u64)tv.sec * 1000ull + (u64)tv.usec / 1000ull);
        }
        return 0;
    }
    memset(&rd, 0, sizeof(rd));
    memset(&wr, 0, sizeof(wr));
    memset(&er, 0, sizeof(er));
    if ((rfds && copy_from_user(&rd, rfds, sizeof(rd)) != 0) ||
        (wfds && copy_from_user(&wr, wfds, sizeof(wr)) != 0) ||
        (efds && copy_from_user(&er, efds, sizeof(er)) != 0))
        return -EFAULT;
    if (utv) {
        struct freax_timeval tv;

        if (copy_from_user(&tv, utv, sizeof(tv)) != 0)
            return -EFAULT;
        if (tv.sec < 0 || tv.usec < 0 || tv.usec >= 1000000)
            return -EINVAL;
        timeout_ms = (int)((u64)tv.sec * 1000ull + (u64)tv.usec / 1000ull);
    }
    ret = select_kernel(nfds, rfds ? &rd : NULL, wfds ? &wr : NULL,
                        efds ? &er : NULL, timeout_ms);
    if (ret < 0)
        return ret;
    if ((rfds && copy_to_user(rfds, &rd, sizeof(rd)) != 0) ||
        (wfds && copy_to_user(wfds, &wr, sizeof(wr)) != 0) ||
        (efds && copy_to_user(efds, &er, sizeof(er)) != 0))
        return -EFAULT;
    return ret;
}

static long sys_pselect6(int nfds, struct freax_fd_set *rfds,
                         struct freax_fd_set *wfds, struct freax_fd_set *efds,
                         const struct freax_timespec *uts, const freax_u64 *umask)
{
    struct freax_fd_set rd, wr, er;
    struct freax_timespec ts;
    struct task *t = sched_current();
    u32 saved = 0;
    int timeout_ms = -1;
    long ret;

    if (nfds < 0 || nfds > 64)
        return -EINVAL;
    memset(&rd, 0, sizeof(rd));
    memset(&wr, 0, sizeof(wr));
    memset(&er, 0, sizeof(er));
    if ((rfds && copy_from_user(&rd, rfds, sizeof(rd)) != 0) ||
        (wfds && copy_from_user(&wr, wfds, sizeof(wr)) != 0) ||
        (efds && copy_from_user(&er, efds, sizeof(er)) != 0))
        return -EFAULT;
    if (uts) {
        u64 ns;

        if (copy_from_user(&ts, uts, sizeof(ts)) != 0)
            return -EFAULT;
        if (ts.sec < 0 || ts.nsec < 0 || ts.nsec >= 1000000000)
            return -EINVAL;
        ns = (u64)ts.sec * 1000000000ull + (u64)ts.nsec;
        timeout_ms = (int)((ns + 999999ull) / 1000000ull);
    }
    if (umask && t) {
        freax_u64 mask;

        if (copy_from_user(&mask, umask, sizeof(mask)) != 0)
            return -EFAULT;
        saved = t->sig_blocked;
        t->sig_blocked = (u32)mask;
    }
    ret = select_kernel(nfds, rfds ? &rd : NULL, wfds ? &wr : NULL,
                        efds ? &er : NULL, timeout_ms);
    if (umask && t)
        t->sig_blocked = saved;
    if (ret < 0)
        return ret;
    if ((rfds && copy_to_user(rfds, &rd, sizeof(rd)) != 0) ||
        (wfds && copy_to_user(wfds, &wr, sizeof(wr)) != 0) ||
        (efds && copy_to_user(efds, &er, sizeof(er)) != 0))
        return -EFAULT;
    return ret;
}

static long sys_alarm(unsigned int seconds)
{
    struct task *t = sched_current();
    u64 now;
    u32 old = 0;

    if (!t)
        return -ESRCH;
    now = time_uptime_ms();
    if (t->alarm_at_ms > now)
        old = (u32)((t->alarm_at_ms - now + 999) / 1000);
    t->alarm_at_ms = seconds ? now + (u64)seconds * 1000ull : 0;
    return old;
}

static u64 itimer_ms(const struct freax_timeval *tv)
{
    if (!tv || tv->sec < 0 || tv->usec < 0 || tv->usec >= 1000000)
        return 0;
    return (u64)tv->sec * 1000ull + (u64)tv->usec / 1000ull;
}

static long sys_setitimer(int which, const struct freax_itimerval *unew,
                          struct freax_itimerval *uold)
{
    struct task *t = sched_current();
    struct freax_itimerval val;
    struct freax_itimerval old;
    u64 now;
    u64 next;
    u64 interval;

    if (!t)
        return -ESRCH;
    if (which != FX_ITIMER_REAL)
        return -EINVAL;
    now = time_uptime_ms();
    if (uold) {
        memset(&old, 0, sizeof(old));
        if (t->itimer_next_ms > now) {
            u64 rem = t->itimer_next_ms - now;

            old.value.sec = (freax_s64)(rem / 1000ull);
            old.value.usec = (freax_s64)((rem % 1000ull) * 1000ull);
        }
        old.interval.sec = (freax_s64)(t->itimer_interval_ms / 1000ull);
        old.interval.usec = (freax_s64)((t->itimer_interval_ms % 1000ull) * 1000ull);
        if (copy_to_user(uold, &old, sizeof(old)) != 0)
            return -EFAULT;
    }
    if (!unew) {
        t->timer_armed = 0;
        t->itimer_next_ms = 0;
        t->itimer_interval_ms = 0;
        return 0;
    }
    if (copy_from_user(&val, unew, sizeof(val)) != 0)
        return -EFAULT;
    next = itimer_ms(&val.value);
    interval = itimer_ms(&val.interval);
    if (!next)
        return -EINVAL;
    t->itimer_next_ms = now + next;
    t->itimer_interval_ms = interval;
    t->timer_armed = 1;
    return 0;
}

static long sys_getitimer(int which, struct freax_itimerval *uold)
{
    struct task *t = sched_current();
    struct freax_itimerval old;
    u64 now;

    if (!t)
        return -ESRCH;
    if (which != FX_ITIMER_REAL || !uold)
        return -EINVAL;
    now = time_uptime_ms();
    memset(&old, 0, sizeof(old));
    if (t->timer_armed && t->itimer_next_ms > now) {
        u64 rem = t->itimer_next_ms - now;

        old.value.sec = (freax_s64)(rem / 1000ull);
        old.value.usec = (freax_s64)((rem % 1000ull) * 1000ull);
    }
    old.interval.sec = (freax_s64)(t->itimer_interval_ms / 1000ull);
    old.interval.usec = (freax_s64)((t->itimer_interval_ms % 1000ull) * 1000ull);
    if (copy_to_user(uold, &old, sizeof(old)) != 0)
        return -EFAULT;
    return 0;
}

static long poll_kernel(struct freax_pollfd *fds, unsigned int nfds,
                        int timeout_ms)
{
    u64 deadline = 0;
    int infinite = timeout_ms < 0;

    if (!fds || nfds == 0 || nfds > 64)
        return -EINVAL;
    if (!infinite)
        deadline = time_uptime_ms() + (u64)timeout_ms;
    for (;;) {
        int ready = 0;

        for (unsigned int i = 0; i < nfds; i++) {
            short revents = 0;

            if (fds[i].fd >= 0) {
                u32 bits = fx_handle_ready(fds[i].fd);

                if (bits & FX_POLLIN)
                    revents |= FX_POLLIN;
                if (bits & FX_POLLOUT)
                    revents |= FX_POLLOUT;
                if (bits & FX_POLLERR)
                    revents |= FX_POLLERR;
                if (bits & FX_POLLHUP)
                    revents |= FX_POLLHUP;
                revents &= (short)(fds[i].events | FX_POLLERR | FX_POLLHUP);
                if (revents)
                    ready++;
            }
            fds[i].revents = revents;
        }
        if (ready)
            return ready;
        if (!infinite && time_uptime_ms() >= deadline)
            return 0;
        {
            u64 wait = 10;

            if (!infinite && deadline - time_uptime_ms() < wait)
                wait = deadline - time_uptime_ms();
            sched_sleep_ms(wait ? wait : 1);
        }
    }
}

static long sys_pollfds(struct freax_pollfd *ufds, unsigned int nfds,
                        int timeout_ms)
{
    struct freax_pollfd fds[64];
    long ret;

    if (!ufds || nfds == 0 || nfds > 64)
        return -EINVAL;
    if (copy_from_user(fds, ufds, nfds * sizeof(fds[0])) != 0)
        return -EFAULT;
    ret = poll_kernel(fds, nfds, timeout_ms);
    if (ret < 0)
        return ret;
    if (copy_to_user(ufds, fds, nfds * sizeof(fds[0])) != 0)
        return -EFAULT;
    return ret;
}

static long sys_ppoll(struct freax_pollfd *ufds, unsigned int nfds,
                      const struct freax_timespec *uts, const freax_u64 *umask)
{
    struct freax_timespec ts;
    struct task *t = sched_current();
    u32 saved = 0;
    int timeout_ms = -1;
    long ret;

    if (uts) {
        u64 ns;

        if (copy_from_user(&ts, uts, sizeof(ts)) != 0)
            return -EFAULT;
        if (ts.sec < 0 || ts.nsec < 0 || ts.nsec >= 1000000000)
            return -EINVAL;
        ns = (u64)ts.sec * 1000000000ull + (u64)ts.nsec;
        timeout_ms = (int)((ns + 999999ull) / 1000000ull);
    }
    if (umask && t) {
        freax_u64 mask;

        if (copy_from_user(&mask, umask, sizeof(mask)) != 0)
            return -EFAULT;
        saved = t->sig_blocked;
        t->sig_blocked = (u32)mask;
    }
    ret = sys_pollfds(ufds, nfds, timeout_ms);
    if (umask && t)
        t->sig_blocked = saved;
    return ret;
}

static long sys_personality(unsigned int persona)
{
    struct task *t = sched_current();
    u32 old;

    if (!t)
        return -ESRCH;
    old = t->personality;
    if (persona != 0xffffffffu) {
        u32 val = persona & FX_PERSONALITY_MASK;

        if (val != FX_PER_LINUX && val != FX_PER_LINUX32)
            return -EINVAL;
        t->personality = val;
    }
    return (long)old;
}

static long sys_accept4(long handle, int flags)
{
    if (flags != 0)
        return -EINVAL;
    return sys_accept(handle);
}

static long sys_renameat2(int olddir, const char *oldpath, int newdir,
                          const char *newpath, int flags)
{
    char ofull[FS_PATH_MAX];
    char nfull[FS_PATH_MAX];
    usize size;
    u32 type;
    int ret;

    if (flags & ~1)
        return -EINVAL;
    ret = at_path(olddir, oldpath, ofull, sizeof(ofull));
    if (ret)
        return ret;
    ret = at_path(newdir, newpath, nfull, sizeof(nfull));
    if (ret)
        return ret;
    if (flags & 1) {
        size = 0;
        if (fs_stat(nfull, &size, &type) == 0)
            return -EEXIST;
    }
    return fs_rename(ofull, nfull);
}

static long sys_syncfs(int fd)
{
    if (fd < 0)
        return -EBADF;
    return fs_sync_all();
}

static long sys_eventfd2(int initval, int flags)
{
    return sys_eventfd(initval, flags);
}

static long sys_signalfd4(int fd, int mask, int flags)
{
    if (fd >= 0)
        return -EINVAL;
    return sys_signalfd(mask, flags);
}

static long sys_pread64(int fd, void *buf, usize len, long pos);
static long sys_pwrite64(int fd, const void *buf, usize len, long pos);
static long sys_setresuid(freax_u32 ruid, freax_u32 euid, freax_u32 suid);
static long sys_setresgid(freax_u32 rgid, freax_u32 egid, freax_u32 sgid);

static int at_path(int dirfd, const char *upath, char *out, usize cap)
{
    char base[FS_PATH_MAX];
    char rel[FS_PATH_MAX];
    usize blen;

    if (copy_path(upath, rel, sizeof(rel)) != 0)
        return -EFAULT;
    if (rel[0] == '/' || dirfd == FX_AT_FDCWD) {
        strlcpy(out, rel, cap);
        return 0;
    }
    if (dirfd < 0 || fs_fd_path(dirfd, base, sizeof(base)) != 0)
        return -EBADF;
    blen = strlen(base);
    if (blen + 1 + strlen(rel) >= cap)
        return -ENAMETOOLONG;
    memcpy(out, base, blen);
    out[blen] = '/';
    strlcpy(out + blen + 1, rel, cap - blen - 1);
    return 0;
}

static long sys_unlinkat(int dirfd, const char *path, int flags)
{
    char full[FS_PATH_MAX];
    int ret;

    if (flags != 0)
        return -EINVAL;
    ret = at_path(dirfd, path, full, sizeof(full));
    if (ret)
        return ret;
    return fs_unlink(full);
}

static long sys_mkdirat(int dirfd, const char *path, u32 mode)
{
    char full[FS_PATH_MAX];
    int ret;

    ret = at_path(dirfd, path, full, sizeof(full));
    if (ret)
        return ret;
    (void)mode;
    return fs_mkdir(full);
}

static long sys_fchmodat(int dirfd, const char *path, u32 mode, int flags)
{
    char full[FS_PATH_MAX];
    int ret;

    if (flags != 0)
        return -EINVAL;
    ret = at_path(dirfd, path, full, sizeof(full));
    if (ret)
        return ret;
    return fs_chmod(full, mode);
}

static long sys_fchownat(int dirfd, const char *path, u32 uid, u32 gid, int flags)
{
    char full[FS_PATH_MAX];
    int ret;

    if (flags != 0)
        return -EINVAL;
    ret = at_path(dirfd, path, full, sizeof(full));
    if (ret)
        return ret;
    return fs_chown(full, uid, gid);
}

static long sys_faccessat(int dirfd, const char *path, int mode, int flags)
{
    char full[FS_PATH_MAX];
    int ret;

    if (flags != 0 || (mode & ~(FX_R_OK | FX_W_OK | FX_X_OK)))
        return -EINVAL;
    ret = at_path(dirfd, path, full, sizeof(full));
    if (ret)
        return ret;
    return fs_access(full, mode);
}

static long sys_truncate_path(const char *path, long length)
{
    char full[FS_PATH_MAX];
    int ret;

    if (length < 0)
        return -EINVAL;
    ret = copy_path(path, full, sizeof(full));
    if (ret)
        return ret;
    return fs_truncate(full, (usize)length);
}

static long sys_linkat(int olddirfd, const char *oldpath, int newdirfd,
                       const char *newpath, int flags)
{
    char oldfull[FS_PATH_MAX];
    char newfull[FS_PATH_MAX];
    int ret;

    if (flags != 0)
        return -EINVAL;
    ret = at_path(olddirfd, oldpath, oldfull, sizeof(oldfull));
    if (ret)
        return ret;
    ret = at_path(newdirfd, newpath, newfull, sizeof(newfull));
    if (ret)
        return ret;
    return fs_link(oldfull, newfull);
}

static long sys_symlinkat(const char *target, int newdirfd, const char *newpath)
{
    char tbuf[FS_PATH_MAX];
    char nbuf[FS_PATH_MAX];
    int ret;

    if (copy_user_string(tbuf, target) != 0)
        return -EFAULT;
    ret = at_path(newdirfd, newpath, nbuf, sizeof(nbuf));
    if (ret)
        return ret;
    return fs_symlink(tbuf, nbuf);
}

static long sys_fstat(int fd, struct freax_stat *out)
{
    char path[FS_PATH_MAX];

    if (!out)
        return -EINVAL;
    if (fs_fd_path(fd, path, sizeof(path)) != 0)
        return -EBADF;
    return fs_stat_ex(path, out);
}

static long sys_utime_kernel(const char *path,
                             const struct freax_timespec *utimes, int flags)
{
    struct freax_timespec ts[2];
    struct freax_stat st;
    u64 atime;
    u64 mtime;
    u64 now = time_wall_unix();

    if (flags != 0)
        return -EINVAL;
    atime = now;
    mtime = now;
    if (utimes) {
        if (copy_from_user(ts, utimes, sizeof(ts)) != 0)
            return -EFAULT;
        if (ts[0].sec < 0 || ts[1].sec < 0)
            return -EINVAL;
        if (fs_stat_ex(path, &st) == 0) {
            atime = st.atime;
            mtime = st.mtime;
        }
        if (ts[0].nsec != (s64)FX_UTIME_OMIT)
            atime = ts[0].nsec == (s64)FX_UTIME_NOW ? now : (u64)ts[0].sec;
        if (ts[1].nsec != (s64)FX_UTIME_OMIT)
            mtime = ts[1].nsec == (s64)FX_UTIME_NOW ? now : (u64)ts[1].sec;
    }
    return fs_utime(path, atime, mtime);
}

static long sys_utimensat(int dirfd, const char *upath,
                          const struct freax_timespec *utimes, int flags)
{
    char path[FS_PATH_MAX];
    int ret;

    if (flags != 0)
        return -EINVAL;
    ret = at_path(dirfd, upath, path, sizeof(path));
    if (ret)
        return ret;
    return sys_utime_kernel(path, utimes, 0);
}

static long sys_futimens(int fd, const struct freax_timespec *utimes)
{
    char path[FS_PATH_MAX];

    if (fs_fd_path(fd, path, sizeof(path)) != 0)
        return -EBADF;
    return sys_utime_kernel(path, utimes, 0);
}

static long sys_fchmodat2(int dirfd, const char *path, u32 mode, int flags)
{
    char full[FS_PATH_MAX];
    int ret;

    if (flags != 0)
        return -EINVAL;
    ret = at_path(dirfd, path, full, sizeof(full));
    if (ret)
        return ret;
    return fs_chmod(full, mode);
}

static long sys_sched_setaffinity(int pid, usize size, const u64 *umask)
{
    struct task *t;
    u64 mask;

    if (!umask || size < sizeof(mask))
        return -EINVAL;
    if (copy_from_user(&mask, umask, sizeof(mask)) != 0)
        return -EFAULT;
    {
        u32 cpus = smp_cpus_online();

        if (cpus < 64)
            mask &= (1ull << cpus) - 1ull;
    }
    if (!mask)
        return -EINVAL;
    if (pid <= 0) {
        t = sched_current();
    } else {
        t = sched_find_task(pid);
    }
    if (!t)
        return -ESRCH;
    t->cpu_affinity = mask;
    if (pid > 0)
        sched_put_task(t);
    return 0;
}

static long sys_membarrier(int cmd, int flags)
{
    if (flags)
        return -EINVAL;
    if (cmd == 0)
        return 0;
    if (cmd == 1 || cmd == 2) {
        __sync_synchronize();
        return 0;
    }
    return -EINVAL;
}

static long sys_sched_rr_get_interval(pid_t pid, struct freax_timespec *out)
{
    struct task *t;
    struct freax_timespec ts;

    if (!out)
        return -EFAULT;
    if (pid <= 0) {
        t = sched_current();
    } else {
        t = sched_find_task(pid);
        if (t)
            sched_put_task(t);
    }
    if (!t)
        return -ESRCH;
    ts.sec = 0;
    ts.nsec = 1000000;
    return copy_to_user(out, &ts, sizeof(ts)) == 0 ? 0 : -EFAULT;
}

static u32 sched_weight_for(int policy, int nice)
{
    if (policy == FX_SCHED_FIFO || policy == FX_SCHED_RR)
        return 64;
    if (policy == FX_SCHED_IDLE)
        return 1;
    if (nice < -20)
        nice = -20;
    if (nice > 19)
        nice = 19;
    if (nice < 0) {
        u32 w = (u32)(1 + (-nice) * 3);

        return w > 64 ? 64 : w;
    }
    return 1;
}

static struct task *sched_target(pid_t pid)
{
    if (pid <= 0)
        return sched_current();
    return sched_find_task(pid);
}

static long sys_sched_setscheduler(pid_t pid, int policy,
                                   const struct freax_sched_param *param)
{
    struct freax_sched_param p;
    struct task *t;

    if (policy != FX_SCHED_OTHER && policy != FX_SCHED_FIFO &&
        policy != FX_SCHED_RR && policy != FX_SCHED_BATCH &&
        policy != FX_SCHED_IDLE)
        return -EINVAL;
    if (!param)
        return -EFAULT;
    if (copy_from_user(&p, param, sizeof(p)) != 0)
        return -EFAULT;
    if (policy == FX_SCHED_OTHER || policy == FX_SCHED_BATCH ||
        policy == FX_SCHED_IDLE) {
        if (p.sched_priority != 0)
            return -EINVAL;
    } else if (p.sched_priority < 1 || p.sched_priority > 99) {
        return -EINVAL;
    }
    t = sched_target(pid);
    if (!t)
        return -ESRCH;
    if (t->uid != 0 && sched_current() && sched_current()->uid != 0 &&
        t->uid != sched_current()->uid) {
        if (pid > 0)
            sched_put_task(t);
        return -EPERM;
    }
    t->policy = (u32)policy;
    t->rt_priority = (u32)(p.sched_priority > 0 ? p.sched_priority : 0);
    if (policy == FX_SCHED_OTHER || policy == FX_SCHED_BATCH ||
        policy == FX_SCHED_IDLE) {
        if (policy == FX_SCHED_OTHER)
            t->nice = 0;
        t->weight = sched_weight_for(policy, t->nice);
    } else {
        t->weight = 64;
    }
    if (pid > 0)
        sched_put_task(t);
    return 0;
}

static long sys_sched_getscheduler(pid_t pid)
{
    struct task *t = sched_target(pid);
    u32 policy;

    if (!t)
        return -ESRCH;
    policy = t->policy;
    if (pid > 0)
        sched_put_task(t);
    return (long)policy;
}

static long sys_sched_setparam(pid_t pid, const struct freax_sched_param *up)
{
    struct freax_sched_param p;
    struct task *t;

    if (!up)
        return -EFAULT;
    if (copy_from_user(&p, up, sizeof(p)) != 0)
        return -EFAULT;
    t = sched_target(pid);
    if (!t)
        return -ESRCH;
    if (t->policy == FX_SCHED_FIFO || t->policy == FX_SCHED_RR) {
        if (p.sched_priority < 1 || p.sched_priority > 99) {
            if (pid > 0)
                sched_put_task(t);
            return -EINVAL;
        }
        t->rt_priority = (u32)p.sched_priority;
    } else {
        if (p.sched_priority != 0) {
            if (pid > 0)
                sched_put_task(t);
            return -EINVAL;
        }
        t->rt_priority = 0;
    }
    if (pid > 0)
        sched_put_task(t);
    return 0;
}

static long sys_sched_getparam(pid_t pid, struct freax_sched_param *out)
{
    struct freax_sched_param p;
    struct task *t;

    if (!out)
        return -EFAULT;
    t = sched_target(pid);
    if (!t)
        return -ESRCH;
    memset(&p, 0, sizeof(p));
    p.sched_priority = t->policy == FX_SCHED_FIFO || t->policy == FX_SCHED_RR ?
                       (freax_s32)t->rt_priority : 0;
    if (pid > 0)
        sched_put_task(t);
    return copy_to_user(out, &p, sizeof(p)) == 0 ? 0 : -EFAULT;
}

static long sys_setpriority(int which, int who, int nice)
{
    struct task *t;
    struct task *self = sched_current();

    if (which != FX_PRIO_PROCESS)
        return -EINVAL;
    if (nice < -20)
        nice = -20;
    if (nice > 19)
        nice = 19;
    if (self && self->uid != 0 && nice < self->nice)
        return -EACCES;
    t = sched_target((pid_t)who);
    if (!t)
        return -ESRCH;
    if (self && self->uid != 0 && t->uid != self->uid) {
        if (who > 0)
            sched_put_task(t);
        return -EPERM;
    }
    t->nice = nice;
    t->weight = sched_weight_for((int)t->policy, nice);
    if (who > 0)
        sched_put_task(t);
    return 0;
}

static long sys_getpriority(int which, int who)
{
    struct task *t;
    int nice;

    if (which != FX_PRIO_PROCESS)
        return -EINVAL;
    t = sched_target((pid_t)who);
    if (!t)
        return -ESRCH;
    nice = t->nice;
    if (who > 0)
        sched_put_task(t);
    return 20 - nice;
}

static long sys_getgroups(int size, u32 *list)
{
    struct task *t = sched_current();

    if (!t || size < 0)
        return -EINVAL;
    if (size == 0)
        return 1;
    if (!list)
        return -EFAULT;
    if (copy_to_user(list, &t->gid, sizeof(t->gid)) != 0)
        return -EFAULT;
    return 1;
}

static long sys_setgroups(int size, const u32 *list)
{
    (void)list;
    if (size < 0)
        return -EINVAL;
    return size == 0 ? 0 : -EPERM;
}

static long sys_sethostname(const char *name, usize len)
{
    struct task *t = sched_current();
    char tmp[65];

    if (!t || t->uid != 0)
        return -EPERM;
    if (!name || !len || len >= sizeof(tmp))
        return -EINVAL;
    if (copy_from_user(tmp, name, len) != 0)
        return -EFAULT;
    tmp[len] = 0;
    strlcpy(sys_hostname, tmp, sizeof(sys_hostname));
    return 0;
}

static long sys_gethostname(char *name, usize len)
{
    usize n;

    if (!name || !len)
        return -EINVAL;
    n = strlen(sys_hostname);
    if (n >= len)
        n = len - 1;
    if (copy_to_user(name, sys_hostname, n) != 0)
        return -EFAULT;
    if (copy_to_user(name + n, "", 1) != 0)
        return -EFAULT;
    return 0;
}

static long sys_clock_settime(u32 clockid, const struct freax_timespec *tp)
{
    struct freax_timespec ts;
    struct task *t = sched_current();

    if (!t || t->uid != 0)
        return -EPERM;
    if (clockid != FREAX_CLOCK_REALTIME || !tp)
        return -EINVAL;
    if (copy_from_user(&ts, tp, sizeof(ts)) != 0)
        return -EFAULT;
    if (ts.sec < 0 || ts.nsec < 0 || ts.nsec >= 1000000000)
        return -EINVAL;
    time_set_wall_unix((u64)ts.sec);
    return 0;
}

static long sys_fchdir(int fd)
{
    char path[FS_PATH_MAX];

    if (fs_fd_path(fd, path, sizeof(path)) != 0)
        return -EBADF;
    return fs_chdir(path);
}

static long sys_preadv(int fd, const struct freax_iovec *uiov, int count, long pos)
{
    struct freax_iovec vec[FX_IOV_MAX];
    long total = 0;

    if (!uiov || count < 0 || count > FX_IOV_MAX || pos < 0)
        return -EINVAL;
    if (copy_from_user(vec, uiov, (usize)count * sizeof(vec[0])) != 0)
        return -EFAULT;
    for (int i = 0; i < count; i++) {
        long r;

        if (!vec[i].len)
            continue;
        r = sys_pread64(fd, (void *)(uintptr_t)vec[i].base,
                        (usize)vec[i].len, pos + total);
        if (r < 0)
            return total ? total : r;
        total += r;
        if ((u64)r < vec[i].len)
            break;
    }
    return total;
}

static long sys_pwritev(int fd, const struct freax_iovec *uiov, int count, long pos)
{
    struct freax_iovec vec[FX_IOV_MAX];
    long total = 0;

    if (!uiov || count < 0 || count > FX_IOV_MAX || pos < 0)
        return -EINVAL;
    if (copy_from_user(vec, uiov, (usize)count * sizeof(vec[0])) != 0)
        return -EFAULT;
    for (int i = 0; i < count; i++) {
        long r;

        if (!vec[i].len)
            continue;
        r = sys_pwrite64(fd, (const void *)(uintptr_t)vec[i].base,
                         (usize)vec[i].len, pos + total);
        if (r < 0)
            return total ? total : r;
        total += r;
        if ((u64)r < vec[i].len)
            break;
    }
    return total;
}

static long sys_close_range(unsigned int first, unsigned int last,
                            unsigned int flags)
{
    if (flags != 0 || first > last)
        return -EINVAL;
    if (first >= FS_MAX_FDS)
        return 0;
    if (last >= FS_MAX_FDS)
        last = FS_MAX_FDS - 1;
    for (unsigned int fd = first; fd <= last; fd++)
        (void)sys_close((int)fd);
    return 0;
}

static long sys_sync_file_range(int fd, long offset, long nbytes, int flags)
{
    char path[FS_PATH_MAX];

    if (offset < 0 || nbytes < 0 || (flags & ~0x7))
        return -EINVAL;
    if (fs_fd_path(fd, path, sizeof(path)) != 0)
        return -EBADF;
    return fs_fsync(fd);
}

static long sys_posix_fadvise(int fd, long offset, long len, int advice)
{
    char path[FS_PATH_MAX];

    if (offset < 0 || len < 0 || advice < FX_FADV_NORMAL ||
        advice > FX_FADV_NOREUSE)
        return -EINVAL;
    if (fs_fd_path(fd, path, sizeof(path)) != 0)
        return -EBADF;
    return 0;
}

static long sys_sched_getaffinity(int pid, usize size, u64 *mask)
{
    struct task *t;
    u64 bits = 0;
    u32 cpus = percpu_cpu_count();

    if (!mask || size < sizeof(bits))
        return -EINVAL;
    if (pid <= 0)
        t = sched_current();
    else
        t = sched_find_task(pid);
    if (!t)
        return -ESRCH;
    bits = t->cpu_affinity;
    if (cpus < 64)
        bits &= (1ull << cpus) - 1ull;
    if (copy_to_user(mask, &bits, sizeof(bits)) != 0) {
        if (pid > 0)
            sched_put_task(t);
        return -EFAULT;
    }
    if (pid > 0)
        sched_put_task(t);
    return (long)sizeof(bits);
}

static long sys_getrandom(void *buf, usize len, unsigned int flags)
{
    if (flags & ~(unsigned int)FX_GRND_NONBLOCK)
        return -EINVAL;
    if (!len)
        return 0;
    return sys_random(buf, len);
}

static long sys_getentropy(void *buf, usize len)
{
    long ret;

    if (!len || len > 256)
        return -EINVAL;
    ret = sys_random(buf, len);
    return ret < 0 ? ret : 0;
}

static long sys_copy_file_range(int fd_in, long off_in, int fd_out, long off_out,
                                usize len, unsigned int flags)
{
    char pin[FS_PATH_MAX];
    char pout[FS_PATH_MAX];
    struct vfs_node nin, nout;
    u64 in_pos, out_pos;
    u64 in_off = 0, out_off = 0;
    u8 *buf;
    usize done = 0;
    long ret;

    if (flags != 0 || (off_in != 0 && off_in < 0) || (off_out != 0 && off_out < 0))
        return -EINVAL;
    if (fs_fd_path(fd_in, pin, sizeof(pin)) != 0 ||
        fs_fd_path(fd_out, pout, sizeof(pout)) != 0)
        return -EBADF;
    if (vfs_resolve(pin, &nin) != 0 || vfs_resolve(pout, &nout) != 0)
        return -ENOENT;
    if (nin.type == VFS_DIR || nout.type == VFS_DIR)
        return -EISDIR;
    if (off_in) {
        if (copy_from_user(&in_off, (const void *)(uintptr_t)off_in,
                           sizeof(in_off)) != 0)
            return -EFAULT;
        in_pos = in_off;
    } else {
        ret = fs_lseek(fd_in, 0, 1);
        if (ret < 0)
            return ret;
        in_pos = (u64)ret;
    }
    if (off_out) {
        if (copy_from_user(&out_off, (const void *)(uintptr_t)off_out,
                           sizeof(out_off)) != 0)
            return -EFAULT;
        out_pos = out_off;
    } else {
        ret = fs_lseek(fd_out, 0, 1);
        if (ret < 0)
            return ret;
        out_pos = (u64)ret;
    }
    if (in_pos > FS_FILE_MAX || out_pos > FS_FILE_MAX ||
        len > FS_FILE_MAX - out_pos)
        return -EFBIG;
    if (!len)
        return 0;
    buf = kmalloc(PAGE_SIZE);
    if (!buf)
        return -ENOMEM;
    while (done < len) {
        usize n = len - done;
        int r;

        if (n > PAGE_SIZE)
            n = PAGE_SIZE;
        r = vfs_read(&nin, buf, n, (usize)(in_pos + done));
        if (r < 0) {
            ret = done ? (long)done : r;
            goto out;
        }
        if (!r)
            break;
        r = vfs_write(&nout, buf, (usize)r, (usize)(out_pos + done));
        if (r < 0) {
            ret = done ? (long)done : r;
            goto out;
        }
        done += (usize)r;
        if (!r)
            break;
    }
    if (!off_in)
        (void)fs_lseek(fd_in, (long)(in_pos + done), 0);
    else if (copy_to_user((void *)(uintptr_t)off_in, &(u64){in_pos + done},
                          sizeof(u64)) != 0) {
        ret = -EFAULT;
        goto out;
    }
    if (!off_out)
        (void)fs_lseek(fd_out, (long)(out_pos + done), 0);
    else if (copy_to_user((void *)(uintptr_t)off_out, &(u64){out_pos + done},
                          sizeof(u64)) != 0) {
        ret = -EFAULT;
        goto out;
    }
    ret = (long)done;
out:
    kfree(buf);
    return ret;
}

static long sys_fallocate(int fd, int mode, long offset, long len)
{
    char path[FS_PATH_MAX];
    struct vfs_node node;
    u8 zero[512];
    usize total;
    usize done = 0;
    int ret;

    if (mode != 0 || offset < 0 || len <= 0)
        return -EINVAL;
    total = (usize)len;
    if (total > (16u << 20))
        return -EINVAL;
    if (fs_fd_path(fd, path, sizeof(path)) != 0)
        return -EBADF;
    if (vfs_resolve(path, &node) != 0)
        return -ENOENT;
    if (node.type == VFS_DIR)
        return -EISDIR;
    memset(zero, 0, sizeof(zero));
    while (done < total) {
        usize n = total - done;

        if (n > sizeof(zero))
            n = sizeof(zero);
        ret = vfs_write(&node, zero, n, (usize)offset + done);
        if (ret <= 0)
            return done ? (long)done : -EIO;
        done += (usize)ret;
    }
    return 0;
}

static long sys_sendfile(int out_fd, int in_fd, freax_u64 *uoff, usize count)
{
    u8 buf[1024];
    usize done = 0;
    u64 pos = 0;
    int use_pos = 0;
    char path[FS_PATH_MAX];
    struct vfs_node node;

    if (out_fd <= 0 || (long)out_fd >= (long)FREAX_SOCKET_BASE)
        return -EINVAL;
    if (uoff) {
        if (copy_from_user(&pos, uoff, sizeof(pos)) != 0)
            return -EFAULT;
        if (fs_fd_path(in_fd, path, sizeof(path)) != 0)
            return -EBADF;
        if (vfs_resolve(path, &node) != 0)
            return -ENOENT;
        if (node.type == VFS_DIR)
            return -EISDIR;
        use_pos = 1;
    }
    while (done < count) {
        usize n = count - done;
        long r;

        if (n > sizeof(buf))
            n = sizeof(buf);
        if (use_pos)
            r = vfs_read(&node, buf, n, (usize)pos);
        else
            r = fs_read(in_fd, buf, n);
        if (r < 0)
            return done ? (long)done : r;
        if (!r)
            break;
        {
            long w = fs_write(out_fd, buf, (usize)r);

            if (w < 0)
                return done ? (long)done : w;
            done += (usize)w;
            if (use_pos)
                pos += (u64)w;
            if ((usize)w < (usize)r)
                break;
        }
    }
    if (uoff && copy_to_user(uoff, &pos, sizeof(pos)) != 0)
        return done ? (long)done : -EFAULT;
    return (long)done;
}

static long sys_prlimit64(pid_t pid, int resource, const struct freax_rlimit *new,
                          struct freax_rlimit *old)
{
    struct task *t;
    struct task *self = sched_current();
    long ret = 0;

    if (!self)
        return -ESRCH;
    if (resource < 0 || resource > 15)
        return -EINVAL;
    if (pid == 0 || pid == self->pid) {
        t = self;
    } else {
        t = sched_find_task(pid);
        if (!t)
            return -ESRCH;
        if (self->uid != 0 && self->uid != t->uid) {
            sched_put_task(t);
            return -EPERM;
        }
    }
    if (old)
        ret = rlimit_read(t, resource, old);
    if (ret == 0 && new)
        ret = rlimit_write(t, resource, new);
    if (t != self)
        sched_put_task(t);
    return ret;
}

static long sys_setreuid(freax_u32 ruid, freax_u32 euid)
{
    return sys_setresuid(ruid, euid, (freax_u32)-1);
}

static long sys_setregid(freax_u32 rgid, freax_u32 egid)
{
    return sys_setresgid(rgid, egid, (freax_u32)-1);
}

static long sys_sendmsg(int fd, const struct freax_msghdr *umsg, int flags)
{
    struct freax_msghdr msg;
    struct freax_iovec vec[FX_IOV_MAX];
    long total = 0;

    if (!umsg)
        return -EINVAL;
    (void)flags;
    if (copy_from_user(&msg, umsg, sizeof(msg)) != 0)
        return -EFAULT;
    if (!msg.iov || msg.iovlen == 0 || msg.iovlen > FX_IOV_MAX)
        return -EINVAL;
    if (copy_from_user(vec, (const void *)(uintptr_t)msg.iov,
                       (usize)msg.iovlen * sizeof(vec[0])) != 0)
        return -EFAULT;
    if ((long)fd >= (long)FREAX_SOCKET_BASE && msg.iovlen > 1)
        return -EMSGSIZE;
    for (u64 i = 0; i < msg.iovlen; i++) {
        long r;

        if (!vec[i].len)
            continue;
        if ((long)fd >= (long)FREAX_SOCKET_BASE)
            r = sys_send(fd, (const void *)(uintptr_t)vec[i].base,
                         (usize)vec[i].len);
        else
            r = sys_write(fd, (const void *)(uintptr_t)vec[i].base,
                          (usize)vec[i].len);
        if (r < 0)
            return total ? total : r;
        total += r;
        if ((u64)r < vec[i].len)
            break;
    }
    return total;
}

static long sys_recvmsg(int fd, struct freax_msghdr *umsg, int flags)
{
    struct freax_msghdr msg;
    struct freax_iovec vec[FX_IOV_MAX];
    long total = 0;

    if (!umsg)
        return -EINVAL;
    (void)flags;
    if (copy_from_user(&msg, umsg, sizeof(msg)) != 0)
        return -EFAULT;
    if (!msg.iov || msg.iovlen == 0 || msg.iovlen > FX_IOV_MAX)
        return -EINVAL;
    if (copy_from_user(vec, (const void *)(uintptr_t)msg.iov,
                       (usize)msg.iovlen * sizeof(vec[0])) != 0)
        return -EFAULT;
    if ((long)fd >= (long)FREAX_SOCKET_BASE && msg.iovlen > 1)
        return -EMSGSIZE;
    for (u64 i = 0; i < msg.iovlen; i++) {
        long r;

        if (!vec[i].len)
            continue;
        if ((long)fd >= (long)FREAX_SOCKET_BASE)
            r = sys_recv(fd, (void *)(uintptr_t)vec[i].base,
                         (usize)vec[i].len);
        else
            r = sys_read(fd, (void *)(uintptr_t)vec[i].base,
                         (usize)vec[i].len);
        if (r < 0)
            return total ? total : r;
        if (!r)
            break;
        total += r;
        if ((u64)r < vec[i].len)
            break;
    }
    msg.namelen = 0;
    msg.controllen = 0;
    msg.flags = 0;
    if (copy_to_user(umsg, &msg, sizeof(msg)) != 0)
        return total ? total : -EFAULT;
    return total;
}

static long sys_pread64(int fd, void *buf, usize len, long pos)
{
    char path[FS_PATH_MAX];
    struct vfs_node node;
    char tmp[512];
    usize done = 0;

    if (pos < 0)
        return -EINVAL;
    if (fs_fd_path(fd, path, sizeof(path)) != 0)
        return -EBADF;
    if (vfs_resolve(path, &node) != 0)
        return -ENOENT;
    if (node.type == VFS_DIR)
        return -EISDIR;
    while (done < len) {
        usize n = len - done;
        int r;

        if (n > sizeof(tmp))
            n = sizeof(tmp);
        r = vfs_read(&node, tmp, n, (usize)pos + done);
        if (r < 0)
            return done ? (long)done : r;
        if (!r)
            break;
        if (copy_to_user((u8 *)buf + done, tmp, (usize)r) != 0)
            return done ? (long)done : -EFAULT;
        done += (usize)r;
        if ((usize)r < n)
            break;
    }
    return (long)done;
}

static long sys_pwrite64(int fd, const void *buf, usize len, long pos)
{
    char path[FS_PATH_MAX];
    struct vfs_node node;
    char tmp[512];
    usize done = 0;

    if (pos < 0)
        return -EINVAL;
    if (fs_fd_path(fd, path, sizeof(path)) != 0)
        return -EBADF;
    if (vfs_resolve(path, &node) != 0)
        return -ENOENT;
    if (node.type == VFS_DIR)
        return -EISDIR;
    while (done < len) {
        usize n = len - done;
        int r;

        if (n > sizeof(tmp))
            n = sizeof(tmp);
        if (copy_from_user(tmp, (const u8 *)buf + done, n) != 0)
            return done ? (long)done : -EFAULT;
        r = vfs_write(&node, tmp, n, (usize)pos + done);
        if (r < 0)
            return done ? (long)done : r;
        if (!r)
            break;
        done += (usize)r;
        if ((usize)r < n)
            break;
    }
    return (long)done;
}

static long sys_tkill(pid_t tid, int sig)
{
    struct task *t;

    if (tid <= 0 || sig < 0 || sig > 31)
        return -EINVAL;
    t = sched_find_task(tid);
    if (!t)
        return -ESRCH;
    if (!(t->flags & TF_USER) || t->pid <= 1 ||
        security_task_signal(t) != 0) {
        sched_put_task(t);
        return -EPERM;
    }
    sched_kill(t, sig);
    sched_put_task(t);
    return 0;
}

static long sys_pause(void)
{
    struct task *t = sched_current();

    if (!t)
        return -ESRCH;
    while (!(t->sig_pending & ~t->sig_blocked))
        sched_sleep_ms(10);
    return -EINTR;
}

static long sys_sigsuspend(const freax_u64 *umask)
{
    struct task *t = sched_current();
    freax_u64 mask;
    u32 saved;

    if (!t)
        return -ESRCH;
    if (!umask || copy_from_user(&mask, umask, sizeof(mask)) != 0)
        return -EFAULT;
    saved = t->sig_blocked;
    t->sig_blocked = (u32)mask;
    while (!(t->sig_pending & ~t->sig_blocked))
        sched_sleep_ms(10);
    t->sig_blocked = saved;
    return -EINTR;
}

static long sys_setresuid(freax_u32 ruid, freax_u32 euid, freax_u32 suid)
{
    struct task *t = sched_current();
    u32 val;

    if (!t)
        return -ESRCH;
    val = ruid != (freax_u32)-1 ? ruid : (euid != (freax_u32)-1 ? euid :
                                         suid);
    if (val == (freax_u32)-1)
        return 0;
    if (t->uid != 0 && val != t->uid)
        return -EPERM;
    t->uid = val;
    return 0;
}

static long sys_setresgid(freax_u32 rgid, freax_u32 egid, freax_u32 sgid)
{
    struct task *t = sched_current();
    u32 val;

    if (!t)
        return -ESRCH;
    val = rgid != (freax_u32)-1 ? rgid : (egid != (freax_u32)-1 ? egid :
                                         sgid);
    if (val == (freax_u32)-1)
        return 0;
    if (t->uid != 0 && val != t->gid)
        return -EPERM;
    t->gid = val;
    return 0;
}

static long sys_times(struct freax_tms *out)
{
    struct task *t = sched_current();
    struct freax_tms tms;
    u64 ms;

    if (!t)
        return -ESRCH;
    memset(&tms, 0, sizeof(tms));
    tms.utime = (freax_s64)t->ticks_used;
    if (out && copy_to_user(out, &tms, sizeof(tms)) != 0)
        return -EFAULT;
    ms = time_uptime_ms();
    return (long)(ms / 10ull);
}

static long sys_getcpu(freax_u32 *cpu, freax_u32 *node)
{
    freax_u32 id = percpu_cpu_id();

    if ((cpu && copy_to_user(cpu, &id, sizeof(id)) != 0) ||
        (node && copy_to_user(node, &(freax_u32){ 0 }, sizeof(freax_u32)) != 0))
        return -EFAULT;
    return 0;
}

static long sys_set_tid_address(freax_u64 *ptr)
{
    struct task *t = sched_current();

    if (!t)
        return -ESRCH;
    t->clear_child_tid = (u64)(uintptr_t)ptr;
    return t->pid;
}

static long sys_arch_prctl(int code, unsigned long addr)
{
    freax_u64 base;

    if (code == FX_ARCH_SET_FS)
        return sys_set_tls(addr);
    if (code == FX_ARCH_GET_FS) {
        base = read_msr(MSR_FS_BASE);
        if (copy_to_user((void *)(uintptr_t)addr, &base, sizeof(base)) != 0)
            return -EFAULT;
        return 0;
    }
    return -EINVAL;
}

static long sys_readv(int fd, const struct freax_iovec *iov, int count)
{
    struct freax_iovec vec[FX_IOV_MAX];
    long total = 0;

    if (count <= 0 || count > FX_IOV_MAX || !iov)
        return -EINVAL;
    if (copy_from_user(vec, iov, (usize)count * sizeof(vec[0])) != 0)
        return -EFAULT;
    for (int i = 0; i < count; i++) {
        long n;

        if (!vec[i].len)
            continue;
        if (vec[i].len > (1u << 20))
            return total ? total : -EINVAL;
        n = sys_read(fd, (void *)(uintptr_t)vec[i].base, (usize)vec[i].len);
        if (n < 0)
            return total ? total : n;
        total += n;
        if ((u64)n < vec[i].len)
            break;
    }
    return total;
}

static long sys_writev(int fd, const struct freax_iovec *iov, int count)
{
    struct freax_iovec vec[FX_IOV_MAX];
    long total = 0;

    if (count <= 0 || count > FX_IOV_MAX || !iov)
        return -EINVAL;
    if (copy_from_user(vec, iov, (usize)count * sizeof(vec[0])) != 0)
        return -EFAULT;
    for (int i = 0; i < count; i++) {
        long n;

        if (!vec[i].len)
            continue;
        if (vec[i].len > (1u << 20))
            return total ? total : -EINVAL;
        n = sys_write(fd, (const void *)(uintptr_t)vec[i].base,
                      (usize)vec[i].len);
        if (n < 0)
            return total ? total : n;
        total += n;
        if ((u64)n < vec[i].len)
            break;
    }
    return total;
}

static long sys_fchmod(int fd, u32 mode)
{
    char path[FS_PATH_MAX];

    if (fs_fd_path(fd, path, sizeof(path)) != 0)
        return -EBADF;
    return fs_chmod(path, mode);
}

static long sys_fchown(int fd, u32 uid, u32 gid)
{
    char path[FS_PATH_MAX];

    if (fs_fd_path(fd, path, sizeof(path)) != 0)
        return -EBADF;
    return fs_chown(path, uid, gid);
}

static long sys_dup3(int oldfd, int newfd, int flags)
{
    long r;

    if ((flags & ~0x80000) || oldfd == newfd)
        return -EINVAL;
    r = fs_dup2(oldfd, newfd);
    if (r >= 0 && (flags & 0x80000))
        (void)fs_fd_set_cloexec((int)r, 1);
    return r;
}

static long sys_pipe2(int *out, int flags)
{
    if (flags != 0)
        return -EINVAL;
    return sys_pipe(out);
}

static long sys_clock_getres(u32 clockid, struct freax_timespec *out)
{
    struct freax_timespec ts = { 0, 1000000 };

    if (clockid != FREAX_CLOCK_MONOTONIC && clockid != FREAX_CLOCK_REALTIME)
        return -EINVAL;
    if (out && copy_to_user(out, &ts, sizeof(ts)) != 0)
        return -EFAULT;
    return 0;
}

static long sys_clock_nanosleep(u32 clockid, int flags,
                                const struct freax_timespec *req,
                                struct freax_timespec *rem)
{
    struct freax_timespec ts;
    struct freax_timespec now;
    u64 target_ns;
    u64 now_ns;

    if (clockid != FREAX_CLOCK_MONOTONIC && clockid != FREAX_CLOCK_REALTIME)
        return -EINVAL;
    if (flags & ~FX_TIMER_ABSTIME)
        return -EINVAL;
    if (flags & FX_TIMER_ABSTIME) {
        if (!req || copy_from_user(&ts, req, sizeof(ts)) != 0)
            return req ? -EFAULT : -EINVAL;
        if (ts.sec < 0 || ts.nsec < 0 || ts.nsec >= 1000000000)
            return -EINVAL;
        sys_clock(clockid, &now);
        now_ns = (u64)now.sec * 1000000000ull + (u64)now.nsec;
        target_ns = (u64)ts.sec * 1000000000ull + (u64)ts.nsec;
        if (target_ns > now_ns)
            sched_sleep_ms((target_ns - now_ns + 999999ull) / 1000000ull);
        memset(&ts, 0, sizeof(ts));
        if (rem && copy_to_user(rem, &ts, sizeof(ts)) != 0)
            return -EFAULT;
        return 0;
    }
    return sys_nanosleep(req, rem);
}

static long sys_tgkill(pid_t tgid, pid_t tid, int sig)
{
    struct task *t;

    if (tgid <= 0 || tid <= 0 || sig < 0 || sig > 31)
        return -EINVAL;
    t = sched_find_task(tid);
    if (!t)
        return -ESRCH;
    if (t->tgid != tgid || !(t->flags & TF_USER) || t->pid <= 1) {
        sched_put_task(t);
        return -EPERM;
    }
    if (security_task_signal(t) != 0) {
        sched_put_task(t);
        return -EPERM;
    }
    sched_kill(t, sig);
    sched_put_task(t);
    return 0;
}

static long sys_getresuid(freax_u32 *ruid, freax_u32 *euid, freax_u32 *suid)
{
    struct task *t = sched_current();
    freax_u32 uid;

    if (!t)
        return -ESRCH;
    uid = (freax_u32)t->uid;
    if ((ruid && copy_to_user(ruid, &uid, sizeof(uid)) != 0) ||
        (euid && copy_to_user(euid, &uid, sizeof(uid)) != 0) ||
        (suid && copy_to_user(suid, &uid, sizeof(uid)) != 0))
        return -EFAULT;
    return 0;
}

static long sys_getresgid(freax_u32 *rgid, freax_u32 *egid, freax_u32 *sgid)
{
    struct task *t = sched_current();
    freax_u32 gid;

    if (!t)
        return -ESRCH;
    gid = (freax_u32)t->gid;
    if ((rgid && copy_to_user(rgid, &gid, sizeof(gid)) != 0) ||
        (egid && copy_to_user(egid, &gid, sizeof(gid)) != 0) ||
        (sgid && copy_to_user(sgid, &gid, sizeof(gid)) != 0))
        return -EFAULT;
    return 0;
}

static long sys_nanosleep(const struct freax_timespec *req,
                          struct freax_timespec *rem)
{
    struct freax_timespec ts;
    struct freax_timespec zero;
    u64 ms;

    if (!req)
        return -EINVAL;
    if (copy_from_user(&ts, req, sizeof(ts)) != 0)
        return -EFAULT;
    if (ts.sec < 0 || ts.nsec < 0 || ts.nsec >= 1000000000)
        return -EINVAL;
    ms = (u64)ts.sec * 1000ull + ((u64)ts.nsec + 999999ull) / 1000000ull;
    if (ms || ts.sec || ts.nsec)
        sched_sleep_ms(ms ? ms : 1);
    memset(&zero, 0, sizeof(zero));
    if (rem && copy_to_user(rem, &zero, sizeof(zero)) != 0)
        return -EFAULT;
    return 0;
}

static u64 rlimit_cur(struct task *t, int resource)
{
    if (resource == FX_RLIMIT_NOFILE)
        return t->rlimit_nofile;
    if (resource == FX_RLIMIT_NPROC)
        return t->rlimit_nproc;
    return t->rlimit_as;
}

static u64 rlimit_max(int resource)
{
    if (resource == FX_RLIMIT_NOFILE)
        return FS_MAX_FDS;
    return FX_RLIMIT_INFINITY;
}

static long rlimit_read(struct task *t, int resource, struct freax_rlimit *out)
{
    struct freax_rlimit rl;

    if (resource < 0 || resource > 15)
        return -EINVAL;
    if (!out)
        return -EFAULT;
    if (resource == FX_RLIMIT_NOFILE || resource == FX_RLIMIT_NPROC ||
        resource == FX_RLIMIT_AS) {
        rl.cur = rlimit_cur(t, resource);
        rl.max = resource == FX_RLIMIT_NOFILE ? t->rlimit_nofile_max :
                 rlimit_max(resource);
    } else if (resource == 3) { /* RLIMIT_STACK: matches 256-page stack VMA */
        rl.cur = 256ull * PAGE_SIZE;
        rl.max = rl.cur;
    } else {
        rl.cur = FX_RLIMIT_INFINITY;
        rl.max = FX_RLIMIT_INFINITY;
    }
    if (copy_to_user(out, &rl, sizeof(rl)) != 0)
        return -EFAULT;
    return 0;
}

static long rlimit_write(struct task *t, int resource,
                         const struct freax_rlimit *in)
{
    struct freax_rlimit rl;

    if (resource < 0 || resource > 15)
        return -EINVAL;
    if (resource != FX_RLIMIT_NOFILE && resource != FX_RLIMIT_NPROC &&
        resource != FX_RLIMIT_AS)
        return in ? 0 : -EFAULT;
    if (!in)
        return -EFAULT;
    if (copy_from_user(&rl, in, sizeof(rl)) != 0)
        return -EFAULT;
    if (resource == FX_RLIMIT_NOFILE) {
        if (!rl.cur || rl.cur > rl.max || rl.max > t->rlimit_nofile_max ||
            rl.max > FS_MAX_FDS)
            return -EINVAL;
        t->rlimit_nofile = (u32)rl.cur;
        t->rlimit_nofile_max = (u32)rl.max;
    } else if (resource == FX_RLIMIT_NPROC) {
        if (rl.cur > rl.max || rl.cur > rlimit_max(resource))
            return -EINVAL;
        t->rlimit_nproc = rl.cur;
    } else {
        if (rl.cur > rl.max || rl.cur > rlimit_max(resource))
            return -EINVAL;
        t->rlimit_as = rl.cur;
    }
    return 0;
}

static long sys_getrlimit(int resource, struct freax_rlimit *out)
{
    struct task *t = sched_current();

    if (!t)
        return -ESRCH;
    return rlimit_read(t, resource, out);
}

static long sys_setrlimit(int resource, const struct freax_rlimit *in)
{
    struct task *t = sched_current();

    if (!t)
        return -ESRCH;
    return rlimit_write(t, resource, in);
}

static bool rlimit_as_blocks(struct task *t, u64 add)
{
    u64 used;

    if (!t || !t->mm || t->rlimit_as == FX_RLIMIT_INFINITY)
        return false;
    used = (u64)mm_page_count(t->mm) * PAGE_SIZE;
    return add > t->rlimit_as || used > t->rlimit_as - add;
}

static long sys_prctl(int option, unsigned long arg2, unsigned long arg3,
                      unsigned long arg4, unsigned long arg5)
{
    struct task *t = sched_current();
    char name[TASK_NAME_LEN];
    long len;

    (void)arg3;
    (void)arg4;
    (void)arg5;
    if (!t)
        return -ESRCH;
    if (option == FX_PR_SET_NAME) {
        len = copy_user_string(name, (const char *)(uintptr_t)arg2);
        if (len < 0)
            return len;
        strlcpy(t->name, name, sizeof(t->name));
        return 0;
    }
    if (option == FX_PR_GET_NAME) {
        memset(name, 0, sizeof(name));
        strlcpy(name, t->name, sizeof(name));
        if (copy_to_user((void *)(uintptr_t)arg2, name, sizeof(name)) != 0)
            return -EFAULT;
        return 0;
    }
    return -EINVAL;
}

static long sys_getrusage(int who, struct freax_rusage *out)
{
    struct freax_rusage ru;
    struct task *t = sched_current();
    u64 usec;

    if (!t)
        return -ESRCH;
    if (who != 0 && who != -1)
        return -EINVAL;
    if (!out)
        return -EFAULT;
    memset(&ru, 0, sizeof(ru));
    usec = t->ticks_used * 1000ull;
    ru.utime_sec = (freax_s64)(usec / 1000000ull);
    ru.utime_usec = (freax_s64)(usec % 1000000ull);
    if (copy_to_user(out, &ru, sizeof(ru)) != 0)
        return -EFAULT;
    return 0;
}

static long sys_sigpending(freax_u64 *out)
{
    struct task *t = sched_current();
    freax_u64 mask;

    if (!t)
        return -ESRCH;
    if (!out)
        return -EFAULT;
    mask = (freax_u64)(t->sig_pending & t->sig_blocked);
    if (copy_to_user(out, &mask, sizeof(mask)) != 0)
        return -EFAULT;
    return 0;
}

static long sys_clock(u32 clockid, struct freax_timespec *out)
{
    u64 ns = time_uptime_ns();
    struct freax_timespec ts;

    if (clockid != FREAX_CLOCK_MONOTONIC && clockid != FREAX_CLOCK_REALTIME)
        return -EINVAL;
    if (clockid == FREAX_CLOCK_REALTIME) {
        u64 wall = time_wall_unix();

        ns = wall * 1000000000ull + ns % 1000000000ull;
    }
    ts.sec = (freax_s64)(ns / 1000000000ull);
    ts.nsec = (freax_s64)(ns % 1000000000ull);
    if (out && copy_to_user(out, &ts, sizeof(ts)) != 0)
        return -EFAULT;
    return 0;
}

static long sys_sleep(const struct freax_timespec *req, struct freax_timespec *rem)
{
    struct freax_timespec ts;
    u64 ms;
    u64 start;

    if (!req)
        return -EINVAL;
    if (copy_from_user(&ts, req, sizeof(ts)) != 0)
        return -EFAULT;
    if (ts.sec < 0 || ts.nsec < 0 || ts.nsec >= 1000000000)
        return -EINVAL;
    ms = (u64)ts.sec * 1000ull + (u64)(ts.nsec / 1000000);
    if (ms == 0)
        ms = 1;
    start = time_uptime_ms();
    sched_sleep_ms(ms);
    if (rem) {
        struct freax_timespec zero = { 0, 0 };

        (void)start;
        if (copy_to_user(rem, &zero, sizeof(zero)) != 0)
            return -EFAULT;
    }
    return 0;
}

static long sys_wait4(pid_t pid, int *status, int options)
{
    struct task *t = sched_current();
    int code = 0;
    int ret;

    if (!t)
        return -ESRCH;
    if (status && !user_range_ok((u64)(uintptr_t)status, sizeof(int)))
        return -EFAULT;
    if (options & ~FX_WNOHANG)
        return -EINVAL;
    if (pid > 0 && !pidns_lookup_global(t->pid_ns, pid, &pid))
        return -ECHILD;
    ret = (options & FX_WNOHANG) ? sched_wait_nowait(pid, &code) : sched_wait(pid, &code);
    if (ret < 0)
        return ret;
    if (status && copy_to_user(status, &code, sizeof(code)) != 0)
        return -EFAULT;
    return ret;
}

static long sys_pipe(int *out)
{
    int fds[2];
    int ret;

    if (!out || !user_range_ok((u64)(uintptr_t)out, sizeof(fds)))
        return -EFAULT;
    ret = fs_pipe(fds);
    if (ret < 0)
        return ret;
    if (copy_to_user(out, fds, sizeof(fds)) != 0)
        return -EFAULT;
    return 0;
}

static long sys_dup2(int oldfd, int newfd)
{
    return fs_dup2(oldfd, newfd);
}

static int tty_peek(void)
{
    int c = keyboard_peek();

    if (c >= 0)
        return c;
    return serial_peek();
}

static long sys_peek(int fd)
{
    /* While a graphical shell holds the framebuffer, keyboard/serial input
     * belongs to that desktop session; a parent CLI shell must not steal
     * Ctrl+C from GUI clients while it waits for them. */
    if (fd == 0 && !fs_fd_redirected(0) && !console_fb_is_held())
        return tty_peek();
    return -1;
}

static long sys_poll(int fd)
{
    if (fd == 0 && !fs_fd_redirected(0))
        return (keyboard_has_data() || serial_has_data()) ? 1 : 0;
    return fs_poll(fd);
}

static long sys_getuid(void)
{
    struct task *t = sched_current();

    return t ? (long)t->uid : 0;
}

static long sys_getgid(void)
{
    struct task *t = sched_current();

    return t ? (long)t->gid : 0;
}

static long sys_geteuid(void)
{
    return sys_getuid();
}

static long sys_getegid(void)
{
    return sys_getgid();
}

static long sys_setuid(u32 uid)
{
    struct task *t = sched_current();

    if (!t)
        return -ESRCH;
    if (t->uid != 0)
        return -EPERM;
    t->uid = uid;
    if (uid != 0)
        t->capabilities = 0;
    audit_log("setuid %u", uid);
    return 0;
}

static long sys_setgid(u32 gid)
{
    struct task *t = sched_current();

    if (!t)
        return -ESRCH;
    if (t->uid != 0)
        return -EPERM;
    t->gid = gid;
    audit_log("setgid %u", gid);
    return 0;
}

static long sys_cgroup(int op, u64 value)
{
    struct task *t = sched_current();

    if (!t || !t->mm)
        return -EINVAL;
    if (op == 0) {
        if (value > 1048576ull)
            return -EINVAL;
        mm_set_max_pages(t->mm, value * 256ull);
        return 0;
    }
    if (op == 1)
        return (long)mm_page_count(t->mm);
    if (op == 2)
        return (long)t->mm->max_pages;
    if (op == 3) {
        if (value > 100)
            return -EINVAL;
        if (!t->quota_period_ms)
            t->quota_period_ms = 100;
        t->cpu_quota_pct = (u32)value;
        t->quota_start_ms = 0;
        t->quota_used_ms = 0;
        return 0;
    }
    if (op == 4)
        return (long)t->cpu_quota_pct;
    if (op == 5)
        return (long)t->quota_throttles;
    if (op == 6) {
        if (value > 4096)
            return -EINVAL;
        t->cgroup_pids_max = (u32)value;
        return 0;
    }
    if (op == 7)
        return (long)t->cgroup_pids_max;
    if (op == 8) {
        if (value == 0xffffffffull) {
            t->cgroup_id = 0;
        } else {
            t->cgroup_id = value ? (u32)value : (u32)t->pid;
        }
        return (long)t->cgroup_id;
    }
    if (op == 9)
        return (long)sched_cgroup_task_count(t->cgroup_id);
    return -EINVAL;
}

static long sys_netfilter(int op, const struct freax_netfilter_rule *urule)
{
    struct freax_netfilter_rule rule;

    if (op == 0) {
        if (!urule)
            return -EINVAL;
        if (copy_from_user(&rule, urule, sizeof(rule)) != 0)
            return -EFAULT;
        return nf_add_rule(&rule);
    }
    if (op == 1) {
        nf_clear();
        return 0;
    }
    if (op == 2)
        return (long)nf_rule_count();
    return -EINVAL;
}

static long sys_input(struct freax_input_event *out)
{
    struct freax_input_event ev;
    struct usbmouse_report mr;
    bool has_raw;

    if (!out)
        return -EINVAL;
    memset(&ev, 0, sizeof(ev));
    has_raw = keyboard_raw_has_data();
    if (usbmouse_poll(&mr) != 1 && psmouse_poll(&mr) != 1) {
        memset(&mr, 0, sizeof(mr));
        if (!keyboard_has_data() && !has_raw)
            return 0;
    }
    if (mr.len) {
        ev.type = FX_INPUT_MOUSE;
        ev.seq = mr.seq;
        ev.dx = mr.dx;
        ev.dy = mr.dy;
        ev.wheel = mr.wheel;
        ev.buttons = mr.buttons;
        return copy_to_user(out, &ev, sizeof(ev)) == 0 ? 1 : -EFAULT;
    }
    if (has_raw) {
        u32 code = 0;
        int down = 0;

        if (keyboard_raw_pop(&code, &down) == 0) {
            ev.type = FX_INPUT_RAWKEY;
            ev.key = code;
            ev.buttons = down ? 1u : 0u;
            return copy_to_user(out, &ev, sizeof(ev)) == 0 ? 1 : -EFAULT;
        }
    }
    if (!mr.len && keyboard_has_data()) {
        int c = keyboard_getchar();

        if (c < 0)
            return 0;
        ev.type = FX_INPUT_KEY;
        ev.key = (u32)c;
        return copy_to_user(out, &ev, sizeof(ev)) == 0 ? 1 : -EFAULT;
    }
    return 0;
}

static long sys_audit(char *ubuf, usize cap)
{
    u32 total = audit_count();
    u32 start = total > 32 ? total - 32 : 0;
    usize used = 0;
    char line[160];

    if (!ubuf)
        return -EINVAL;
    for (u32 i = start; i < total; i++) {
        struct audit_entry e;
        int n;

        if (audit_read(i, &e) != 0)
            continue;
        n = snprintf(line, sizeof(line), "[%u] pid=%u uid=%u %s\n", i, e.pid,
                     e.uid, e.text);
        if (n <= 0)
            continue;
        if (used + (usize)n >= cap)
            break;
        if (copy_to_user(ubuf + used, line, (usize)n) != 0)
            return -EFAULT;
        used += (usize)n;
    }
    return (long)used;
}

static long sys_init_module(const void *uimage, usize len, const char *uname)
{
    char name[MODULE_NAME_MAX];
    void *image;
    long ret;

    if (!sched_current() ||
        !(sched_current()->capabilities & FREAX_CAP_SYS_MODULE))
        return -EPERM;
    if (!uimage || !len || len > MODULE_IMAGE_MAX)
        return -EINVAL;
    if (!uname)
        return -EINVAL;
    ret = copy_user_str(uname, name, sizeof(name));
    if (ret != 0)
        return ret;
    image = kmalloc(len);
    if (!image)
        return -ENOMEM;
    if (copy_from_user(image, uimage, len) != 0) {
        kfree(image);
        return -EFAULT;
    }
    ret = module_load(name, image, len);
    kfree(image);
    return ret;
}

static long sys_delete_module(const char *uname)
{
    char name[MODULE_NAME_MAX];
    long ret;

    if (!sched_current() ||
        !(sched_current()->capabilities & FREAX_CAP_SYS_MODULE))
        return -EPERM;
    if (!uname)
        return -EINVAL;
    ret = copy_user_str(uname, name, sizeof(name));
    if (ret != 0)
        return ret;
    return module_unload(name);
}

static long sys_restrict(const u16 *unumbers, usize count)
{
    struct task *task = sched_current();
    u16 numbers[128];
    u64 allowed[TASK_SYSCALL_WORDS] = { 0 };

    if (!task || !(task->flags & TF_USER) || !unumbers || !count ||
        count > sizeof(numbers) / sizeof(numbers[0]))
        return -EINVAL;
    if (copy_from_user(numbers, unumbers, count * sizeof(numbers[0])) != 0)
        return -EFAULT;
    for (usize i = 0; i < count; i++) {
        u32 nr = numbers[i];

        if (nr >= TASK_SYSCALL_WORDS * 64)
            return -EINVAL;
        allowed[nr / 64] |= 1ull << (nr % 64);
    }
    if (!(allowed[FX_exit / 64] & (1ull << (FX_exit % 64))))
        return -EINVAL;
    if (task->syscall_restricted) {
        for (usize i = 0; i < TASK_SYSCALL_WORDS; i++)
            if (allowed[i] & ~task->syscall_allowed[i])
                return -EPERM;
    }
    memcpy(task->syscall_allowed, allowed, sizeof(allowed));
    task->syscall_restricted = true;
    audit_log("syscall allowlist installed pid=%d count=%lu", task->pid,
              (unsigned long)count);
    return 0;
}

static long sys_capget(void)
{
    struct task *task = sched_current();

    return task ? (long)task->capabilities : -ESRCH;
}

static long sys_capdrop(u64 mask)
{
    struct task *task = sched_current();

    if (!task || !(task->flags & TF_USER))
        return -ESRCH;
    if (mask & ~task->capabilities)
        return -EPERM;
    task->capabilities &= ~mask;
    audit_log("capabilities dropped pid=%d mask=%lx", task->pid,
              (unsigned long)mask);
    return 0;
}

static long sys_unshare(long flags)
{
    struct task *t = sched_current();

    if (!t)
        return -ESRCH;
    if (flags & ~(FX_CLONE_NEWPID | FX_CLONE_NEWNS))
        return -EINVAL;
    if ((flags & FX_CLONE_NEWPID) && t->child_ns)
        return -EBUSY;
    if (flags & FX_CLONE_NEWPID) {
        t->child_ns = pidns_create(t->pid_ns);
        if (!t->child_ns)
            return -ENOSPC;
    }
    if (flags & FX_CLONE_NEWNS) {
        struct mnt_ns *ns = mnt_ns_copy(t->mnt_ns);

        if (!ns)
            return -ENOMEM;
        mnt_ns_put(t->mnt_ns);
        t->mnt_ns = ns;
    }
    return 0;
}

static long sys_epoll_wait_user(int ep, struct freax_epoll_event *user,
                                int maxevents, int timeout_ms)
{
    struct fx_epoll_event ev[32];
    int n;

    if (maxevents <= 0 || maxevents > (int)ARRAY_SIZE(ev))
        return -EINVAL;
    if (!user_range_writable((u64)(uintptr_t)user,
                             (usize)maxevents * sizeof(*user)))
        return -EFAULT;
    n = fx_epoll_wait(ep, ev, maxevents, timeout_ms);
    if (n <= 0)
        return n;
    for (int i = 0; i < n; i++) {
        struct freax_epoll_event out;

        out.events = ev[i].events;
        out.pad = 0;
        out.data = ev[i].data;
        if (copy_to_user(user + i, &out, sizeof(out)) != 0)
            return -EFAULT;
    }
    return n;
}

static long sys_getpid(void)
{
    struct task *t = sched_current();

    if (!t)
        return -ESRCH;
    return (long)pidns_to_local(t->pid_ns, t->tgid);
}

static long sys_gettid(void)
{
    struct task *t = sched_current();

    if (!t)
        return -ESRCH;
    return (long)pidns_to_local(t->pid_ns, t->pid);
}

static struct task *task_for_pid(pid_t pid)
{
    struct task *self = sched_current();
    pid_t global;

    if (!self)
        return NULL;
    if (pid == 0)
        return sched_find_task(self->pid);
    if (!pidns_lookup_global(self->pid_ns, pid, &global))
        return NULL;
    return sched_find_task(global);
}

static long sys_setpgid(pid_t pid, pid_t pgid)
{
    struct task *self = sched_current();
    struct task *target;
    pid_t global = 0;
    long ret = 0;

    if (!self)
        return -ESRCH;
    target = task_for_pid(pid);
    if (!target)
        return -ESRCH;
    if (target != self && target->ppid != self->pid) {
        sched_put_task(target);
        return -EPERM;
    }
    if (!pgid)
        pgid = pid ? pid : target->pid;
    if (!pidns_lookup_global(self->pid_ns, pgid, &global)) {
        sched_put_task(target);
        return -ESRCH;
    }
    if (target->sid != self->sid) {
        sched_put_task(target);
        return -EPERM;
    }
    target->pgid = global;
    sched_put_task(target);
    return ret;
}

static long sys_getpgid(pid_t pid)
{
    struct task *target = task_for_pid(pid);
    long ret;

    if (!target)
        return -ESRCH;
    ret = (long)pidns_to_local(target->pid_ns, target->pgid);
    sched_put_task(target);
    return ret;
}

static long sys_setsid(void)
{
    struct task *t = sched_current();

    if (!t)
        return -ESRCH;
    if (t->pgid == t->pid)
        return -EPERM;
    t->sid = t->pid;
    t->pgid = t->pid;
    return (long)pidns_to_local(t->pid_ns, t->sid);
}

static long sys_getsid(pid_t pid)
{
    struct task *target = task_for_pid(pid);
    long ret;

    if (!target)
        return -ESRCH;
    ret = (long)pidns_to_local(target->pid_ns, target->sid);
    sched_put_task(target);
    return ret;
}

static long sys_waitid(int idtype, pid_t id, struct freax_siginfo *info, int options)
{
    struct task *t = sched_current();
    struct freax_siginfo result;
    int status = 0;
    int ret;
    pid_t pid;

    if (!t)
        return -ESRCH;
    if (info && !user_range_writable((u64)(uintptr_t)info, sizeof(result)))
        return -EFAULT;
    if (options & ~FX_WNOHANG)
        return -EINVAL;
    if (idtype == FX_P_ALL)
        pid = -1;
    else if (idtype == FX_P_PID)
        pid = id;
    else
        return -EINVAL;
    ret = (options & FX_WNOHANG) ? sched_wait_nowait(pid, &status) :
          sched_wait(pid, &status);
    if (ret == -ECHILD)
        return ret;
    memset(&result, 0, sizeof(result));
    if (ret > 0) {
        result.signo = FX_SIGCHLD;
        result.code = 1;
        result.pid = ret;
        result.status = (u32)status;
    }
    if (info && copy_to_user(info, &result, sizeof(result)) != 0)
        return -EFAULT;
    return 0;
}

static long sys_yield(void)
{
    sched_yield();
    return 0;
}

static long sys_unix_bind_user(int fd, const char *upath)
{
    char kbuf[FS_PATH_MAX];
    long ret = copy_user_string(kbuf, upath);

    return ret ? ret : sys_unix_bind(fd, kbuf);
}

static long sys_unix_connect_user(int fd, const char *upath)
{
    char kbuf[FS_PATH_MAX];
    long ret = copy_user_string(kbuf, upath);

    return ret ? ret : sys_unix_connect(fd, kbuf);
}

static long sys_unix_unlink_user(const char *upath)
{
    char kbuf[FS_PATH_MAX];
    long ret = copy_user_string(kbuf, upath);

    return ret ? ret : sys_unix_unlink(kbuf);
}

static long sys_shm_open_user(const char *uname, int flags)
{
    char kbuf[FS_PATH_MAX];
    long ret = copy_user_string(kbuf, uname);

    return ret ? ret : sys_shm_open(kbuf, flags);
}

static long sys_shm_unlink_user(const char *uname)
{
    char kbuf[FS_PATH_MAX];
    long ret = copy_user_string(kbuf, uname);

    return ret ? ret : sys_shm_unlink(kbuf);
}

static long sys_sem_open_user(const char *uname, int initial)
{
    char kbuf[FS_PATH_MAX];
    long ret = copy_user_string(kbuf, uname);

    return ret ? ret : sys_sem_open(kbuf, initial);
}

static long sys_sem_unlink_user(const char *uname)
{
    char kbuf[FS_PATH_MAX];
    long ret = copy_user_string(kbuf, uname);

    return ret ? ret : sys_sem_unlink(kbuf);
}

struct linux_abi_stat {
    u64 st_dev;
    u64 st_ino;
    u64 st_nlink;
    u32 st_mode;
    u32 st_uid;
    u32 st_gid;
    u32 __pad0;
    u64 st_rdev;
    s64 st_size;
    s64 st_blksize;
    s64 st_blocks;
    s64 st_atime;
    s64 st_atime_nsec;
    s64 st_mtime;
    s64 st_mtime_nsec;
    s64 st_ctime;
    s64 st_ctime_nsec;
    s64 reserved[3];
};

static void linux_from_freax_stat(const struct freax_stat *st,
                                  struct linux_abi_stat *out)
{
    memset(out, 0, sizeof(*out));
    out->st_dev = 1;
    out->st_ino = st->ino;
    out->st_nlink = st->nlink ? st->nlink : 1;
    {
        u32 fmt = 0100000u; /* S_IFREG */

        if (st->type == 1)
            fmt = 0040000u; /* S_IFDIR */
        else if (st->type == 2)
            fmt = 0120000u; /* S_IFLNK */
        out->st_mode = (st->mode & 07777u) | fmt;
    }
    out->st_uid = st->uid;
    out->st_gid = st->gid;
    out->st_rdev = 0;
    out->st_size = (s64)st->size;
    out->st_blksize = 4096;
    out->st_blocks = (s64)((st->size + 511) / 512);
    out->st_atime = (s64)st->atime;
    out->st_mtime = (s64)st->mtime;
    out->st_ctime = (s64)st->ctime;
}

static u64 linux_path_ino(const char *path)
{
    u64 h = 1469598103934665603ull;

    for (const char *p = path; p && *p; p++) {
        h ^= (u8)*p;
        h *= 1099511628211ull;
    }
    return h ? h : 1;
}

static void linux_stat_identity(struct linux_abi_stat *out, const char *path)
{
    if (!out)
        return;
    out->st_dev = 1;
    if (!out->st_ino)
        out->st_ino = linux_path_ino(path);
}

static void linux_drm_stat_override(const char *path, struct linux_abi_stat *lst)
{
    if (!path || !lst || strcmp(path, "/dev/dri/renderD128"))
        return;
    lst->st_dev = 1;
    lst->st_ino = 0xd0000128ull;
    lst->st_nlink = 1;
    lst->st_mode = 0020666u; /* S_IFCHR 0666 */
    lst->st_rdev = ((u64)226u << 8) | 128u;
    lst->st_blksize = 4096;
}

static long linux_fstat_fd_call(int fd, void *uout)
{
    struct linux_abi_stat lst;
    struct freax_stat kst;
    char path[FS_PATH_MAX];
    void *obj = NULL;
    u32 itype = 0;
    usize pending = 0;

    if (fd < 0 || !uout)
        return -EBADF;
    memset(&lst, 0, sizeof(lst));
    if (sys_socket_handle((long)fd)) {
        lst.st_dev = 1;
        lst.st_ino = 0x90000000ull + (u64)(u32)fd;
        lst.st_nlink = 1;
        lst.st_mode = 0140600u; /* S_IFSOCK */
        lst.st_blksize = 4096;
        return copy_to_user(uout, &lst, sizeof(lst)) == 0 ? 0 : -EFAULT;
    }
    if (fd < 3 && !fs_fd_redirected(fd)) {
        lst.st_dev = 1;
        lst.st_ino = 0x80000000ull + (u64)fd;
        lst.st_nlink = 1;
        lst.st_mode = 0020620u; /* S_IFCHR tty */
        lst.st_rdev = 0x8800ull + (u64)fd;
        lst.st_blksize = 4096;
        return copy_to_user(uout, &lst, sizeof(lst)) == 0 ? 0 : -EFAULT;
    }
    if (fs_fd_ipc(fd, &obj, &itype, NULL) == 0) {
        lst.st_dev = 1;
        lst.st_ino = 0xa0000000ull + (u64)(u32)fd;
        lst.st_nlink = 1;
        lst.st_mode = (itype == FX_IPC_UNIX ? 0140600u : 0010600u);
        lst.st_blksize = 4096;
        return copy_to_user(uout, &lst, sizeof(lst)) == 0 ? 0 : -EFAULT;
    }
    if (fs_fd_pipe_pending_count(fd, &pending)) {
        lst.st_dev = 1;
        lst.st_ino = 0xb0000000ull + (u64)(u32)fd;
        lst.st_nlink = 1;
        lst.st_mode = 0010600u; /* S_IFIFO */
        lst.st_size = (s64)pending;
        lst.st_blksize = 4096;
        lst.st_blocks = (s64)((pending + 511) / 512);
        return copy_to_user(uout, &lst, sizeof(lst)) == 0 ? 0 : -EFAULT;
    }
    if (fs_fd_path(fd, path, sizeof(path)) != 0)
        return -EBADF;
    if (fs_stat_ex(path, &kst) != 0)
        return -ENOENT;
    linux_from_freax_stat(&kst, &lst);
    linux_stat_identity(&lst, path);
    linux_drm_stat_override(path, &lst);
    return copy_to_user(uout, &lst, sizeof(lst)) == 0 ? 0 : -EFAULT;
}

static long linux_stat_path_compat(int dirfd, const char *path,
                                   struct linux_abi_stat *out)
{
    char upath[FS_PATH_MAX];
    char base[FS_PATH_MAX];
    char full[FS_PATH_MAX];
    struct freax_stat kst;
    struct linux_abi_stat lst;
    int ret;

    if (!out || !path)
        return -EINVAL;
    ret = copy_path(path, upath, sizeof(upath));
    if (ret)
        return ret;
    if (upath[0] == '/')
        strlcpy(full, upath, sizeof(full));
    else {
        ret = dirfd_base(sched_current(), dirfd, base, sizeof(base));
        if (ret)
            return ret;
        if (snprintf(full, sizeof(full), "%s/%s", base, upath) <= 0)
            return -ENAMETOOLONG;
    }
    if (fs_stat_ex(full, &kst) != 0)
        return -ENOENT;
    linux_from_freax_stat(&kst, &lst);
    linux_stat_identity(&lst, full);
    linux_drm_stat_override(full, &lst);
    return copy_to_user(out, &lst, sizeof(lst)) == 0 ? 0 : -EFAULT;
}

struct linux_statx_timestamp {
    s64 tv_sec;
    u32 tv_nsec;
    s32 reserved;
};

struct linux_statx {
    u32 stx_mask;
    u32 stx_blksize;
    u64 stx_attributes;
    u32 stx_nlink;
    u32 stx_uid;
    u32 stx_gid;
    u16 stx_mode;
    u16 spare0;
    u64 stx_ino;
    u64 stx_size;
    u64 stx_blocks;
    u64 stx_attributes_mask;
    struct linux_statx_timestamp stx_atime;
    struct linux_statx_timestamp stx_btime;
    struct linux_statx_timestamp stx_ctime;
    struct linux_statx_timestamp stx_mtime;
    u32 stx_rdev_major;
    u32 stx_rdev_minor;
    u32 stx_dev_major;
    u32 stx_dev_minor;
    u64 stx_mnt_id;
    u32 stx_dio_mem_align;
    u32 stx_dio_offset_align;
    u64 stx_subvol;
    u32 stx_atomic_write_unit_min;
    u32 stx_atomic_write_unit_max;
    u32 stx_atomic_write_segments_max;
    u32 stx_dio_read_offset_align;
    u32 stx_atomic_write_unit_max_opt;
    u32 spare2;
    u64 spare3[8];
};
_Static_assert(sizeof(struct linux_statx) == 256, "linux statx layout");

static long linux_statx_call(int dirfd, const char *path, int flags,
                             u32 mask, struct linux_statx *out)
{
    char upath[FS_PATH_MAX];
    char base[FS_PATH_MAX];
    char full[FS_PATH_MAX];
    struct freax_stat kst;
    struct linux_abi_stat lst;
    struct linux_statx sx;
    int ret;

    if (!out)
        return -EINVAL;
    ret = copy_path(path, upath, sizeof(upath));
    if (ret)
        return ret;
    if (!upath[0] && (flags & 0x1000)) { /* AT_EMPTY_PATH */
        if (fs_fd_path(dirfd, full, sizeof(full)) != 0)
            return -EBADF;
    } else if (upath[0] == '/') {
        strlcpy(full, upath, sizeof(full));
    } else {
        ret = dirfd_base(sched_current(), dirfd, base, sizeof(base));
        if (ret)
            return ret;
        if (snprintf(full, sizeof(full), "%s/%s", base, upath) <= 0)
            return -ENAMETOOLONG;
    }
    if (fs_stat_ex(full, &kst) != 0)
        return -ENOENT;
    linux_from_freax_stat(&kst, &lst);
    linux_stat_identity(&lst, full);
    memset(&sx, 0, sizeof(sx));
    sx.stx_mask = 0x7ffu & (mask ? mask : 0x7ffu);
    if (!sx.stx_mask)
        sx.stx_mask = 0x7ffu;
    sx.stx_blksize = (u32)lst.st_blksize;
    sx.stx_nlink = (u32)lst.st_nlink;
    sx.stx_uid = lst.st_uid;
    sx.stx_gid = lst.st_gid;
    sx.stx_mode = (u16)lst.st_mode;
    sx.stx_ino = lst.st_ino;
    sx.stx_size = (u64)lst.st_size;
    sx.stx_blocks = (u64)lst.st_blocks;
    sx.stx_atime.tv_sec = lst.st_atime;
    sx.stx_atime.tv_nsec = (u32)lst.st_atime_nsec;
    sx.stx_btime.tv_sec = lst.st_ctime;
    sx.stx_ctime.tv_sec = lst.st_ctime;
    sx.stx_ctime.tv_nsec = (u32)lst.st_ctime_nsec;
    sx.stx_mtime.tv_sec = lst.st_mtime;
    sx.stx_mtime.tv_nsec = (u32)lst.st_mtime_nsec;
    return copy_to_user(out, &sx, sizeof(sx)) == 0 ? 0 : -EFAULT;
}

struct linux_rusage {
    s64 utime_sec;
    s64 utime_usec;
    s64 stime_sec;
    s64 stime_usec;
    s64 ru_maxrss;
    s64 ru_ixrss;
    s64 ru_idrss;
    s64 ru_isrss;
    s64 ru_minflt;
    s64 ru_majflt;
    s64 ru_nswap;
    s64 ru_inblock;
    s64 ru_oublock;
    s64 ru_msgsnd;
    s64 ru_msgrcv;
    s64 ru_nsignals;
    s64 ru_nvcsw;
    s64 ru_nivcsw;
};

static long linux_getrusage_call(int who, void *out)
{
    struct freax_rusage fr;
    struct linux_rusage lr;
    struct task *t = sched_current();

    if (!t)
        return -ESRCH;
    if (who != 0 && who != -1)
        return -EINVAL;
    if (!out)
        return -EFAULT;
    memset(&fr, 0, sizeof(fr));
    {
        u64 usec = t->ticks_used * 1000ull;

        fr.utime_sec = (freax_s64)(usec / 1000000ull);
        fr.utime_usec = (freax_s64)(usec % 1000000ull);
    }
    memset(&lr, 0, sizeof(lr));
    lr.utime_sec = fr.utime_sec;
    lr.utime_usec = fr.utime_usec;
    lr.stime_sec = fr.stime_sec;
    lr.stime_usec = fr.stime_usec;
    lr.ru_maxrss = fr.maxrss;
    lr.ru_minflt = fr.minflt;
    lr.ru_majflt = fr.majflt;
    lr.ru_nswap = fr.nswap;
    lr.ru_inblock = fr.inblock;
    lr.ru_oublock = fr.oublock;
    lr.ru_msgsnd = fr.msgsnd;
    lr.ru_msgrcv = fr.msgrcv;
    lr.ru_nsignals = fr.nsignals;
    lr.ru_nvcsw = fr.nvcsw;
    lr.ru_nivcsw = fr.nivcsw;
    return copy_to_user(out, &lr, sizeof(lr)) == 0 ? 0 : -EFAULT;
}

/* ------------------------------------------------------------------ */
/* Linux x86-64 ABI syscall translation helpers                       */
/* ------------------------------------------------------------------ */

#define LX_AF_UNIX          1
#define LX_AF_INET          2
#define LX_SOCK_STREAM      1
#define LX_SOCK_DGRAM       2
#define LX_SOCK_SEQPACKET   5
#define LX_SOCK_NONBLOCK    0x800
#define LX_SOCK_CLOEXEC     0x80000
#define LX_IPPROTO_TCP      6
#define LX_IPPROTO_UDP      17
#define LX_EAFNOSUPPORT     97
#define LX_EPROTONOSUPPORT  93
#define LX_ESOCKTNOSUPPORT  94
#define LX_ENOTSOCK         88

#define LX_SOL_SOCKET       1
#define LX_SO_REUSEADDR     2
#define LX_SO_TYPE          3
#define LX_SO_ERROR         4
#define LX_SO_DONTROUTE     5
#define LX_SO_BROADCAST     6
#define LX_SO_SNDBUF        7
#define LX_SO_RCVBUF        8
#define LX_SO_KEEPALIVE     9
#define LX_SO_PRIORITY      12
#define LX_SO_LINGER        13
#define LX_SO_REUSEPORT     15
#define LX_SO_PASSCRED      16
#define LX_SO_PEERCRED      17
#define LX_SO_RCVLOWAT      18
#define LX_SO_SNDLOWAT      19
#define LX_SO_RCVTIMEO      20
#define LX_SO_SNDTIMEO      21

#define LX_O_NONBLOCK       0x800
#define LX_O_CLOEXEC        0x80000
#define LX_EFD_SEMAPHORE    0x1
#define LX_EFD_NONBLOCK     0x800
#define LX_EFD_CLOEXEC      0x80000
#define LX_TFD_NONBLOCK     0x800
#define LX_TFD_CLOEXEC      0x80000

/* Linux network interface ioctls (asm-generic/ioctls.h). */
#define LX_SIOCGIFNAME      0x8910
#define LX_SIOCGIFCONF      0x8912
#define LX_SIOCGIFFLAGS     0x8913
#define LX_SIOCGIFADDR      0x8915
#define LX_SIOCGIFDSTADDR   0x8917
#define LX_SIOCGIFBRDADDR   0x8919
#define LX_SIOCGIFNETMASK   0x891b
#define LX_SIOCGIFMETRIC    0x891d
#define LX_SIOCGIFMTU       0x8921
#define LX_SIOCGIFHWADDR    0x8927
#define LX_SIOCGIFINDEX     0x8933
#define LX_SIOCGIFTXQLEN    0x8942
#define LX_SIOCGIFMAP       0x8970

#define LX_IFF_UP           0x0001u
#define LX_IFF_BROADCAST    0x0002u
#define LX_IFF_LOOPBACK     0x0008u
#define LX_IFF_RUNNING      0x0040u
#define LX_IFF_MULTICAST    0x1000u
#define LX_ARPHRD_ETHER     1u
#define LX_ARPHRD_LOOPBACK  772u

#define LX_TCGETS           0x5401
#define LX_TCSETS           0x5402
#define LX_TCSETSW          0x5403
#define LX_TCSETSF          0x5404
#define LX_TCSBRK           0x5409
#define LX_TIOCSCTTY        0x540E
#define LX_TIOCGPGRP        0x540F
#define LX_TIOCSPGRP        0x5410
#define LX_TIOCGWINSZ       0x5413
#define LX_TIOCSWINSZ       0x5414
#define LX_FIONREAD         0x541B
#define LX_FIONBIO          0x5421
#define LX_TCSBRKP          0x5425
#define LX_TCGETS2          0x802C542A
#define LX_TCSETS2          0x402C542B
#define LX_TCSETSW2         0x402C542C
#define LX_TCSETSF2         0x402C542D

#define LX_SA_ONSTACK       0x08000000ull

#define LX_ICANON           0x2u
#define LX_ICRNL            0x100u
#define LX_IXON             0x400u
#define LX_OPOST            0x1u
#define LX_ONLCR            0x4u
#define LX_CS8              0x30u
#define LX_CREAD            0x80u
#define LX_CLOCAL           0x800u
#define LX_B38400           0x0000000Fu
#define LX_ISIG             0x1u
#define LX_ECHO             0x8u
#define LX_IEXTEN           0x8000u

struct linux_sockaddr_in {
    u16 sin_family;
    u16 sin_port;
    u32 sin_addr;
    u8 sin_zero[8];
};
_Static_assert(sizeof(struct linux_sockaddr_in) == 16,
               "linux sockaddr_in layout");

struct linux_sockaddr_un {
    u16 sun_family;
    char sun_path[108];
};
_Static_assert(sizeof(struct linux_sockaddr_un) == 110,
               "linux sockaddr_un layout");

struct linux_pollfd {
    s32 fd;
    short events;
    short revents;
};
_Static_assert(sizeof(struct linux_pollfd) == 8, "linux pollfd layout");

struct linux_sigaction {
    u64 handler;
    u64 flags;
    u64 restorer;
    u64 mask;
};
_Static_assert(sizeof(struct linux_sigaction) == 32,
               "linux sigaction layout");

struct linux_stack {
    u64 sp;
    s32 flags;
    s32 pad;
    u64 size;
};
_Static_assert(sizeof(struct linux_stack) == 24, "linux stack_t layout");

struct linux_sysinfo {
    s64 uptime;
    u64 loads[3];
    u64 totalram;
    u64 freeram;
    u64 sharedram;
    u64 bufferram;
    u64 totalswap;
    u64 freeswap;
    u16 procs;
    u16 pad;
    u64 totalhigh;
    u64 freehigh;
    u32 mem_unit;
};
_Static_assert(sizeof(struct linux_sysinfo) == 112,
               "linux sysinfo layout");

#define LINUX_SCRATCH_SIZE 64
struct linux_scratch {
    u64 uva;
    u64 mapped;
    u8 saved[LINUX_SCRATCH_SIZE];
    usize len;
};

/* Small temporary user-space buffer used to call Freax helpers that expect a
 * user pointer. Prefer the unused region below the user stack pointer and
 * restore it afterwards; fall back to a temporary anonymous mapping. */
static int linux_scratch_begin(struct pt_regs *regs, usize len,
                               struct linux_scratch *s)
{
    struct task *t = sched_current();
    u64 va = 0;

    if (!s || len == 0 || len > LINUX_SCRATCH_SIZE)
        return -EINVAL;
    s->uva = 0;
    s->mapped = 0;
    s->len = len;
    memset(s->saved, 0, len);
    if (regs && regs->rsp > 512) {
        u64 cand = (regs->rsp - 512) & ~15ull;

        if (user_range_writable(cand, len) &&
            copy_from_user(s->saved, (const void *)(uintptr_t)cand, len) == 0)
            va = cand;
    }
    if (!va) {
        if (!t || !t->mm)
            return -EFAULT;
        va = mm_mmap(t->mm, 0, PAGE_SIZE, FREAX_PROT_READ | FREAX_PROT_WRITE,
                     FREAX_MAP_PRIVATE | FREAX_MAP_ANONYMOUS);
        if (!va)
            return -ENOMEM;
        s->mapped = va;
    }
    s->uva = va;
    return 0;
}

static void linux_scratch_end(struct linux_scratch *s)
{
    if (!s || !s->uva)
        return;
    if (s->mapped) {
        struct task *t = sched_current();

        if (t && t->mm)
            mm_munmap(t->mm, s->mapped, PAGE_SIZE);
    } else {
        copy_to_user((void *)(uintptr_t)s->uva, s->saved, s->len);
    }
    s->uva = 0;
}

static int linux_sockaddr_in_parse(const void *uaddr, u64 ulen,
                                   struct freax_sockaddr *out)
{
    struct linux_sockaddr_in sin;
    usize n;

    if (!uaddr)
        return -EFAULT;
    if (ulen < 2)
        return -EINVAL;
    memset(&sin, 0, sizeof(sin));
    n = ulen < sizeof(sin) ? (usize)ulen : sizeof(sin);
    if (copy_from_user(&sin, uaddr, n) != 0)
        return -EFAULT;
    if (sin.sin_family != LX_AF_INET)
        return -LX_EAFNOSUPPORT;
    if (ulen < 8)
        return -EINVAL;
    out->addr = net_ntohl(sin.sin_addr);
    out->port = net_ntohs(sin.sin_port);
    out->pad = 0;
    return 0;
}

static int linux_sockaddr_in_write(void *uaddr, u64 ulen_ptr,
                                   const struct freax_sockaddr *sa)
{
    struct linux_sockaddr_in sin;
    u32 ulen;
    usize n;

    if (!uaddr)
        return 0;
    if (!ulen_ptr)
        return -EFAULT;
    if (copy_from_user(&ulen, (const void *)(uintptr_t)ulen_ptr,
                       sizeof(ulen)) != 0)
        return -EFAULT;
    memset(&sin, 0, sizeof(sin));
    sin.sin_family = LX_AF_INET;
    sin.sin_port = net_htons(sa->port);
    sin.sin_addr = net_htonl(sa->addr);
    n = ulen < sizeof(sin) ? (usize)ulen : sizeof(sin);
    if (n && copy_to_user(uaddr, &sin, n) != 0)
        return -EFAULT;
    ulen = (u32)sizeof(sin);
    if (copy_to_user((void *)(uintptr_t)ulen_ptr, &ulen, sizeof(ulen)) != 0)
        return -EFAULT;
    return 0;
}

static int linux_sockaddr_un_parse(const void *uaddr, u64 ulen,
                                   char *path, usize cap)
{
    u8 raw[2 + 108];
    usize n, plen;

    if (!uaddr)
        return -EFAULT;
    if (ulen < 2 || !cap)
        return -EINVAL;
    memset(raw, 0, sizeof(raw));
    n = ulen < sizeof(raw) ? (usize)ulen : sizeof(raw);
    if (copy_from_user(raw, uaddr, n) != 0)
        return -EFAULT;
    if ((u16)(raw[0] | ((u16)raw[1] << 8)) != LX_AF_UNIX)
        return -LX_EAFNOSUPPORT;
    plen = n > 2 ? n - 2 : 0;
    if (plen >= cap)
        plen = cap - 1;
    if (n > 2 && raw[2] == 0) {
        /* Linux abstract socket namespace: NUL + bytes.  Map it to an
         * '@'-prefixed Freax path so native servers can bind it too. */
        usize alen = n > 3 ? n - 3 : 0;

        while (alen > 0 && raw[3 + alen - 1] == 0)
            alen--;
        if (alen + 1 >= cap)
            alen = cap - 2;
        path[0] = '@';
        memcpy(path + 1, raw + 3, alen);
        path[1 + alen] = 0;
        return 0;
    }
    memcpy(path, raw + 2, plen);
    path[plen] = 0;
    if (!path[0])
        return -EINVAL;
    return 0;
}

static int linux_sockaddr_un_write(void *uaddr, u64 ulen_ptr, const char *path)
{
    struct linux_sockaddr_un sun;
    u32 ulen;
    usize n, plen = 0;

    if (!uaddr)
        return 0;
    if (!ulen_ptr)
        return -EFAULT;
    if (copy_from_user(&ulen, (const void *)(uintptr_t)ulen_ptr,
                       sizeof(ulen)) != 0)
        return -EFAULT;
    memset(&sun, 0, sizeof(sun));
    sun.sun_family = LX_AF_UNIX;
    if (path && path[0]) {
        plen = strlen(path) + 1;
        if (plen > sizeof(sun.sun_path))
            plen = sizeof(sun.sun_path);
        memcpy(sun.sun_path, path, plen);
    }
    n = ulen < sizeof(sun) ? (usize)ulen : sizeof(sun);
    if (n > 2 + plen)
        n = 2 + plen;
    if (n && copy_to_user(uaddr, &sun, n) != 0)
        return -EFAULT;
    ulen = (u32)(2 + plen);
    if (copy_to_user((void *)(uintptr_t)ulen_ptr, &ulen, sizeof(ulen)) != 0)
        return -EFAULT;
    return 0;
}

static u64 linux_sig_flags_to_freax(u64 lf)
{
    u64 ff = lf & ~(LX_SA_ONSTACK | 0x1ull);

    if (lf & LX_SA_ONSTACK)
        ff |= (u64)FX_SA_ONSTACK;
    return ff;
}

static u64 linux_sig_flags_from_freax(u64 ff)
{
    u64 lf = ff & ~(u64)FX_SA_ONSTACK;

    if (ff & FX_SA_ONSTACK)
        lf |= LX_SA_ONSTACK;
    return lf;
}

static bool linux_path_has(const char *path, const char *needle)
{
    usize nlen = strlen(needle);

    if (!nlen)
        return true;
    for (usize i = 0; path[i]; i++) {
        usize j = 0;

        while (j < nlen && path[i + j] == needle[j])
            j++;
        if (j == nlen)
            return true;
    }
    return false;
}

static bool linux_tty_fd_ok(int fd)
{
    char path[FS_PATH_MAX];

    if (fd < 0)
        return false;
    if (fd <= 2)
        return true;
    if (fs_fd_path(fd, path, sizeof(path)) != 0)
        return false;
    return linux_path_has(path, "tty") || linux_path_has(path, "console") ||
           linux_path_has(path, "pts");
}

static void linux_tty_fill_termios(u8 *buf, usize size, bool raw)
{
    static const u8 def_cc[19] = {
        3, 28, 127, 21, 4, 0, 1, 0, 17, 19, 26, 0, 18, 15, 23, 22, 0, 0, 0
    };
    u32 iflag, oflag, cflag, lflag;

    memset(buf, 0, size);
    if (raw) {
        iflag = 0;
        oflag = 0;
        cflag = LX_CS8 | LX_CREAD | LX_CLOCAL | LX_B38400;
        lflag = 0;
        buf[17 + 6] = 1; /* VMIN */
    } else {
        iflag = LX_ICRNL | LX_IXON;
        oflag = LX_OPOST | LX_ONLCR;
        cflag = LX_CS8 | LX_CREAD | LX_CLOCAL | LX_B38400;
        lflag = LX_ISIG | LX_ICANON | LX_ECHO | LX_IEXTEN;
        memcpy(buf + 17, def_cc, sizeof(def_cc));
    }
    memcpy(buf + 0, &iflag, sizeof(iflag));
    memcpy(buf + 4, &oflag, sizeof(oflag));
    memcpy(buf + 8, &cflag, sizeof(cflag));
    memcpy(buf + 12, &lflag, sizeof(lflag));
    if (size >= 44) {
        u32 speed = 38400;

        memcpy(buf + 36, &speed, sizeof(speed));
        memcpy(buf + 40, &speed, sizeof(speed));
    }
}

static long linux_tty_ioctl(int fd, unsigned long cmd, unsigned long arg)
{
    struct task *t = sched_current();
    u8 buf[44];

    if (!t)
        return -ESRCH;
    if (cmd == LX_TCGETS || cmd == LX_TCGETS2) {
        usize sz = cmd == LX_TCGETS ? 36 : 44;

        if (!linux_tty_fd_ok(fd))
            return -ENOTTY;
        if (!arg)
            return -EFAULT;
        linux_tty_fill_termios(buf, sizeof(buf), t->tty_raw);
        return copy_to_user((void *)(uintptr_t)arg, buf, sz) == 0 ? 0 : -EFAULT;
    }
    if (cmd == LX_TCSETS || cmd == LX_TCSETSW || cmd == LX_TCSETSF ||
        cmd == LX_TCSETS2 || cmd == LX_TCSETSW2 || cmd == LX_TCSETSF2) {
        usize sz = (cmd == LX_TCSETS2 || cmd == LX_TCSETSW2 ||
                    cmd == LX_TCSETSF2) ? 44 : 36;
        u32 lflag;

        if (!linux_tty_fd_ok(fd))
            return -ENOTTY;
        if (!arg)
            return -EFAULT;
        if (copy_from_user(buf, (const void *)(uintptr_t)arg, sz) != 0)
            return -EFAULT;
        memcpy(&lflag, buf + 12, sizeof(lflag));
        t->tty_raw = (lflag & LX_ICANON) == 0;
        return 0;
    }
    if (cmd == LX_TCSBRK || cmd == LX_TCSBRKP)
        return 0;
    if (cmd == LX_TIOCSCTTY || cmd == LX_TIOCGPGRP || cmd == LX_TIOCSPGRP ||
        cmd == LX_TIOCGWINSZ)
        return sys_ioctl(fd, cmd, arg);
    if (cmd == LX_TIOCSWINSZ)
        return 0;
    if (cmd == LX_FIONREAD) {
        int zero = 0;

        if (!arg)
            return -EFAULT;
        return copy_to_user((void *)(uintptr_t)arg, &zero,
                            sizeof(zero)) == 0 ? 0 : -EFAULT;
    }
    if (cmd == LX_FIONBIO) {
        int on;
        long r;

        if (!arg || copy_from_user(&on, (const void *)(uintptr_t)arg,
                                   sizeof(on)) != 0)
            return -EFAULT;
        if (sys_socket_handle((long)fd))
            return sys_socket_fcntl((long)fd, FX_F_SETFL,
                                    on ? FX_O_NONBLOCK : 0);
        r = fs_fcntl(fd, FX_F_SETFL, on ? (long)FX_O_NONBLOCK : 0);
        if (r < 0 && fd > 2)
            return r;
        return 0;
    }
    return -ENOTTY;
}

struct linux_ifreq {
    char name[16];
    u8 data[24];
};
_Static_assert(sizeof(struct linux_ifreq) == 40, "linux ifreq layout");

struct linux_ifconf {
    s32 len;
    s32 pad;
    u64 buf;
};
_Static_assert(sizeof(struct linux_ifconf) == 16, "linux ifconf layout");

static void linux_ifreq_addr(u8 out[24], u16 family, u32 addr_be)
{
    struct linux_sockaddr_in sin;

    memset(out, 0, 24);
    memset(&sin, 0, sizeof(sin));
    sin.sin_family = family;
    sin.sin_addr = addr_be;
    memcpy(out, &sin, sizeof(sin));
}

static bool linux_if_lookup(const char *name, bool *is_lo,
                            struct netdev **out_dev, u32 *out_index)
{
    struct netdev *dev;
    u32 index = 2;

    if (is_lo)
        *is_lo = false;
    if (out_dev)
        *out_dev = NULL;
    if (out_index)
        *out_index = 0;
    if (!name || !name[0])
        return false;
    if (!strcmp(name, "lo")) {
        if (is_lo)
            *is_lo = true;
        if (out_index)
            *out_index = 1;
        return true;
    }
    for (dev = netdev_first(); dev; dev = netdev_next(dev), index++) {
        if (!strcmp(dev->name, name)) {
            if (out_dev)
                *out_dev = dev;
            if (out_index)
                *out_index = index;
            return true;
        }
    }
    return false;
}

static void linux_if_fill_hw(void *data, bool is_lo, struct netdev *dev)
{
    u8 *p = data;

    memset(p, 0, 16);
    if (is_lo) {
        u16 fam = LX_ARPHRD_LOOPBACK;

        memcpy(p, &fam, 2);
        return;
    }
    if (dev) {
        u16 fam = LX_ARPHRD_ETHER;

        memcpy(p, &fam, 2);
        memcpy(p + 2, dev->mac, 6);
    }
}

static long linux_net_ioctl(int fd, unsigned long cmd, unsigned long arg)
{
    (void)fd;
    if (!arg)
        return -EINVAL;

    if (cmd == LX_SIOCGIFCONF) {
        struct linux_ifconf ifc;
        struct linux_ifreq list[80];
        struct netdev *dev;
        u32 count = 0;
        u32 cap;
        u32 bytes;

        if (copy_from_user(&ifc, (const void *)(uintptr_t)arg,
                           sizeof(ifc)) != 0)
            return -EFAULT;
        if (ifc.len < 0)
            return -EINVAL;
        cap = (u32)ifc.len / (u32)sizeof(struct linux_ifreq);
        if (cap > 80)
            cap = 80;
        if (!ifc.buf) {
            /* Size query used by JDK NetworkInterface.getAll(): return the
             * byte length required for the full AF_INET interface list. */
            u32 need = (u32)sizeof(struct linux_ifreq);
            struct netdev *d;

            for (d = netdev_first(); d; d = netdev_next(d)) {
                if (need > 0x7fffffffu - sizeof(struct linux_ifreq))
                    break;
                need += (u32)sizeof(struct linux_ifreq);
            }
            ifc.len = (s32)need;
            return copy_to_user((void *)(uintptr_t)arg, &ifc,
                                sizeof(ifc)) == 0 ? 0 : -EFAULT;
        }
        memset(list, 0, sizeof(list));
        if (cap > 0) {
            strcpy(list[0].name, "lo");
            linux_ifreq_addr(list[0].data, LX_AF_INET,
                             net_htonl(IP_ADDR(127, 0, 0, 1)));
            count = 1;
        }
        for (dev = netdev_first(); dev && count < cap;
             dev = netdev_next(dev)) {
            strlcpy(list[count].name, dev->name,
                    sizeof(list[count].name));
            linux_ifreq_addr(list[count].data, LX_AF_INET,
                             net_htonl(ipv4_local_ip()));
            count++;
        }
        bytes = count * (u32)sizeof(struct linux_ifreq);
        if (bytes &&
            copy_to_user((void *)(uintptr_t)ifc.buf, list, bytes) != 0)
            return -EFAULT;
        ifc.len = (s32)bytes;
        return copy_to_user((void *)(uintptr_t)arg, &ifc,
                            sizeof(ifc)) == 0 ? 0 : -EFAULT;
    }

    {
        struct linux_ifreq req;
        bool is_lo = false;
        struct netdev *dev = NULL;
        u32 index = 0;
        u32 ip, mask;

        if (copy_from_user(&req, (const void *)(uintptr_t)arg,
                           sizeof(req)) != 0)
            return -EFAULT;
        req.name[15] = 0;
        if (!linux_if_lookup(req.name, &is_lo, &dev, &index)) {
            if (cmd == LX_SIOCGIFNAME && req.data[0]) {
                /* Index lookup is handled below after default names. */
            } else {
                return -ENODEV;
            }
        }
        if (cmd == LX_SIOCGIFNAME) {
            u32 want = (u32)req.data[0] | ((u32)req.data[1] << 8) |
                       ((u32)req.data[2] << 16) | ((u32)req.data[3] << 24);

            if (want == 1) {
                strcpy(req.name, "lo");
            } else {
                struct netdev *d = netdev_first();
                u32 idx = 2;

                while (d && idx != want) {
                    d = netdev_next(d);
                    idx++;
                }
                if (!d)
                    return -ENODEV;
                strlcpy(req.name, d->name, sizeof(req.name));
            }
        } else if (cmd == LX_SIOCGIFFLAGS) {
            u16 flags = is_lo ? (u16)(LX_IFF_UP | LX_IFF_LOOPBACK |
                                      LX_IFF_RUNNING)
                              : (u16)(LX_IFF_UP | LX_IFF_BROADCAST |
                                      LX_IFF_RUNNING | LX_IFF_MULTICAST);

            if (dev && !dev->up)
                flags &= (u16)~LX_IFF_UP;
            memcpy(req.data, &flags, sizeof(flags));
        } else if (cmd == LX_SIOCGIFADDR) {
            ip = is_lo ? IP_ADDR(127, 0, 0, 1) : ipv4_local_ip();
            linux_ifreq_addr(req.data, LX_AF_INET, net_htonl(ip));
        } else if (cmd == LX_SIOCGIFNETMASK) {
            mask = is_lo ? IP_ADDR(255, 0, 0, 0) : ipv4_netmask();
            linux_ifreq_addr(req.data, LX_AF_INET, net_htonl(mask));
        } else if (cmd == LX_SIOCGIFBRDADDR ||
                   cmd == LX_SIOCGIFDSTADDR) {
            ip = is_lo ? IP_ADDR(127, 0, 0, 1) : ipv4_local_ip();
            mask = is_lo ? IP_ADDR(255, 0, 0, 0) : ipv4_netmask();
            if (cmd == LX_SIOCGIFBRDADDR)
                ip = is_lo ? 0 : (ip | ~mask);
            linux_ifreq_addr(req.data, LX_AF_INET, net_htonl(ip));
        } else if (cmd == LX_SIOCGIFHWADDR) {
            linux_if_fill_hw(req.data, is_lo, dev);
        } else if (cmd == LX_SIOCGIFMTU) {
            s32 mtu = is_lo ? 65536 : (dev && dev->mtu ? (s32)dev->mtu : 1500);

            memcpy(req.data, &mtu, sizeof(mtu));
        } else if (cmd == LX_SIOCGIFINDEX) {
            s32 idx = (s32)index;

            memcpy(req.data, &idx, sizeof(idx));
        } else if (cmd == LX_SIOCGIFMETRIC) {
            s32 metric = 0;

            memcpy(req.data, &metric, sizeof(metric));
        } else if (cmd == LX_SIOCGIFTXQLEN) {
            s32 qlen = 1000;

            memcpy(req.data, &qlen, sizeof(qlen));
        } else if (cmd == LX_SIOCGIFMAP) {
            memset(req.data, 0, sizeof(req.data));
        } else {
            return -ENOTTY;
        }
        return copy_to_user((void *)(uintptr_t)arg, &req,
                            sizeof(req)) == 0 ? 0 : -EFAULT;
    }
}

static long linux_ioctl_call(int fd, unsigned long cmd, unsigned long arg)
{
    char devpath[FS_PATH_MAX];

    if (fs_fd_path(fd, devpath, sizeof(devpath)) == 0 &&
        !strcmp(devpath, "/dev/dri/renderD128"))
        return vgpu_drm_ioctl(fd, cmd, arg);
    if (cmd >= 0x8910 && cmd <= 0x897f)
        return linux_net_ioctl(fd, cmd, arg);
    return linux_tty_ioctl(fd, cmd, arg);
}

static bool linux_fd_is_unix(int fd)
{
    void *obj = NULL;
    u32 type = 0;

    if (fd < 0 || sys_socket_handle((long)fd))
        return false;
    if (fs_fd_ipc(fd, &obj, &type, NULL) != 0)
        return false;
    return type == FX_IPC_UNIX;
}

static int linux_socket_type(int type, int *fxtype)
{
    int base = type & ~(LX_SOCK_NONBLOCK | LX_SOCK_CLOEXEC);

    if (base == LX_SOCK_STREAM) {
        *fxtype = FREAX_SOCK_STREAM;
        return 0;
    }
    if (base == LX_SOCK_DGRAM || base == LX_SOCK_SEQPACKET) {
        /* Freax has stream/dgram AF_UNIX pairs; SEQPACKET is exposed as
         * message-preserving dgram for Chromium/Electron IPC channels. */
        *fxtype = FREAX_SOCK_DGRAM;
        return 0;
    }
    return -LX_ESOCKTNOSUPPORT;
}

static long linux_socket_call(int domain, int type, int protocol)
{
    int fx;

    if (domain == LX_AF_INET) {
        int base = type & ~(LX_SOCK_NONBLOCK | LX_SOCK_CLOEXEC);
        long h, r;

        if (linux_socket_type(type, &fx) != 0)
            return -LX_ESOCKTNOSUPPORT;
        if (protocol != 0 &&
            !(base == LX_SOCK_STREAM && protocol == LX_IPPROTO_TCP) &&
            !(base == LX_SOCK_DGRAM && protocol == LX_IPPROTO_UDP))
            return -LX_EPROTONOSUPPORT;
        h = sys_socket(fx);
        if (h < 0)
            return h;
        if (type & LX_SOCK_NONBLOCK) {
            r = sys_socket_fcntl(h, FX_F_SETFL, FX_O_NONBLOCK);
            if (r < 0) {
                sys_socket_close(h);
                return r;
            }
        }
        return h;
    }
    if (domain == LX_AF_UNIX) {
        long h, r;

        if (linux_socket_type(type, &fx) != 0)
            return -LX_ESOCKTNOSUPPORT;
        if (protocol != 0)
            return -LX_EPROTONOSUPPORT;
        h = sys_unix_socket(fx);
        if (h < 0)
            return h;
        if (type & LX_SOCK_NONBLOCK) {
            r = fs_fcntl((int)h, FX_F_SETFL, FX_O_NONBLOCK);
            if (r < 0) {
                fs_close((int)h);
                return r;
            }
        }
        return h;
    }
    return -LX_EAFNOSUPPORT;
}

static long linux_socketpair_call(int domain, int type, int protocol, int *sv)
{
    int fx;
    long r;

    if (domain != LX_AF_UNIX)
        return -EOPNOTSUPP;
    if (linux_socket_type(type, &fx) != 0)
        return -LX_ESOCKTNOSUPPORT;
    if (protocol != 0)
        return -LX_EPROTONOSUPPORT;
    r = sys_unix_socketpair(fx, sv);
    if (r < 0)
        return r;
    if (type & (LX_SOCK_NONBLOCK | LX_SOCK_CLOEXEC)) {
        int fds[2];

        if (copy_from_user(fds, sv, sizeof(fds)) == 0) {
            if (type & LX_SOCK_NONBLOCK) {
                fs_fcntl(fds[0], FX_F_SETFL, FX_O_NONBLOCK);
                fs_fcntl(fds[1], FX_F_SETFL, FX_O_NONBLOCK);
            }
            if (type & LX_SOCK_CLOEXEC) {
                fs_fd_set_cloexec(fds[0], 1);
                fs_fd_set_cloexec(fds[1], 1);
            }
        }
    }
    return r;
}

static long linux_bind_call(int fd, const void *addr, u64 len)
{
    if (sys_socket_handle((long)fd)) {
        struct freax_sockaddr ksa;
        int rc = linux_sockaddr_in_parse(addr, len, &ksa);

        if (rc)
            return rc;
        if (!ksa.port)
            return -EINVAL;
        return sys_bind((long)fd, ksa.port);
    }
    if (linux_fd_is_unix(fd)) {
        char path[108];
        int rc = linux_sockaddr_un_parse(addr, len, path, sizeof(path));

        if (rc)
            return rc;
        return sys_unix_bind(fd, path);
    }
    return -EBADF;
}

static long linux_connect_call(int fd, const void *addr, u64 len,
                               struct pt_regs *regs)
{
    if (sys_socket_handle((long)fd)) {
        struct freax_sockaddr ksa;
        struct linux_scratch sc = { 0 };
        int rc = linux_sockaddr_in_parse(addr, len, &ksa);
        long r;

        if (rc)
            return rc;
        rc = linux_scratch_begin(regs, sizeof(ksa), &sc);
        if (rc)
            return rc;
        if (copy_to_user((void *)(uintptr_t)sc.uva, &ksa, sizeof(ksa)) != 0) {
            linux_scratch_end(&sc);
            return -EFAULT;
        }
        r = sys_connect((long)fd,
                        (const struct freax_sockaddr *)(uintptr_t)sc.uva);
        linux_scratch_end(&sc);
        return r;
    }
    if (linux_fd_is_unix(fd)) {
        char path[108];
        int rc = linux_sockaddr_un_parse(addr, len, path, sizeof(path));

        if (rc)
            return rc;
        return sys_unix_connect(fd, path);
    }
    return -EBADF;
}

static long linux_sendto_call(int fd, const void *buf, usize len, int flags,
                              const void *dest, u64 destlen,
                              struct pt_regs *regs)
{
    (void)flags;
    if (sys_socket_handle((long)fd)) {
        if (dest && destlen) {
            struct freax_sockaddr ksa;
            struct linux_scratch sc = { 0 };
            int rc = linux_sockaddr_in_parse(dest, destlen, &ksa);
            long r;

            if (rc)
                return rc;
            rc = linux_scratch_begin(regs, sizeof(ksa), &sc);
            if (rc)
                return rc;
            if (copy_to_user((void *)(uintptr_t)sc.uva, &ksa,
                             sizeof(ksa)) != 0) {
                linux_scratch_end(&sc);
                return -EFAULT;
            }
            r = sys_sendto((long)fd, buf, len,
                           (const struct freax_sockaddr *)(uintptr_t)sc.uva);
            linux_scratch_end(&sc);
            if (r == -EOPNOTSUPP)
                r = sys_send((long)fd, buf, len);
            return r;
        }
        return sys_send((long)fd, buf, len);
    }
    if (linux_fd_is_unix(fd))
        return sys_unix_send(fd, buf, len);
    return -EBADF;
}

static long linux_collect_scm_fds(u64 uctl, u64 ctllen,
                                  struct freax_fd ***out, int *outn)
{
    u8 *ctl;
    long ret = 0;
    int nfds = 0;
    struct freax_fd **fds = NULL;

    *out = NULL;
    *outn = 0;
    if (!uctl || !ctllen)
        return 0;
    if (ctllen > 4096)
        return -EINVAL;
    ctl = kmalloc((usize)ctllen);
    if (!ctl)
        return -ENOMEM;
    if (copy_from_user(ctl, (const void *)(uintptr_t)uctl,
                       (usize)ctllen) != 0) {
        kfree(ctl);
        return -EFAULT;
    }
    for (u64 off = 0; off + 16 <= ctllen; ) {
        u64 clen = *(u64 *)(ctl + off);
        s32 level = *(s32 *)(ctl + off + 8);
        s32 type = *(s32 *)(ctl + off + 12);
        u64 next;

        if (clen < 16 || off + clen > ctllen)
            break;
        if (level == LX_SOL_SOCKET && type == 1 /* SCM_RIGHTS */) {
            int add = (int)((clen - 16) / 4);
            int *ufds = (int *)(ctl + off + 16);

            if (add > 16 || nfds + add > 16) {
                ret = -EINVAL;
                goto out;
            }
            if (add > 0) {
                struct freax_fd **nf = kmalloc(sizeof(*fds) *
                                               (usize)(nfds + add));

                if (!nf) {
                    ret = -ENOMEM;
                    goto out;
                }
                if (fds) {
                    memcpy(nf, fds, sizeof(*fds) * (usize)nfds);
                    kfree(fds);
                }
                fds = nf;
            }
            for (int i = 0; i < add; i++) {
                struct freax_fd *fp = NULL;

                if (ufds[i] < 0 || ufds[i] >= FS_MAX_FDS) {
                    ret = -EBADF;
                    goto out;
                }
                if (fs_fd_export(ufds[i], &fp) != 0) {
                    ret = -EBADF;
                    goto out;
                }
                fds[nfds++] = fp;
            }
        }
        next = (clen + 7ull) & ~7ull;
        if (!next)
            break;
        off += next;
    }
out:
    kfree(ctl);
    if (ret != 0) {
        if (fds) {
            for (int i = 0; i < nfds; i++)
                fs_fd_export_put(fds[i]);
            kfree(fds);
        }
        return ret;
    }
    *out = fds;
    *outn = nfds;
    return 0;
}

static long linux_unix_sendmsg_call(int fd, struct freax_msghdr *msg,
                                   int flags, struct pt_regs *regs)
{
    struct freax_iovec vec[FX_IOV_MAX];
    struct freax_fd **scm_fds = NULL;
    int scm_nfds = 0;
    u64 total = 0;
    char *kbuf;
    long cr;

    (void)flags;
    (void)regs;
    if (!msg->iov || msg->iovlen > FX_IOV_MAX)
        return -EINVAL;
    if (msg->iovlen &&
        copy_from_user(vec, (const void *)(uintptr_t)msg->iov,
                       (usize)msg->iovlen * sizeof(vec[0])) != 0)
        return -EFAULT;
    for (u64 i = 0; i < msg->iovlen; i++) {
        if (vec[i].len > (1u << 20) || total + vec[i].len > (1u << 20))
            return -EMSGSIZE;
        total += vec[i].len;
    }
    cr = linux_collect_scm_fds(msg->control, msg->controllen,
                               &scm_fds, &scm_nfds);
    if (cr != 0)
        return cr;
    kbuf = kmalloc(total ? (usize)total : 1);
    if (!kbuf) {
        for (int i = 0; i < scm_nfds; i++)
            fs_fd_export_put(scm_fds[i]);
        kfree(scm_fds);
        return -ENOMEM;
    }
    {
        u64 off = 0;

        for (u64 i = 0; i < msg->iovlen; i++) {
            if (!vec[i].len)
                continue;
            if (copy_from_user(kbuf + off,
                               (const void *)(uintptr_t)vec[i].base,
                               (usize)vec[i].len) != 0) {
                kfree(kbuf);
                for (int j = 0; j < scm_nfds; j++)
                    fs_fd_export_put(scm_fds[j]);
                kfree(scm_fds);
                return -EFAULT;
            }
            off += vec[i].len;
        }
    }
    cr = sys_unix_send_msg(fd, kbuf, (usize)total, scm_fds, scm_nfds);
    kfree(kbuf);
    return cr;
}

static long linux_sendmsg_call(int fd, const void *umsg, int flags,
                               struct pt_regs *regs)
{
    struct freax_msghdr msg;
    struct freax_iovec vec[FX_IOV_MAX];
    u64 total = 0;

    if (!umsg)
        return -EINVAL;
    if (copy_from_user(&msg, umsg, sizeof(msg)) != 0)
        return -EFAULT;
    if (!sys_socket_handle((long)fd)) {
        if (linux_fd_is_unix(fd))
            return linux_unix_sendmsg_call(fd, &msg, flags, regs);
        return sys_sendmsg(fd, umsg, flags);
    }
    if (!msg.iov || msg.iovlen == 0 || msg.iovlen > FX_IOV_MAX)
        return -EINVAL;
    if (copy_from_user(vec, (const void *)(uintptr_t)msg.iov,
                       (usize)msg.iovlen * sizeof(vec[0])) != 0)
        return -EFAULT;
    for (u64 i = 0; i < msg.iovlen; i++) {
        if (vec[i].len > (1u << 20) || total + vec[i].len > (1u << 20))
            return -EMSGSIZE;
        total += vec[i].len;
    }
    if (msg.iovlen == 1) {
        if (msg.name && msg.namelen)
            return linux_sendto_call(fd, (const void *)(uintptr_t)vec[0].base,
                                     (usize)vec[0].len, flags,
                                     (const void *)(uintptr_t)msg.name,
                                     msg.namelen, regs);
        return sys_send((long)fd, (const void *)(uintptr_t)vec[0].base,
                        (usize)vec[0].len);
    }
    {
        struct task *t = sched_current();
        char *kbuf;
        u64 uva;
        long r = -ENOMEM;

        if (!t || !t->mm || !total)
            return -EINVAL;
        kbuf = kmalloc((usize)total);
        if (!kbuf)
            return -ENOMEM;
        uva = mm_mmap(t->mm, 0, (total + 4095u) & ~4095u,
                      FREAX_PROT_READ | FREAX_PROT_WRITE,
                      FREAX_MAP_PRIVATE | FREAX_MAP_ANONYMOUS);
        if (!uva) {
            kfree(kbuf);
            return -ENOMEM;
        }
        {
            u64 off = 0;

            for (u64 i = 0; i < msg.iovlen; i++) {
                if (!vec[i].len)
                    continue;
                if (copy_from_user(kbuf + off,
                                   (const void *)(uintptr_t)vec[i].base,
                                   (usize)vec[i].len) != 0) {
                    r = -EFAULT;
                    goto out;
                }
                off += vec[i].len;
            }
            if (copy_to_user((void *)(uintptr_t)uva, kbuf,
                             (usize)total) != 0) {
                r = -EFAULT;
                goto out;
            }
        }
        if (msg.name && msg.namelen)
            r = linux_sendto_call(fd, (const void *)(uintptr_t)uva,
                                  (usize)total, flags,
                                  (const void *)(uintptr_t)msg.name,
                                  msg.namelen, regs);
        else
            r = sys_send((long)fd, (const void *)(uintptr_t)uva,
                         (usize)total);
out:
        mm_munmap(t->mm, uva, (total + 4095u) & ~4095u);
        kfree(kbuf);
        return r;
    }
}

extern int sys_unix_fd_is_dgram(int fd);

static long linux_unix_recvmsg_call(int fd, void *umsg,
                                   struct freax_msghdr *msg, int flags)
{
    struct freax_iovec vec[FX_IOV_MAX];
    struct freax_fd **rfds = NULL;
    int rnfds = 0;
    s32 spid = 0;
    u32 suid = 0, sgid = 0;
    u64 total = 0;
    u8 *kbuf;
    long got;
    int needcred = 0;

    if (!msg->iov || msg->iovlen == 0 || msg->iovlen > FX_IOV_MAX)
        return -EINVAL;
    if (copy_from_user(vec, (const void *)(uintptr_t)msg->iov,
                       (usize)msg->iovlen * sizeof(vec[0])) != 0)
        return -EFAULT;
    {
        u64 cap = sys_unix_fd_is_dgram(fd) ? (4u << 20) : (1u << 20);

        for (u64 i = 0; i < msg->iovlen; i++) {
            if (vec[i].len > (64u << 20))
                return -EMSGSIZE;
            if (total < cap) {
                u64 room = cap - total;
                total += vec[i].len < room ? vec[i].len : room;
            }
        }
    }
    kbuf = kmalloc(total ? (usize)total : 1);
    if (!kbuf)
        return -ENOMEM;
    got = sys_unix_recv_msg(fd, kbuf, (usize)total, &rfds, &rnfds,
                            &spid, &suid, &sgid, &needcred);
    if (got < 0) {
        kfree(kbuf);
        return got;
    }
    {
        u64 off = 0;

        for (u64 i = 0; i < msg->iovlen && off < (u64)got; i++) {
            u64 n = vec[i].len;

            if (n > (u64)got - off)
                n = (u64)got - off;
            if (n && copy_to_user((void *)(uintptr_t)vec[i].base,
                                  kbuf + off, (usize)n) != 0) {
                kfree(kbuf);
                if (rfds) {
                    for (int j = 0; j < rnfds; j++)
                        fs_fd_export_put(rfds[j]);
                    kfree(rfds);
                }
                return -EFAULT;
            }
            off += n;
        }
    }
    kfree(kbuf);
    {
        int newfds[16];
        int installed = 0;
        int cloexec = (flags & 0x40000000) != 0;

        for (int i = 0; i < rnfds && i < 16; i++) {
            int nfd = fs_fd_install_export(rfds[i], cloexec);

            if (nfd < 0) {
                for (int j = i; j < rnfds; j++)
                    fs_fd_export_put(rfds[j]);
                kfree(rfds);
                return -EMFILE;
            }
            newfds[installed++] = nfd;
        }
        if (rfds)
            kfree(rfds);
        {
            u64 ctl_cap = msg->controllen;
            u8 *uctl = (u8 *)(uintptr_t)msg->control;
            u8 cbuf[512];
            u64 used = 0;

            memset(cbuf, 0, sizeof(cbuf));
            if (installed > 0) {
                u64 need = (16 + (u64)installed * 4 + 7) & ~7ull;

                if (ctl_cap >= need && need <= sizeof(cbuf)) {
                    *(u64 *)(cbuf + 0) = 16 + (u64)installed * 4;
                    *(s32 *)(cbuf + 8) = LX_SOL_SOCKET;
                    *(s32 *)(cbuf + 12) = 1; /* SCM_RIGHTS */
                    for (int i = 0; i < installed; i++)
                        *(s32 *)(cbuf + 16 + i * 4) = newfds[i];
                    used = need;
                }
            }
            if (needcred && ctl_cap - used >= 32 && used + 32 <= sizeof(cbuf)) {
                *(u64 *)(cbuf + used) = 28;
                *(s32 *)(cbuf + used + 8) = LX_SOL_SOCKET;
                *(s32 *)(cbuf + used + 12) = 2; /* SCM_CREDENTIALS */
                *(s32 *)(cbuf + used + 16) = spid;
                *(u32 *)(cbuf + used + 20) = suid;
                *(u32 *)(cbuf + used + 24) = sgid;
                used += 32;
            }
            if (used > 0 && uctl &&
                copy_to_user(uctl, cbuf, (usize)used) == 0)
                msg->controllen = used;
            else
                msg->controllen = 0;
        }
    }
    msg->namelen = 0;
    msg->flags = 0;
    if (copy_to_user(umsg, msg, sizeof(*msg)) != 0)
        return -EFAULT;
    return got;
}

static long linux_recvmsg_call(int fd, void *umsg, int flags,
                               struct pt_regs *regs)
{
    struct freax_msghdr msg;
    struct freax_iovec vec[FX_IOV_MAX];
    u64 total = 0;
    long r = 0;

    (void)regs;
    if (!umsg)
        return -EINVAL;
    if (copy_from_user(&msg, umsg, sizeof(msg)) != 0)
        return -EFAULT;
    if (!sys_socket_handle((long)fd)) {
        if (linux_fd_is_unix(fd))
            return linux_unix_recvmsg_call(fd, umsg, &msg, flags);
        return sys_recvmsg(fd, umsg, flags);
    }
    if (!msg.iov || msg.iovlen == 0 || msg.iovlen > FX_IOV_MAX)
        return -EINVAL;
    if (copy_from_user(vec, (const void *)(uintptr_t)msg.iov,
                       (usize)msg.iovlen * sizeof(vec[0])) != 0)
        return -EFAULT;
    for (u64 i = 0; i < msg.iovlen; i++) {
        if (vec[i].len > (1u << 20) || total + vec[i].len > (1u << 20))
            return -EMSGSIZE;
        total += vec[i].len;
    }
    {
        struct task *t = sched_current();
        char *kbuf;
        u64 uva;
        long got;

        if (!t || !t->mm || !total)
            return -EINVAL;
        kbuf = kmalloc((usize)total);
        if (!kbuf)
            return -ENOMEM;
        uva = mm_mmap(t->mm, 0, (total + 4095u) & ~4095u,
                      FREAX_PROT_READ | FREAX_PROT_WRITE,
                      FREAX_MAP_PRIVATE | FREAX_MAP_ANONYMOUS);
        if (!uva) {
            kfree(kbuf);
            return -ENOMEM;
        }
        got = sys_recv((long)fd, (void *)(uintptr_t)uva, (usize)total);
        r = got;
        if (got > 0) {
            u64 off = 0;

            if (copy_from_user(kbuf, (const void *)(uintptr_t)uva,
                               (usize)got) != 0) {
                r = -EFAULT;
            } else {
                for (u64 i = 0; i < msg.iovlen && off < (u64)got; i++) {
                    u64 n = vec[i].len;

                    if (n > (u64)got - off)
                        n = (u64)got - off;
                    if (n && copy_to_user((void *)(uintptr_t)vec[i].base,
                                          kbuf + off, (usize)n) != 0) {
                        r = -EFAULT;
                        break;
                    }
                    off += n;
                }
            }
        }
        mm_munmap(t->mm, uva, (total + 4095u) & ~4095u);
        kfree(kbuf);
        if (r < 0)
            return r;
    }
    {
        u64 ctl_cap = msg.controllen;
        u64 ctl_ptr = msg.control;

        msg.namelen = 0;
        msg.controllen = 0;
        msg.flags = 0;
        if (r > 0 && ctl_ptr && ctl_cap >= 32) {
            struct task *ct = sched_current();
            u8 cbuf[32];

            memset(cbuf, 0, sizeof(cbuf));
            *(u64 *)(cbuf + 0) = 28; /* cmsg_len */
            *(s32 *)(cbuf + 8) = LX_SOL_SOCKET;
            *(s32 *)(cbuf + 12) = 2; /* SCM_CREDENTIALS */
            *(s32 *)(cbuf + 16) = ct ? ct->tgid : 0;
            *(u32 *)(cbuf + 20) = ct ? ct->uid : 0;
            *(u32 *)(cbuf + 24) = ct ? ct->gid : 0;
            if (copy_to_user((void *)(uintptr_t)ctl_ptr, cbuf,
                             sizeof(cbuf)) == 0)
                msg.controllen = 32;
        }
    }
    if (copy_to_user(umsg, &msg, sizeof(msg)) != 0)
        return -EFAULT;
    return r;
}

static u32 linux_poll_one(int fd, s32 events);
extern int sys_unix_fd_writable(int fd);

struct linux_mmsghdr {
    struct freax_msghdr msg;
    u32 msg_len;
    u32 pad;
};
_Static_assert(sizeof(struct linux_mmsghdr) == 64, "linux mmsghdr layout");

static long linux_sendmmsg_call(int fd, const void *msgvec, unsigned int vlen,
                                unsigned int flags, struct pt_regs *regs)
{
    u64 base = (u64)(uintptr_t)msgvec;
    unsigned int sent = 0;

    if (!msgvec)
        return -EFAULT;
    if (vlen == 0)
        return -EINVAL;
    if (vlen > 1024)
        vlen = 1024;
    for (unsigned int i = 0; i < vlen; i++) {
        u64 mp = base + (u64)i * sizeof(struct linux_mmsghdr);
        long r = linux_sendmsg_call(fd, (const void *)(uintptr_t)mp,
                                    (int)flags, regs);

        if (r < 0) {
            if (sent)
                return (long)sent;
            return r;
        }
        {
            u32 len = (u32)r;

            if (copy_to_user((void *)(uintptr_t)(mp + 56), &len,
                             sizeof(len)) != 0)
                return sent ? (long)sent : -EFAULT;
        }
        sent++;
    }
    return (long)sent;
}

static long linux_recvmmsg_call(int fd, void *msgvec, unsigned int vlen,
                                unsigned int flags, const void *utimeout,
                                struct pt_regs *regs)
{
    u64 base = (u64)(uintptr_t)msgvec;
    unsigned int got = 0;

    if (!msgvec)
        return -EFAULT;
    if (vlen == 0)
        return -EINVAL;
    if (vlen > 1024)
        vlen = 1024;
    if (utimeout) {
        struct freax_timespec ts;
        u64 ms;
        u64 deadline;

        if (copy_from_user(&ts, utimeout, sizeof(ts)) != 0)
            return -EFAULT;
        if (ts.sec < 0 || ts.nsec < 0 || ts.nsec >= 1000000000ll)
            return -EINVAL;
        ms = (u64)ts.sec * 1000ull + (u64)(ts.nsec + 999999ll) / 1000000ull;
        deadline = time_uptime_ms() + ms;
        for (;;) {
            u32 rev = linux_poll_one(fd, FX_POLLIN | FX_POLLERR | FX_POLLHUP);

            if (rev & (FX_POLLIN | FX_POLLERR | FX_POLLHUP))
                break;
            if (ms == 0 || time_uptime_ms() >= deadline)
                return -EAGAIN;
            sched_sleep_ms(1);
            net_poll();
        }
    }
    for (unsigned int i = 0; i < vlen; i++) {
        u64 mp = base + (u64)i * sizeof(struct linux_mmsghdr);
        long r;

        if (i > 0) {
            u32 rev = linux_poll_one(fd, FX_POLLIN | FX_POLLERR | FX_POLLHUP);

            if (!(rev & (FX_POLLIN | FX_POLLERR | FX_POLLHUP)))
                break;
        }
        r = linux_recvmsg_call(fd, (void *)(uintptr_t)mp, (int)flags, regs);
        if (r < 0) {
            if (got)
                break;
            return r;
        }
        {
            u32 len = (u32)r;

            if (copy_to_user((void *)(uintptr_t)(mp + 56), &len,
                             sizeof(len)) != 0)
                break;
        }
        got++;
        if (r == 0)
            break;
        if (flags & 0x10000u) /* MSG_WAITFORONE: only the first may block */
            flags |= 0x40u; /* MSG_DONTWAIT for subsequent iterations */
    }
    return (long)got;
}

static long linux_recvfrom_call(int fd, void *buf, usize len, int flags,
                                void *src, u64 addrlen_ptr,
                                struct pt_regs *regs)
{
    (void)flags;
    if (sys_socket_handle((long)fd)) {
        if (src && addrlen_ptr) {
            struct linux_scratch sc = { 0 };
            int rc = linux_scratch_begin(regs, sizeof(struct freax_sockaddr),
                                         &sc);
            long r;

            if (rc)
                return rc;
            r = sys_recvfrom((long)fd, buf, len,
                             (struct freax_sockaddr *)(uintptr_t)sc.uva);
            if (r == -EOPNOTSUPP) {
                struct freax_sockaddr ksa;

                linux_scratch_end(&sc);
                r = sys_recv((long)fd, buf, len);
                if (r < 0)
                    return r;
                memset(&ksa, 0, sizeof(ksa));
                sc.uva = 0;
                sc.mapped = 0;
                if (linux_scratch_begin(regs, sizeof(ksa), &sc) == 0) {
                    if (sys_getpeername((long)fd,
                            (struct freax_sockaddr *)(uintptr_t)sc.uva) == 0)
                        copy_from_user(&ksa,
                                       (const void *)(uintptr_t)sc.uva,
                                       sizeof(ksa));
                    linux_scratch_end(&sc);
                }
                if (linux_sockaddr_in_write(src, addrlen_ptr, &ksa) != 0)
                    return -EFAULT;
                return r;
            }
            if (r < 0) {
                linux_scratch_end(&sc);
                return r;
            }
            {
                struct freax_sockaddr ksa;

                if (copy_from_user(&ksa, (const void *)(uintptr_t)sc.uva,
                                   sizeof(ksa)) != 0) {
                    linux_scratch_end(&sc);
                    return -EFAULT;
                }
                linux_scratch_end(&sc);
                if (linux_sockaddr_in_write(src, addrlen_ptr, &ksa) != 0)
                    return -EFAULT;
            }
            return r;
        }
        return sys_recv((long)fd, buf, len);
    }
    if (linux_fd_is_unix(fd)) {
        long r = sys_unix_recv(fd, buf, len);

        if (r >= 0 && src && addrlen_ptr)
            (void)linux_sockaddr_un_write(src, addrlen_ptr, NULL);
        return r;
    }
    return -EBADF;
}

static long linux_accept_call(int fd, void *addr, u64 len_ptr, int flags,
                              struct pt_regs *regs)
{
    long nh;

    if (flags & ~(LX_SOCK_NONBLOCK | LX_SOCK_CLOEXEC))
        return -EINVAL;
    if (sys_socket_handle((long)fd)) {
        nh = sys_accept((long)fd);
        if (nh < 0)
            return nh;
        if (flags & LX_SOCK_NONBLOCK) {
            long r = sys_socket_fcntl(nh, FX_F_SETFL, FX_O_NONBLOCK);

            if (r < 0) {
                sys_socket_close(nh);
                return r;
            }
        }
        if (addr && len_ptr) {
            struct freax_sockaddr ksa;
            struct linux_scratch sc = { 0 };

            memset(&ksa, 0, sizeof(ksa));
            if (linux_scratch_begin(regs, sizeof(ksa), &sc) == 0) {
                if (sys_getpeername(nh,
                        (struct freax_sockaddr *)(uintptr_t)sc.uva) == 0)
                    copy_from_user(&ksa, (const void *)(uintptr_t)sc.uva,
                                   sizeof(ksa));
                linux_scratch_end(&sc);
            }
            (void)linux_sockaddr_in_write(addr, len_ptr, &ksa);
        }
        return nh;
    }
    if (linux_fd_is_unix(fd)) {
        nh = sys_unix_accept(fd);
        if (nh < 0)
            return nh;
        if (flags & LX_SOCK_NONBLOCK)
            fs_fcntl((int)nh, FX_F_SETFL, FX_O_NONBLOCK);
        if (addr && len_ptr)
            (void)linux_sockaddr_un_write(addr, len_ptr, NULL);
        return nh;
    }
    return -EBADF;
}

static long linux_getname_call(int fd, void *addr, u64 len_ptr, bool peer,
                               struct pt_regs *regs)
{
    if (sys_socket_handle((long)fd)) {
        struct freax_sockaddr ksa;
        struct linux_scratch sc = { 0 };
        int rc = linux_scratch_begin(regs, sizeof(ksa), &sc);
        long r;

        if (rc)
            return rc;
        if (peer)
            r = sys_getpeername((long)fd,
                                (struct freax_sockaddr *)(uintptr_t)sc.uva);
        else
            r = sys_getsockname((long)fd,
                                (struct freax_sockaddr *)(uintptr_t)sc.uva);
        if (r < 0) {
            linux_scratch_end(&sc);
            return r;
        }
        if (copy_from_user(&ksa, (const void *)(uintptr_t)sc.uva,
                           sizeof(ksa)) != 0) {
            linux_scratch_end(&sc);
            return -EFAULT;
        }
        linux_scratch_end(&sc);
        return linux_sockaddr_in_write(addr, len_ptr, &ksa);
    }
    if (linux_fd_is_unix(fd))
        return linux_sockaddr_un_write(addr, len_ptr, NULL);
    return -EBADF;
}

static long linux_setsockopt_call(int fd, int level, int optname,
                                  const void *optval, u32 optlen,
                                  struct pt_regs *regs)
{
    if (!sys_socket_handle((long)fd) && !linux_fd_is_unix(fd))
        return -EBADF;
    if (level == LX_IPPROTO_TCP && optname == 1)
        return 0;
    if (level == 0)
        return 0; /* IPPROTO_IP: TOS/TTL/RECVERR/MTU_DISCOVER are advisory here */
    if (level != LX_SOL_SOCKET)
        return -ENOPROTOOPT;
    if (optname == LX_SO_RCVTIMEO || optname == LX_SO_SNDTIMEO) {
        if (sys_socket_handle((long)fd)) {
            struct freax_timeval tv;
            struct linux_scratch sc = { 0 };
            u64 ms;
            u32 val;
            int rc;
            long r;

            if (!optval || optlen < (u32)sizeof(tv))
                return -EINVAL;
            if (copy_from_user(&tv, optval, sizeof(tv)) != 0)
                return -EFAULT;
            if (tv.sec < 0 || tv.usec < 0 || tv.usec >= 1000000)
                return -EINVAL;
            ms = (u64)tv.sec * 1000ull + (u64)tv.usec / 1000ull;
            if (ms > 0xffffffffull)
                ms = 0xffffffffull;
            val = (u32)ms;
            rc = linux_scratch_begin(regs, sizeof(val), &sc);
            if (rc)
                return rc;
            if (copy_to_user((void *)(uintptr_t)sc.uva, &val,
                             sizeof(val)) != 0) {
                linux_scratch_end(&sc);
                return -EFAULT;
            }
            r = sys_setsockopt((long)fd, level, optname,
                               (const void *)(uintptr_t)sc.uva,
                               (int)sizeof(val));
            linux_scratch_end(&sc);
            return r;
        }
        return 0;
    }
    if (optname == LX_SO_PASSCRED) {
        int on = 1;

        if (optval && optlen >= (u32)sizeof(int) &&
            copy_from_user(&on, optval, sizeof(on)) != 0)
            return -EFAULT;
        if (linux_fd_is_unix(fd))
            return sys_unix_set_passcred(fd, on != 0);
        return 0;
    }
    if (optname == LX_SO_REUSEADDR || optname == LX_SO_BROADCAST ||
        optname == LX_SO_SNDBUF || optname == LX_SO_RCVBUF ||
        optname == LX_SO_KEEPALIVE || optname == LX_SO_PRIORITY ||
        optname == LX_SO_LINGER || optname == LX_SO_REUSEPORT ||
        optname == LX_SO_RCVLOWAT || optname == LX_SO_SNDLOWAT ||
        optname == LX_SO_DONTROUTE)
        return 0;
    return -ENOPROTOOPT;
}

static long linux_getsockopt_call(int fd, int level, int optname,
                                  void *optval, u64 optlen_ptr,
                                  struct pt_regs *regs)
{
    u8 outbuf[16];
    int out_len;
    u32 user_len;

    if (!optval || !optlen_ptr)
        return -EFAULT;
    if (copy_from_user(&user_len, (const void *)(uintptr_t)optlen_ptr,
                       sizeof(user_len)) != 0)
        return -EFAULT;
    if (!sys_socket_handle((long)fd) && !linux_fd_is_unix(fd))
        return -EBADF;
    memset(outbuf, 0, sizeof(outbuf));
    out_len = 0;
    if (level == LX_IPPROTO_TCP && optname == 1) {
        out_len = 4;
    } else if (level == 0) {
        out_len = 4;
    } else if (level != LX_SOL_SOCKET) {
        return -ENOPROTOOPT;
    } else if (optname == LX_SO_TYPE || optname == LX_SO_ERROR) {
        u32 val = 0;

        if (sys_socket_handle((long)fd)) {
            struct linux_scratch sc = { 0 };
            int rc = linux_scratch_begin(regs, 16, &sc);
            void *uval;
            int *ulen;
            long r;

            if (rc)
                return rc;
            uval = (void *)(uintptr_t)sc.uva;
            ulen = (int *)(uintptr_t)(sc.uva + 8);
            r = sys_getsockopt((long)fd, level, optname, uval, ulen);
            if (r == 0 && copy_from_user(&val, uval, sizeof(val)) != 0)
                r = -EFAULT;
            linux_scratch_end(&sc);
            if (r < 0)
                return r;
        } else if (optname == LX_SO_TYPE) {
            val = (u32)FREAX_SOCK_STREAM;
        }
        memcpy(outbuf, &val, sizeof(val));
        out_len = 4;
    } else if (optname == LX_SO_PASSCRED) {
        u32 val = 0;

        if (linux_fd_is_unix(fd)) {
            int pc = sys_unix_get_passcred(fd);

            if (pc >= 0)
                val = (u32)pc;
        }
        memcpy(outbuf, &val, sizeof(val));
        out_len = 4;
    } else if (optname == LX_SO_PEERCRED) {
        struct task *ct = sched_current();

        out_len = 12;
        *(s32 *)(outbuf + 0) = ct ? ct->tgid : 0;
        *(u32 *)(outbuf + 4) = ct ? ct->uid : 0;
        *(u32 *)(outbuf + 8) = ct ? ct->gid : 0;
    } else if (optname == LX_SO_RCVTIMEO || optname == LX_SO_SNDTIMEO) {
        struct freax_timeval tv;
        u32 ms = 0;

        if (sys_socket_handle((long)fd)) {
            struct linux_scratch sc = { 0 };
            int rc = linux_scratch_begin(regs, 16, &sc);
            void *uval;
            int *ulen;
            long r;

            if (rc)
                return rc;
            uval = (void *)(uintptr_t)sc.uva;
            ulen = (int *)(uintptr_t)(sc.uva + 8);
            r = sys_getsockopt((long)fd, level, optname, uval, ulen);
            if (r == 0 && copy_from_user(&ms, uval, sizeof(ms)) != 0)
                r = -EFAULT;
            linux_scratch_end(&sc);
            if (r < 0)
                return r;
        }
        tv.sec = (freax_s64)(ms / 1000u);
        tv.usec = (freax_s64)((ms % 1000u) * 1000u);
        memcpy(outbuf, &tv, sizeof(tv));
        out_len = 16;
    } else if (optname == LX_SO_SNDBUF || optname == LX_SO_RCVBUF) {
        u32 val = 65536;

        memcpy(outbuf, &val, sizeof(val));
        out_len = 4;
    } else if (optname == LX_SO_REUSEADDR || optname == LX_SO_DONTROUTE ||
               optname == LX_SO_BROADCAST || optname == LX_SO_KEEPALIVE ||
               optname == LX_SO_PRIORITY || optname == LX_SO_LINGER ||
               optname == LX_SO_REUSEPORT || optname == LX_SO_RCVLOWAT ||
               optname == LX_SO_SNDLOWAT || optname == LX_SO_PASSCRED) {
        if (optname == LX_SO_LINGER) {
            out_len = 8;
        } else {
            u32 val = optname == LX_SO_PASSCRED ? 1u : 0u;

            memcpy(outbuf, &val, sizeof(val));
            out_len = 4;
        }
    } else {
        return -ENOPROTOOPT;
    }
    {
        usize n = user_len < (u32)out_len ? (usize)user_len : (usize)out_len;
        u32 written = (u32)n;

        if (n && copy_to_user(optval, outbuf, n) != 0)
            return -EFAULT;
        if (copy_to_user((void *)(uintptr_t)optlen_ptr, &written,
                         sizeof(written)) != 0)
            return -EFAULT;
    }
    return 0;
}

static int linux_timespec_to_ms(const void *uts, int *out_ms)
{
    struct freax_timespec ts;
    u64 ns, ms;

    if (!uts) {
        *out_ms = -1;
        return 0;
    }
    if (copy_from_user(&ts, uts, sizeof(ts)) != 0)
        return -EFAULT;
    if (ts.sec < 0 || ts.nsec < 0 || ts.nsec >= 1000000000)
        return -EINVAL;
    ns = (u64)ts.sec * 1000000000ull + (u64)ts.nsec;
    ms = (ns + 999999ull) / 1000000ull;
    if (ms > 0x7fffffffull)
        ms = 0x7fffffffull;
    *out_ms = (int)ms;
    return 0;
}

static u32 linux_poll_one(int fd, s32 events)
{
    u32 revents = 0;

    if (fd < 0)
        return 0;
    if ((fd == 0 || fd == 1 || fd == 2) && !fs_fd_redirected(fd)) {
        if (fd == 0 && (keyboard_has_data() || serial_has_data()))
            revents |= FX_POLLIN;
        if (fd != 0 || (events & FX_POLLOUT))
            revents |= FX_POLLOUT;
        if (fd == 0 && !(events & FX_POLLOUT))
            revents &= ~(u32)FX_POLLOUT;
        return revents &
               (u32)(u16)((u16)events | FX_POLLERR | FX_POLLHUP);
    }
    {
        u32 bits = fx_handle_ready(fd);

        if (bits & FX_EPOLLIN)
            revents |= FX_POLLIN;
        if (bits & FX_EPOLLOUT)
            revents |= FX_POLLOUT;
        if (bits & FX_EPOLLERR)
            revents |= FX_POLLERR;
        if (bits & FX_EPOLLHUP)
            revents |= FX_POLLHUP;
        if ((events & FX_POLLOUT) && sys_socket_handle((long)fd))
            revents |= FX_POLLOUT;
        if ((events & FX_POLLOUT) && fd >= 0 && fd < FS_MAX_FDS) {
            void *obj = NULL;

            if (fs_fd_ipc(fd, &obj, NULL, NULL) == 0 &&
                sys_unix_fd_writable(fd))
                revents |= FX_POLLOUT;
        }
        if (!revents && fd >= 0 && fd < FS_MAX_FDS) {
            char path[FS_PATH_MAX];

            if (fs_fd_path(fd, path, sizeof(path)) == 0)
                revents = FX_POLLIN | FX_POLLOUT;
        }
    }
    return revents & (u32)(u16)((u16)events | FX_POLLERR | FX_POLLHUP);
}

static long linux_poll_call(void *ufds, unsigned int nfds, int timeout_ms)
{
    struct linux_pollfd lfds[128];
    u64 deadline = 0;
    bool infinite = timeout_ms < 0;

    if (nfds == 0) {
        if (timeout_ms > 0)
            sched_sleep_ms((u64)timeout_ms);
        return 0;
    }
    if (!ufds)
        return -EFAULT;
    if (nfds > 128)
        return -EINVAL;
    if (copy_from_user(lfds, ufds, (usize)nfds * sizeof(lfds[0])) != 0)
        return -EFAULT;
    if (!infinite)
        deadline = time_uptime_ms() + (u64)timeout_ms;
    for (;;) {
        int ready = 0;

        for (unsigned int i = 0; i < nfds; i++) {
            u32 revents = linux_poll_one(lfds[i].fd,
                                         (s32)(u16)lfds[i].events);

            lfds[i].revents = (short)revents;
            if (revents)
                ready++;
        }
        if (ready || (infinite == false && time_uptime_ms() >= deadline)) {
            if (copy_to_user(ufds, lfds,
                             (usize)nfds * sizeof(lfds[0])) != 0)
                return -EFAULT;
            return ready;
        }
        {
            u64 wait = 10;

            if (!infinite && deadline - time_uptime_ms() < wait)
                wait = deadline - time_uptime_ms();
            sched_sleep_ms(wait ? wait : 1);
        }
    }
}


/* ---- Linux epoll (x86-64 ABI) ------------------------------------- */
#define LX_EPOLL_MAX      128
#define LX_EPOLL_ENT      256
#define LX_EPOLL_CLOEXEC  0x80000u
#define LX_EPOLL_CTL_ADD  1
#define LX_EPOLL_CTL_DEL  2
#define LX_EPOLL_CTL_MOD  3
#define LX_EPOLLET        (1u << 31)
#define LX_EPOLLONESHOT   (1u << 30)
#define LX_EPOLLRDHUP     0x2000u

struct lx_epoll_event {
    u32 events;
    u64 data;
} __attribute__((packed));

struct lx_epoll_entry {
    long fd;
    void *ident;
    u32 events;
    u64 data;
    u32 latched;
    bool oneshot_off;
};

struct lx_epoll_ctx {
    struct ipc_hdr hdr;
    u32 count;
    struct lx_epoll_entry entries[LX_EPOLL_ENT];
};

static struct lx_epoll_ctx lx_epoll_pool[LX_EPOLL_MAX];

static struct lx_epoll_ctx *lx_epoll_lookup(int epfd, u32 *out_type)
{
    void *obj = NULL;
    u32 type = 0;
    struct lx_epoll_ctx *ctx;

    if (fs_fd_ipc(epfd, &obj, &type, NULL) != 0)
        return NULL;
    if (out_type)
        *out_type = type;
    if (type != FX_IPC_EPOLL || !obj)
        return NULL;
    ctx = obj;
    if (!ctx->hdr.used)
        return NULL;
    return ctx;
}

static int lx_epoll_ipc_poll_depth(void *obj, int depth)
{
    struct lx_epoll_ctx *ctx = obj;

    if (!ctx || !ctx->hdr.used || ctx->hdr.type != FX_IPC_EPOLL || depth > 8)
        return 0;
    for (u32 i = 0; i < ctx->count && i < LX_EPOLL_ENT; i++) {
        struct lx_epoll_entry *e = &ctx->entries[i];
        void *sub = NULL;
        u32 subtype = 0;
        u32 rev;

        if (e->oneshot_off || e->fd < 0)
            continue;
        if (fs_fd_ipc((int)e->fd, &sub, &subtype, NULL) == 0 &&
            subtype == FX_IPC_EPOLL) {
            if (lx_epoll_ipc_poll_depth(sub, depth + 1))
                return 1;
            continue;
        }
        rev = linux_poll_one((int)e->fd, (s32)(e->events & 0x3fffu));
        if (rev & ((e->events & 0x3fffu) | FX_POLLERR | FX_POLLHUP))
            return 1;
    }
    return 0;
}

int lx_epoll_ipc_poll(void *obj)
{
    return lx_epoll_ipc_poll_depth(obj, 0);
}

static bool linux_fd_is_pollable(int fd)
{
    if (fd < 0)
        return false;
    if (fd < 3)
        return true;
    if (sys_socket_handle((long)fd))
        return true;
    if (fd >= FS_MAX_FDS)
        return false;
    return fs_fd_is_valid(fd) != 0;
}

void lx_epoll_ipc_release(void *obj)
{
    struct lx_epoll_ctx *ctx = obj;

    if (!ctx)
        return;
    memset(ctx, 0, sizeof(*ctx));
}

void lx_epoll_forget_fd(long fd, void *ident)
{
    /* Registrations are matched against the underlying file object and
     * lazily dropped in epoll_wait when the descriptor disappears from the
     * waiting task's table.  Eager global removal here is wrong across
     * fork()/CLONE_FILES boundaries: a child closing its inherited copy of
     * an fd must not unregister the parent's epoll interest. */
    (void)fd;
    (void)ident;
}

static long lx_epoll_create1(int flags)
{
    struct lx_epoll_ctx *ctx = NULL;

    if (flags & ~(int)LX_EPOLL_CLOEXEC)
        return -EINVAL;
    for (u32 i = 0; i < LX_EPOLL_MAX; i++) {
        if (lx_epoll_pool[i].hdr.used)
            continue;
        ctx = &lx_epoll_pool[i];
        memset(ctx, 0, sizeof(*ctx));
        break;
    }
    if (!ctx) {
        printk("epoll: context pool exhausted (max=%u)\n",
               (u32)LX_EPOLL_MAX);
        return -ENFILE;
    }
    ctx->hdr.type = FX_IPC_EPOLL;
    ctx->hdr.refs = 1;
    ctx->hdr.used = true;
    {
        int fd = fs_fd_alloc_ipc(ctx, FX_IPC_EPOLL, FS_O_CREAT, 0);

        if (fd < 0) {
            printk("epoll: fd allocation failed (%d)\n", fd);
            memset(ctx, 0, sizeof(*ctx));
            return fd;
        }
        if (flags & (int)LX_EPOLL_CLOEXEC)
            fs_fd_set_cloexec(fd, 1);
        return fd;
    }
}

static long lx_epoll_ctl(int epfd, int op, int fd, void *uevent)
{
    struct lx_epoll_ctx *ctx = lx_epoll_lookup(epfd, NULL);
    struct lx_epoll_event ev;
    int idx = -1;

    if (!ctx)
        return -EINVAL;
    if (op != LX_EPOLL_CTL_ADD && op != LX_EPOLL_CTL_DEL &&
        op != LX_EPOLL_CTL_MOD)
        return -EINVAL;
    if (op != LX_EPOLL_CTL_DEL) {
        if (!uevent)
            return -EFAULT;
        if (copy_from_user(&ev, uevent, sizeof(ev)) != 0)
            return -EFAULT;
    } else {
        memset(&ev, 0, sizeof(ev));
    }
    if (fd == epfd)
        return -EINVAL;
    if (!linux_fd_is_pollable(fd))
        return -EBADF;
    for (u32 i = 0; i < ctx->count; i++) {
        if (ctx->entries[i].fd == fd) {
            idx = (int)i;
            break;
        }
    }
    if (op == LX_EPOLL_CTL_ADD) {
        if (idx >= 0)
            return -EEXIST;
        if (ctx->count >= LX_EPOLL_ENT)
            return -ENOSPC;
        ctx->entries[ctx->count].fd = fd;
        ctx->entries[ctx->count].ident = fs_fd_ident(fd);
        ctx->entries[ctx->count].events = ev.events;
        ctx->entries[ctx->count].data = ev.data;
        ctx->entries[ctx->count].latched = 0;
        ctx->entries[ctx->count].oneshot_off = false;
        ctx->count++;
        return 0;
    }
    if (idx < 0)
        return -ENOENT;
    if (op == LX_EPOLL_CTL_DEL) {
        for (u32 k = (u32)idx + 1; k < ctx->count; k++)
            ctx->entries[k - 1] = ctx->entries[k];
        ctx->count--;
        memset(&ctx->entries[ctx->count], 0, sizeof(ctx->entries[0]));
        return 0;
    }
    ctx->entries[idx].events = ev.events;
    ctx->entries[idx].data = ev.data;
    ctx->entries[idx].latched = 0;
    ctx->entries[idx].oneshot_off = false;
    return 0;
}

static long lx_epoll_wait_common(int epfd, void *uevents, int maxevents,
                                 int timeout_ms)
{
    struct lx_epoll_ctx *ctx = lx_epoll_lookup(epfd, NULL);
    u64 deadline = 0;
    bool infinite = timeout_ms < 0;

    if (!ctx || maxevents <= 0 || !uevents)
        return -EINVAL;
    if (!infinite)
        deadline = time_uptime_ms() + (u64)timeout_ms;
    for (;;) {
        int n = 0;

        if (ctx->hdr.type != FX_IPC_EPOLL)
            return -EINVAL;
        for (u32 i = 0; i < ctx->count && n < maxevents; ) {
            struct lx_epoll_entry *e = &ctx->entries[i];
            u32 mask, rev;

            if (e->ident && fs_fd_ident((int)e->fd) != e->ident) {
                for (u32 k = i + 1; k < ctx->count; k++)
                    ctx->entries[k - 1] = ctx->entries[k];
                ctx->count--;
                memset(&ctx->entries[ctx->count], 0,
                       sizeof(ctx->entries[0]));
                continue;
            }
            if (!e->ident && !linux_fd_is_pollable((int)e->fd) &&
                !sys_socket_handle(e->fd)) {
                for (u32 k = i + 1; k < ctx->count; k++)
                    ctx->entries[k - 1] = ctx->entries[k];
                ctx->count--;
                memset(&ctx->entries[ctx->count], 0,
                       sizeof(ctx->entries[0]));
                continue;
            }
            if (e->oneshot_off) {
                i++;
                continue;
            }
            mask = e->events & 0x3fffu;
            rev = linux_poll_one((int)e->fd, (s32)mask);
            rev &= (e->events & 0x3fffu) | FX_POLLERR | FX_POLLHUP;
            if (e->events & LX_EPOLLRDHUP)
                rev |= (linux_poll_one((int)e->fd, LX_EPOLLRDHUP) &
                        LX_EPOLLRDHUP);
            if (e->events & LX_EPOLLET) {
                /* Our ET emulation latches per epoll_wait poll. For wakeup
                 * sources (eventfd/timerfd/signalfd, and sockets) a producer
                 * can re-arm the fd between the consumer draining it and the
                 * next epoll_wait call, so the zero-readiness sample that
                 * normally clears the latch is never observed. Treat those
                 * descriptors as level-triggered: their readiness is consumed
                 * by the owner and re-reported safely. Pipe/file ET keeps the
                 * latched edge semantics used by the existing selftests. */
                void *et_obj = NULL;
                u32 et_type = 0;
                bool latch = !sys_socket_handle(e->fd) &&
                             fs_fd_ipc((int)e->fd, &et_obj, &et_type,
                                       NULL) != 0;

                if (latch) {
                    u32 fresh = rev & ~e->latched;

                    e->latched = rev;
                    if (!fresh) {
                        i++;
                        continue;
                    }
                    rev = fresh | (rev & (FX_POLLERR | FX_POLLHUP));
                }
            }
            if (!rev) {
                i++;
                continue;
            }
            {
                struct lx_epoll_event out;

                out.events = rev;
                out.data = e->data;
                if (copy_to_user((u8 *)uevents +
                                 (usize)n * sizeof(struct lx_epoll_event),
                                 &out, sizeof(out)) != 0)
                    return -EFAULT;
                n++;
            }
            if (e->events & LX_EPOLLONESHOT)
                e->oneshot_off = true;
            i++;
        }
        if (n)
            return n;
        if (timeout_ms == 0 || (!infinite && time_uptime_ms() >= deadline))
            return 0;
        {
            u64 wait = 1;

            if (!infinite && deadline > time_uptime_ms()) {
                u64 rem = deadline - time_uptime_ms();

                if (rem < wait)
                    wait = rem;
                else if (rem > 10)
                    wait = 10;
            }
            sched_sleep_ms(wait ? wait : 1);
            net_poll();
        }
    }
}

static long linux_epoll_pwait_common(int epfd, void *uevents, int maxevents,
                                     int timeout_ms, const void *umask,
                                     u64 sigsetsize)
{
    struct task *t = sched_current();
    u32 saved = 0;
    bool masked = false;
    long ret;

    if (umask) {
        u64 mask64;

        if (sigsetsize != 8)
            return -EINVAL;
        if (copy_from_user(&mask64, umask, sizeof(mask64)) != 0)
            return -EFAULT;
        if (t) {
            saved = t->sig_blocked;
            t->sig_blocked = (u32)mask64 &
                ~(1u << (FX_SIGKILL - 1)) & ~(1u << (19 - 1));
            masked = true;
        }
    }
    ret = lx_epoll_wait_common(epfd, uevents, maxevents, timeout_ms);
    if (masked && t)
        t->sig_blocked = saved;
    return ret;
}

static long linux_epoll_pwait2_call(int epfd, void *uevents, int maxevents,
                                    const void *uts, const void *umask,
                                    u64 sigsetsize)
{
    int timeout_ms;

    if (!uts) {
        timeout_ms = -1;
    } else {
        int rc = linux_timespec_to_ms(uts, &timeout_ms);

        if (rc)
            return rc;
    }
    return linux_epoll_pwait_common(epfd, uevents, maxevents, timeout_ms,
                                    umask, sigsetsize);
}

static long linux_ppoll_call(void *ufds, unsigned int nfds, const void *uts,
                             const void *umask, u64 sigsetsize,
                             struct pt_regs *regs)
{
    struct task *t = sched_current();
    u32 saved = 0;
    bool masked = false;
    int timeout_ms;
    int rc;
    long ret;

    (void)regs;
    rc = linux_timespec_to_ms(uts, &timeout_ms);
    if (rc)
        return rc;
    if (umask) {
        u64 mask64;

        if (sigsetsize != 8)
            return -EINVAL;
        if (copy_from_user(&mask64, umask, sizeof(mask64)) != 0)
            return -EFAULT;
        if (t) {
            saved = t->sig_blocked;
            t->sig_blocked = (u32)mask64 &
                ~(1u << (FX_SIGKILL - 1)) & ~(1u << (19 - 1));
            masked = true;
        }
    }
    ret = linux_poll_call(ufds, nfds, timeout_ms);
    if (masked && t)
        t->sig_blocked = saved;
    return ret;
}

static long linux_select_call(int nfds, void *rfds, void *wfds, void *efds,
                              const void *utv)
{
    if (nfds < 0)
        return -EINVAL;
    if (nfds > 64)
        nfds = 64;
    return sys_select(nfds, (struct freax_fd_set *)rfds,
                      (struct freax_fd_set *)wfds,
                      (struct freax_fd_set *)efds,
                      (const struct freax_timeval *)utv);
}

static long linux_pselect6_call(int nfds, void *rfds, void *wfds, void *efds,
                                const void *uts, const void *usigmask,
                                struct pt_regs *regs)
{
    struct task *t = sched_current();
    u32 saved = 0;
    bool masked = false;
    long ret;

    (void)regs;
    if (nfds < 0)
        return -EINVAL;
    if (nfds > 64)
        nfds = 64;
    if (usigmask) {
        u64 wrapper[2];

        if (copy_from_user(wrapper, usigmask, sizeof(wrapper)) != 0)
            return -EFAULT;
        if (wrapper[0]) {
            u64 mask64;

            if (wrapper[1] != 8)
                return -EINVAL;
            if (copy_from_user(&mask64,
                               (const void *)(uintptr_t)wrapper[0],
                               sizeof(mask64)) != 0)
                return -EFAULT;
            if (t) {
                saved = t->sig_blocked;
                t->sig_blocked = (u32)mask64 &
                    ~(1u << (FX_SIGKILL - 1)) & ~(1u << (19 - 1));
                masked = true;
            }
        }
    }
    ret = sys_pselect6(nfds, (struct freax_fd_set *)rfds,
                       (struct freax_fd_set *)wfds,
                       (struct freax_fd_set *)efds,
                       (const struct freax_timespec *)uts, NULL);
    if (masked && t)
        t->sig_blocked = saved;
    return ret;
}

static long linux_fd_read(int fd, void *buf, usize len)
{
    if (sys_socket_handle((long)fd))
        return sys_recv((long)fd, buf, len);
    return sys_read(fd, buf, len);
}

static long linux_fd_write(int fd, const void *buf, usize len)
{
    if (sys_socket_handle((long)fd))
        return sys_send((long)fd, buf, len);
    return sys_write(fd, buf, len);
}

static long linux_readv_call(int fd, const struct freax_iovec *iov, int count)
{
    struct freax_iovec vec[FX_IOV_MAX];
    long total = 0;

    if (count <= 0 || count > FX_IOV_MAX || !iov)
        return -EINVAL;
    if (copy_from_user(vec, iov, (usize)count * sizeof(vec[0])) != 0)
        return -EFAULT;
    for (int i = 0; i < count; i++) {
        long n;

        if (!vec[i].len)
            continue;
        if (vec[i].len > (1u << 20))
            return total ? total : -EINVAL;
        n = linux_fd_read(fd, (void *)(uintptr_t)vec[i].base,
                          (usize)vec[i].len);
        if (n < 0)
            return total ? total : n;
        total += n;
        if ((u64)n < vec[i].len)
            break;
    }
    return total;
}

static long linux_writev_call(int fd, const struct freax_iovec *iov, int count)
{
    struct freax_iovec vec[FX_IOV_MAX];
    long total = 0;

    if (count <= 0 || count > FX_IOV_MAX || !iov)
        return -EINVAL;
    if (copy_from_user(vec, iov, (usize)count * sizeof(vec[0])) != 0)
        return -EFAULT;
    for (int i = 0; i < count; i++) {
        long n;

        if (!vec[i].len)
            continue;
        if (vec[i].len > (1u << 20))
            return total ? total : -EINVAL;
        n = linux_fd_write(fd, (const void *)(uintptr_t)vec[i].base,
                           (usize)vec[i].len);
        if (n < 0)
            return total ? total : n;
        total += n;
        if ((u64)n < vec[i].len)
            break;
    }
    return total;
}

static long linux_getdents64_call(int fd, void *dirp, usize count)
{
    char path[FS_PATH_MAX];
    char name[FS_NAME_MAX];
    u32 index;
    usize used = 0;
    long pos;

    if (count == 0)
        return -EINVAL;
    if (sys_socket_handle((long)fd))
        return -ENOTDIR;
    if (fs_fd_path(fd, path, sizeof(path)) != 0)
        return -EBADF;
    pos = fs_lseek(fd, 0, 1 /* SEEK_CUR */);
    if (pos < 0)
        return pos;
    index = (u32)pos;
    while (used < count) {
        struct {
            u64 ino;
            s64 off;
            u16 reclen;
            u8 type;
            u8 name[];
        } __attribute__((packed)) *dirent;
        u8 tmp[19 + FS_NAME_MAX];
        u32 vtype = 0;
        usize namelen, reclen;
        int ret = fs_readdir(path, index, name, sizeof(name), &vtype);

        if (ret < 0) {
            if (used == 0 && ret == -ENOENT)
                return 0;
            if (used == 0)
                return ret;
            break;
        }
        namelen = strlen(name) + 1;
        reclen = (19 + namelen + 7) & ~7ull;
        if (used + reclen > count)
            break;
        memset(tmp, 0, sizeof(tmp));
        dirent = (void *)tmp;
        dirent->ino = (u64)index + 1;
        dirent->off = (s64)(index + 1);
        dirent->reclen = (u16)reclen;
        dirent->type = (ret == 1 || vtype == 1) ? 4 : 8;
        memcpy(dirent->name, name, namelen);
        if (copy_to_user((u8 *)dirp + used, tmp, reclen) != 0)
            return used ? (long)used : -EFAULT;
        used += reclen;
        index++;
    }
    if (used > 0)
        (void)fs_lseek(fd, (long)index, 0 /* SEEK_SET */);
    return (long)used;
}

static long linux_pipe2_call(int *upipe, int flags)
{
    long r;

    if (flags & ~(LX_O_NONBLOCK | LX_O_CLOEXEC))
        return -EINVAL;
    r = sys_pipe(upipe);
    if (r < 0)
        return r;
    if (flags & (LX_O_NONBLOCK | LX_O_CLOEXEC)) {
        int fds[2];

        if (copy_from_user(fds, upipe, sizeof(fds)) == 0) {
            if (flags & LX_O_NONBLOCK) {
                fs_fcntl(fds[0], FX_F_SETFL, FX_O_NONBLOCK);
                fs_fcntl(fds[1], FX_F_SETFL, FX_O_NONBLOCK);
            }
            if (flags & LX_O_CLOEXEC) {
                fs_fd_set_cloexec(fds[0], 1);
                fs_fd_set_cloexec(fds[1], 1);
            }
        }
    }
    return 0;
}

static long linux_eventfd2_call(int initval, int flags)
{
    int fxflags = 0;

    if (flags & ~(LX_EFD_SEMAPHORE | LX_EFD_NONBLOCK | LX_EFD_CLOEXEC))
        return -EINVAL;
    if (flags & LX_EFD_NONBLOCK)
        fxflags |= FX_EFD_NONBLOCK;
    if (flags & LX_EFD_SEMAPHORE)
        fxflags |= FX_EFD_SEMAPHORE;
    return sys_eventfd(initval, fxflags);
}

static long linux_timerfd_create_call(int clockid, int flags)
{
    int fxclock, fxflags = 0;

    if (clockid == 0)
        fxclock = FREAX_CLOCK_REALTIME;
    else if (clockid == 1 || clockid == 7)
        fxclock = FREAX_CLOCK_MONOTONIC;
    else
        return -EINVAL;
    if (flags & ~(LX_TFD_NONBLOCK | LX_TFD_CLOEXEC))
        return -EINVAL;
    if (flags & LX_TFD_NONBLOCK)
        fxflags |= FX_TFD_NONBLOCK;
    return sys_timerfd_create(fxclock, fxflags);
}

struct linux_itimerspec {
    struct freax_timespec it_interval;
    struct freax_timespec it_value;
};

static int linux_timespec_to_ns(const struct freax_timespec *ts, u64 *out)
{
    if (ts->sec < 0 || ts->nsec < 0 || ts->nsec >= 1000000000ll)
        return -EINVAL;
    if (ts->sec > 1000000000ll)
        return -EOVERFLOW;
    *out = (u64)ts->sec * 1000000000ull + (u64)ts->nsec;
    return 0;
}

static void linux_ns_to_timespec(u64 ns, struct freax_timespec *ts)
{
    ts->sec = (s64)(ns / 1000000000ull);
    ts->nsec = (s64)(ns % 1000000000ull);
}

static long linux_timerfd_settime_call(int fd, int flags, const void *unew,
                                       void *uold)
{
    struct linux_itimerspec kn, ko;
    u64 value_ns = 0, interval_ns = 0;
    int rc;

    if (flags & ~1)
        return -EINVAL;
    if (!unew)
        return -EFAULT;
    if (copy_from_user(&kn, unew, sizeof(kn)) != 0)
        return -EFAULT;
    rc = linux_timespec_to_ns(&kn.it_value, &value_ns);
    if (rc)
        return rc;
    rc = linux_timespec_to_ns(&kn.it_interval, &interval_ns);
    if (rc)
        return rc;
    if (uold) {
        u64 rem = 0, interval = 0;

        rc = sys_timerfd_gettime_ns(fd, &rem, &interval);
        if (rc)
            return rc;
        memset(&ko, 0, sizeof(ko));
        linux_ns_to_timespec(rem, &ko.it_value);
        linux_ns_to_timespec(interval, &ko.it_interval);
        if (copy_to_user(uold, &ko, sizeof(ko)) != 0)
            return -EFAULT;
    }
    return sys_timerfd_settime_abs(fd, flags, value_ns, interval_ns);
}

static long linux_timerfd_gettime_call(int fd, void *uold)
{
    struct linux_itimerspec ko;
    u64 rem = 0, interval = 0;
    long rc;

    if (!uold)
        return -EFAULT;
    rc = sys_timerfd_gettime_ns(fd, &rem, &interval);
    if (rc)
        return rc;
    memset(&ko, 0, sizeof(ko));
    linux_ns_to_timespec(rem, &ko.it_value);
    linux_ns_to_timespec(interval, &ko.it_interval);
    return copy_to_user(uold, &ko, sizeof(ko)) == 0 ? 0 : -EFAULT;
}

static long linux_prctl_call(int option, u64 a2, u64 a3, u64 a4, u64 a5)
{
    if (option == FX_PR_SET_NAME) { /* Linux PR_SET_NAME: 16-byte comm */
        struct task *t = sched_current();
        char name[16];

        if (!t)
            return -ESRCH;
        if (copy_user_string(name, (const char *)(uintptr_t)a2) < 0)
            return -EFAULT;
        name[15] = 0;
        strlcpy(t->name, name, sizeof(t->name));
        return 0;
    }
    if (option == FX_PR_GET_NAME) { /* Linux PR_GET_NAME: 16-byte comm */
        struct task *t = sched_current();
        char name[16];

        if (!t)
            return -ESRCH;
        if (!a2)
            return -EFAULT;
        memset(name, 0, sizeof(name));
        strlcpy(name, t->name, sizeof(name));
        return copy_to_user((void *)(uintptr_t)a2, name, sizeof(name)) == 0 ?
               0 : -EFAULT;
    }
    if (option == 38) /* PR_SET_NO_NEW_PRIVS */
        return 0;
    if (option == 39) { /* PR_GET_NO_NEW_PRIVS */
        u32 v = 1;

        if (!a2)
            return -EFAULT;
        return copy_to_user((void *)(uintptr_t)a2, &v,
                            sizeof(v)) == 0 ? 0 : -EFAULT;
    }
    if (option == 21) /* PR_GET_SECCOMP */
        return 0;
    return -EINVAL;
}

struct linux_cap_header {
    u32 version;
    int pid;
};

struct linux_cap_data {
    u32 effective;
    u32 permitted;
    u32 inheritable;
};

static long linux_capget_call(void *hdrp, void *datap)
{
    struct linux_cap_header hdr;
    struct linux_cap_data data[2];
    u32 nsets;

    if (!hdrp || !datap)
        return -EFAULT;
    if (copy_from_user(&hdr, hdrp, sizeof(hdr)) != 0)
        return -EFAULT;
    if (hdr.version == 0x19980330u) {
        nsets = 1;
    } else if (hdr.version == 0x20071026u || hdr.version == 0x20080522u) {
        nsets = 2;
    } else {
        hdr.version = 0x20080522u;
        (void)copy_to_user(hdrp, &hdr, sizeof(hdr));
        return -EINVAL;
    }
    memset(data, 0, sizeof(data));
    for (u32 i = 0; i < nsets; i++) {
        data[i].effective = 0xffffffffu;
        data[i].permitted = 0xffffffffu;
        data[i].inheritable = 0xffffffffu;
    }
    if (copy_to_user(datap, data, (usize)nsets * sizeof(data[0])) != 0)
        return -EFAULT;
    return 0;
}

static long linux_capset_call(void *hdrp, const void *datap)
{
    struct linux_cap_header hdr;
    u32 nsets;

    if (!hdrp || !datap)
        return -EFAULT;
    if (copy_from_user(&hdr, hdrp, sizeof(hdr)) != 0)
        return -EFAULT;
    if (hdr.version == 0x19980330u)
        nsets = 1;
    else if (hdr.version == 0x20071026u || hdr.version == 0x20080522u)
        nsets = 2;
    else {
        hdr.version = 0x20080522u;
        (void)copy_to_user(hdrp, &hdr, sizeof(hdr));
        return -EINVAL;
    }
    (void)nsets;
    return 0;
}

static long linux_sysinfo_call(struct linux_sysinfo *out)
{
    struct linux_sysinfo si;
    struct meminfo mi;
    u32 tasks;

    if (!out)
        return -EFAULT;
    memset(&mi, 0, sizeof(mi));
    mm_get_info(&mi);
    memset(&si, 0, sizeof(si));
    si.uptime = (s64)(time_uptime_ms() / 1000ull);
    si.totalram = mi.total_bytes;
    si.freeram = mi.free_bytes;
    tasks = sched_task_count();
    si.procs = (u16)(tasks > 65535u ? 65535u : tasks);
    si.mem_unit = 1;
    return copy_to_user(out, &si, sizeof(si)) == 0 ? 0 : -EFAULT;
}

static long linux_clock_id_map(u32 clockid, u32 *fxid)
{
    if (clockid == 0 || clockid == 5 || clockid == 8) {
        *fxid = FREAX_CLOCK_REALTIME;
        return 0;
    }
    if (clockid == 1 || clockid == 4 || clockid == 6 || clockid == 7 ||
        clockid == 9 || clockid == 10 || clockid == 11) {
        *fxid = FREAX_CLOCK_MONOTONIC;
        return 0;
    }
    return -EINVAL;
}

static long linux_clock_getres_call(u32 clockid, void *out)
{
    u32 fxid;
    long r = linux_clock_id_map(clockid, &fxid);

    if (r < 0)
        return r;
    return sys_clock_getres(fxid, (struct freax_timespec *)out);
}

static long linux_clock_nanosleep_call(u32 clockid, int flags, const void *req,
                                       void *rem)
{
    u32 fxid;
    long r = linux_clock_id_map(clockid, &fxid);

    if (r < 0)
        return r;
    return sys_clock_nanosleep(fxid, flags,
                               (const struct freax_timespec *)req,
                               (struct freax_timespec *)rem);
}

struct linux_abi_statfs {
    s64 f_type;
    s64 f_bsize;
    s64 f_blocks;
    s64 f_bfree;
    s64 f_bavail;
    s64 f_files;
    s64 f_ffree;
    s32 f_fsid[2];
    s64 f_namelen;
    s64 f_frsize;
    s64 f_flags;
    s64 f_spare[4];
};

static long linux_copy_statfs(const struct freax_statfs *st, void *uout)
{
    struct linux_abi_statfs out;

    if (!uout)
        return -EFAULT;
    memset(&out, 0, sizeof(out));
    out.f_type = (s64)(u32)st->type;
    out.f_bsize = (s64)(u32)st->bsize;
    out.f_blocks = (s64)st->blocks;
    out.f_bfree = (s64)st->bfree;
    out.f_bavail = (s64)st->bavail;
    out.f_files = (s64)st->files;
    out.f_ffree = (s64)st->ffree;
    out.f_fsid[0] = (s32)(u32)st->fsid;
    out.f_fsid[1] = (s32)(u32)(st->fsid >> 32);
    out.f_namelen = (s64)(u32)st->namelen;
    out.f_frsize = (s64)(u32)st->frsize;
    out.f_flags = 0;
    return copy_to_user(uout, &out, sizeof(out)) == 0 ? 0 : -EFAULT;
}

static long linux_readlink_compat(int dirfd, const char *path, char *buf,
                                  usize cap, int use_at)
{
    char upath[FS_PATH_MAX];
    struct task *t = sched_current();
    const char *target = NULL;

    if (!path || !buf)
        return -EINVAL;
    if (copy_user_string(upath, path) != 0)
        return -EFAULT;
    if (!strcmp(upath, "/proc/self/exe") ||
        !strcmp(upath, "/proc/thread-self/exe")) {
        target = (t && t->exe_path[0]) ? t->exe_path : "/bin/unknown";
    } else if (!strcmp(upath, "/proc/self/cwd")) {
        target = t ? t->cwd : "/";
    } else if (!strncmp(upath, "/proc/self/fd/", 14)) {
        int fd = atoi(upath + 14);
        char fpath[FS_PATH_MAX];

        if (fd >= 0 && fs_fd_path(fd, fpath, sizeof(fpath)) == 0) {
            usize n = strlen(fpath);

            if (n > cap)
                n = cap;
            return copy_to_user(buf, fpath, n) == 0 ? (long)n : -EFAULT;
        }
        return -ENOENT;
    }
    if (target) {
        usize n = strlen(target);

        if (n > cap)
            n = cap;
        return copy_to_user(buf, target, n) == 0 ? (long)n : -EFAULT;
    }
    if (use_at)
        return sys_readlinkat(dirfd, path, buf, cap);
    return sys_readlink(path, buf, cap);
}

struct linux_user_timespec {
    s64 tv_sec;
    s64 tv_nsec;
};

static long linux_futex_timeout_ms(u64 timeout_ptr, bool absolute,
                                   bool realtime)
{
    struct linux_user_timespec ts;
    s64 dsec, dnsec;
    u64 ms;

    if (copy_from_user(&ts, (const void *)(uintptr_t)timeout_ptr,
                       sizeof(ts)) != 0)
        return -EFAULT;
    if (ts.tv_sec < 0 || ts.tv_nsec < 0 || ts.tv_nsec >= 1000000000)
        return -EINVAL;
    dsec = ts.tv_sec;
    dnsec = ts.tv_nsec;
    if (absolute) {
        u64 uptime = time_uptime_ns();
        s64 now_sec;
        s64 now_nsec = (s64)(uptime % 1000000000ull);

        if (realtime)
            now_sec = (s64)time_wall_unix();
        else {
            now_sec = (s64)(uptime / 1000000000ull);
            now_nsec = (s64)(uptime % 1000000000ull);
        }
        dsec -= now_sec;
        dnsec -= now_nsec;
        if (dnsec < 0) {
            dsec--;
            dnsec += 1000000000;
        }
        if (dsec < 0 || (dsec == 0 && dnsec <= 0))
            return 0;
    } else if (dsec == 0 && dnsec <= 0) {
        return 0;
    }
    if (dsec > 60 * 86400)
        dsec = 60 * 86400;
    ms = (u64)dsec * 1000ull + ((u64)dnsec + 999999ull) / 1000000ull;
    if (!ms)
        ms = 1;
    return (long)ms;
}
static long linux_futex_expired(u64 uaddr, u32 value)
{
    u32 cur;

    if (copy_from_user(&cur, (const void *)(uintptr_t)uaddr,
                       sizeof(cur)) != 0)
        return -EFAULT;
    return cur == value ? -ETIMEDOUT : -EAGAIN;
}

static long linux_futex_call(u64 uaddr, u32 op, u32 val, u64 timeout_arg,
                             u64 uaddr2, u32 val3)
{
    struct task *t = sched_current();
    u32 cmd = op & 0x3fu;
    bool realtime = (op & 0x100u) != 0;
    bool shared = (op & 0x80u) == 0;
    long ms;

    if (!t || !t->mm)
        return -ESRCH;
    if ((uaddr & 3) || !user_range_ok(uaddr, sizeof(u32)))
        return -EFAULT;
    switch (cmd) {
    case 0: /* FUTEX_WAIT (relative timeout) */
        if (!timeout_arg)
            return futex_wait(t->mm, uaddr, val, shared);
        ms = linux_futex_timeout_ms(timeout_arg, false, false);
        if (ms < 0)
            return ms;
        if (ms == 0)
            return linux_futex_expired(uaddr, val);
        return futex_wait_timeout(t->mm, uaddr, val, (u64)ms, shared);
    case 1: /* FUTEX_WAKE */
        return futex_wake(t->mm, uaddr, val, shared);
    case 3: /* FUTEX_REQUEUE: val=wake, timeout_arg=val2 requeue */
        return futex_requeue_wake(t->mm, uaddr, val, (u32)timeout_arg,
                                  uaddr2, shared);
    case 4: { /* FUTEX_CMP_REQUEUE: val3 is compare value */
        u32 cur;

        if (copy_from_user(&cur, (const void *)(uintptr_t)uaddr,
                           sizeof(cur)) != 0)
            return -EFAULT;
        if (cur != val3)
            return -EAGAIN;
        return futex_requeue_wake(t->mm, uaddr, val, (u32)timeout_arg,
                                  uaddr2, shared);
    }
    case 9: /* FUTEX_WAIT_BITSET (absolute timeout) */
        if (!val3)
            return -EINVAL;
        if (!timeout_arg)
            return futex_wait(t->mm, uaddr, val, shared);
        ms = linux_futex_timeout_ms(timeout_arg, true, realtime);
        if (ms < 0)
            return ms;
        if (ms == 0)
            return linux_futex_expired(uaddr, val);
        return futex_wait_timeout(t->mm, uaddr, val, (u64)ms, shared);
    case 10: /* FUTEX_WAKE_BITSET */
        if (!val3)
            return -EINVAL;
        return futex_wake(t->mm, uaddr, val, shared);
    default:
        pr_err("linux-abi: unsupported futex op=%x pid=%d\n", op,
               t->pid);
        return -ENOSYS;
    }
}

static long linux_wait4_call(pid_t pid, int *ustatus, int options)
{
    struct task *t = sched_current();
    int raw = 0;
    int status;
    int ret;

    if (!t)
        return -ESRCH;
    if (ustatus && !user_range_ok((u64)(uintptr_t)ustatus, sizeof(int)))
        return -EFAULT;
    if (options & ~FX_WNOHANG)
        return -EINVAL;
    if (pid > 0 && !pidns_lookup_global(t->pid_ns, pid, &pid))
        return -ECHILD;
    ret = (options & FX_WNOHANG) ? sched_wait_nowait(pid, &raw) :
                                   sched_wait(pid, &raw);
    if (ret > 0) {
        status = (raw & 0xff) << 8; /* Linux wait status: normal exit */
        if (ustatus && copy_to_user(ustatus, &status, sizeof(status)) != 0)
            return -EFAULT;
    }
    return ret;
}

static long linux_abi_dispatch(struct pt_regs *regs, struct task *task)
{
    long ret;
    u64 nr = regs->rax;

    if (task) {
        task->dbg_sysno = nr;
        task->dbg_a0 = regs->rdi;
        task->dbg_a1 = regs->rsi;
        task->dbg_a2 = regs->rdx;
        task->dbg_a3 = regs->r10;
        task->dbg_rip = regs->rip;
    }
    switch (nr) {
    case 0: /* read */
        ret = linux_fd_read((int)regs->rdi, (void *)(uintptr_t)regs->rsi,
                            (usize)regs->rdx);
        break;
    case 1: /* write */
        ret = linux_fd_write((int)regs->rdi,
                             (const void *)(uintptr_t)regs->rsi,
                             (usize)regs->rdx);
        break;
    case 2: /* open */
        ret = sys_openat(FX_AT_FDCWD, (const char *)(uintptr_t)regs->rdi,
                         (int)regs->rsi, (int)regs->rdx);
        break;
    case 3: /* close */
        ret = sys_close((int)regs->rdi);
        break;
    case 4: /* stat */
        ret = linux_stat_path_compat(FX_AT_FDCWD,
                                     (const char *)(uintptr_t)regs->rdi,
                                     (struct linux_abi_stat *)(uintptr_t)regs->rsi);
        break;
    case 5: /* fstat */
        ret = linux_fstat_fd_call((int)regs->rdi,
                                  (void *)(uintptr_t)regs->rsi);
        break;
    case 6: /* lstat */
        ret = linux_stat_path_compat(FX_AT_FDCWD,
                                     (const char *)(uintptr_t)regs->rdi,
                                     (struct linux_abi_stat *)(uintptr_t)regs->rsi);
        break;
    case 7: /* poll */
        ret = linux_poll_call((void *)(uintptr_t)regs->rdi,
                              (unsigned int)regs->rsi, (int)regs->rdx);
        break;
    case 8: /* lseek */
        ret = fs_lseek((int)regs->rdi, (long)regs->rsi, (int)regs->rdx);
        break;
    case 9: { /* mmap */
        u64 addr = regs->rdi;
        u64 len = regs->rsi;
        u64 prot = regs->rdx;
        u64 flags = regs->r10;
        int fd = (int)(long)regs->r8;
        u64 off = regs->r9;

        if (!task || !task->mm || !len)
            ret = -EINVAL;
        else if (fd >= 0 && !(flags & FREAX_MAP_ANONYMOUS))
            ret = sys_mmap_file_addr(addr, fd, off, len, prot, flags);
        else {
            u64 va = mm_mmap(task->mm, addr, len, (u32)prot, flags);
            ret = va ? (long)va : -ENOMEM;
        }
        break;
    }
    case 10: /* mprotect */
        ret = sys_protect(regs->rdi, regs->rsi, regs->rdx);
        break;
    case 11: /* munmap */
        ret = sys_unmap(regs->rdi, regs->rsi);
        break;
    case 12: /* brk */
        if (!task || !task->mm)
            ret = -EINVAL;
        else if (regs->rdi > task->mm->brk_end &&
                 rlimit_as_blocks(task, regs->rdi - task->mm->brk_end))
            ret = (long)task->mm->brk_end;
        else
            ret = (long)mm_brk(task->mm, regs->rdi);
        break;
    case 13: { /* rt_sigaction */
        struct linux_sigaction lac;
        struct linux_sigaction lold;
        int sig = (int)regs->rdi;

        if (!task || regs->r10 != 8) {
            ret = -EINVAL;
            break;
        }
        if (sig <= 0 || sig >= 64 || sig == FX_SIGKILL || sig == 19) {
            ret = -EINVAL;
            break;
        }
        if (regs->rdx) {
            memset(&lold, 0, sizeof(lold));
            lold.handler = task->sig_handler[sig];
            lold.restorer = task->sig_restorer[sig];
            lold.mask = task->sig_mask[sig];
            lold.flags = linux_sig_flags_from_freax(task->sig_flags[sig]);
            if (copy_to_user((void *)(uintptr_t)regs->rdx, &lold,
                             sizeof(lold)) != 0) {
                ret = -EFAULT;
                break;
            }
        }
        if (regs->rsi) {
            u64 handler;

            if (copy_from_user(&lac, (const void *)(uintptr_t)regs->rsi,
                               sizeof(lac)) != 0) {
                ret = -EFAULT;
                break;
            }
            handler = lac.handler;
            /* Freax has no distinct SIG_IGN representation and would jump
             * to address 1 if stored as a handler; treat it as no handler. */
            if (handler == 1)
                handler = 0;
            task->sig_handler[sig] = handler;
            task->sig_restorer[sig] = handler ? lac.restorer : 0;
            task->sig_flags[sig] = handler ?
                linux_sig_flags_to_freax(lac.flags) : 0;
            task->sig_mask[sig] = handler ? (lac.mask & 0x7fffffffULL) : 0;
        }
        ret = 0;
        break;
    }
    case 14: { /* rt_sigprocmask */
        u64 oldmask, newmask;

        if (!task || regs->r10 != 8) {
            ret = -EINVAL;
            break;
        }
        oldmask = (u64)task->sig_blocked;
        if (regs->rdx &&
            copy_to_user((void *)(uintptr_t)regs->rdx, &oldmask,
                         sizeof(oldmask)) != 0) {
            ret = -EFAULT;
            break;
        }
        if (regs->rsi) {
            u32 val;
            int how = (int)regs->rdi;

            if (copy_from_user(&newmask, (const void *)(uintptr_t)regs->rsi,
                               sizeof(newmask)) != 0) {
                ret = -EFAULT;
                break;
            }
            val = (u32)newmask;
            val &= ~(1u << (FX_SIGKILL - 1));
            val &= ~(1u << (19 - 1));
            if (how == FX_SIG_BLOCK)
                task->sig_blocked |= val;
            else if (how == FX_SIG_UNBLOCK)
                task->sig_blocked &= ~val;
            else if (how == FX_SIG_SETMASK)
                task->sig_blocked = val;
            else {
                ret = -EINVAL;
                break;
            }
        }
        ret = 0;
        break;
    }
    case 15: /* rt_sigreturn */
        if (linux_signal_return(task, regs) != 0)
            sched_exit(128 + FREAX_SIGSEGV);
        return (long)regs->rax;
    case 16: /* ioctl */
        ret = linux_ioctl_call((int)regs->rdi, (unsigned long)regs->rsi,
                               (unsigned long)regs->rdx);
        break;
    case 17: /* pread64 */
        ret = sys_pread64((int)regs->rdi, (void *)(uintptr_t)regs->rsi,
                          (usize)regs->rdx, (long)regs->r10);
        break;
    case 18: /* pwrite64 */
        ret = sys_pwrite64((int)regs->rdi, (const void *)(uintptr_t)regs->rsi,
                           (usize)regs->rdx, (long)regs->r10);
        break;
    case 19: /* readv */
        ret = linux_readv_call((int)regs->rdi,
                               (const struct freax_iovec *)(uintptr_t)regs->rsi,
                               (int)regs->rdx);
        break;
    case 20: /* writev */
        ret = linux_writev_call((int)regs->rdi,
                                (const struct freax_iovec *)(uintptr_t)regs->rsi,
                                (int)regs->rdx);
        break;
    case 22: /* pipe */
        ret = sys_pipe((int *)(uintptr_t)regs->rdi);
        break;
    case 23: /* select */
        ret = linux_select_call((int)regs->rdi,
                                (void *)(uintptr_t)regs->rsi,
                                (void *)(uintptr_t)regs->rdx,
                                (void *)(uintptr_t)regs->r10,
                                (const void *)(uintptr_t)regs->r8);
        break;
    case 25: /* mremap */
        ret = sys_mremap(regs->rdi, regs->rsi, regs->rdx, regs->r10,
                         regs->r8);
        break;
    case 28: /* madvise */
        ret = sys_madvise(regs->rdi, regs->rsi, (int)regs->rdx);
        break;
    case 34: /* pause */
        ret = sys_pause();
        break;
    case 36: /* getitimer */
        ret = sys_getitimer((int)regs->rdi,
                            (struct freax_itimerval *)(uintptr_t)regs->rsi);
        break;
    case 37: /* alarm */
        ret = sys_alarm((unsigned int)regs->rdi);
        break;
    case 38: /* setitimer */
        ret = sys_setitimer((int)regs->rdi,
                            (const struct freax_itimerval *)(uintptr_t)regs->rsi,
                            (struct freax_itimerval *)(uintptr_t)regs->rdx);
        break;
    case 21: /* access */
        ret = sys_access((const char *)(uintptr_t)regs->rdi, (int)regs->rsi);
        break;
    case 24: /* sched_yield */
        ret = sys_yield();
        break;
    case 32: /* dup */
        ret = fs_dup((int)regs->rdi);
        break;
    case 33: /* dup2 */
        ret = sys_dup2((int)regs->rdi, (int)regs->rsi);
        break;
    case 35: /* nanosleep */
        ret = sys_sleep((const struct freax_timespec *)(uintptr_t)regs->rdi,
                        (struct freax_timespec *)(uintptr_t)regs->rsi);
        break;
    case 39:
        ret = sys_getpid();
        break;
    case 41: /* socket */
        ret = linux_socket_call((int)regs->rdi, (int)regs->rsi,
                                (int)regs->rdx);
        break;
    case 42: /* connect */
        ret = linux_connect_call((int)regs->rdi,
                                 (const void *)(uintptr_t)regs->rsi,
                                 regs->rdx, regs);
        break;
    case 43: /* accept */
        ret = linux_accept_call((int)regs->rdi,
                                (void *)(uintptr_t)regs->rsi, regs->rdx, 0,
                                regs);
        break;
    case 44: /* sendto */
        ret = linux_sendto_call((int)regs->rdi,
                                (const void *)(uintptr_t)regs->rsi,
                                (usize)regs->rdx, (int)regs->r10,
                                (const void *)(uintptr_t)regs->r8, regs->r9,
                                regs);
        break;
    case 45: /* recvfrom */
        ret = linux_recvfrom_call((int)regs->rdi,
                                  (void *)(uintptr_t)regs->rsi,
                                  (usize)regs->rdx, (int)regs->r10,
                                  (void *)(uintptr_t)regs->r8, regs->r9, regs);
        break;
    case 46: /* sendmsg */
        ret = linux_sendmsg_call((int)regs->rdi,
                                 (const void *)(uintptr_t)regs->rsi,
                                 (int)regs->rdx, regs);
        break;
    case 47: /* recvmsg */
        ret = linux_recvmsg_call((int)regs->rdi,
                                 (void *)(uintptr_t)regs->rsi,
                                 (int)regs->rdx, regs);
        break;
    case 48: /* shutdown */
        if (sys_socket_handle((long)(int)regs->rdi))
            ret = sys_socket_shutdown((long)(int)regs->rdi, (int)regs->rsi);
        else if (linux_fd_is_unix((int)regs->rdi))
            ret = 0;
        else
            ret = -EBADF;
        break;
    case 49: /* bind */
        ret = linux_bind_call((int)regs->rdi,
                              (const void *)(uintptr_t)regs->rsi, regs->rdx);
        break;
    case 50: /* listen */
        if (sys_socket_handle((long)(int)regs->rdi))
            ret = sys_listen((long)(int)regs->rdi, (int)regs->rsi);
        else if (linux_fd_is_unix((int)regs->rdi))
            ret = sys_unix_listen((int)regs->rdi, (int)regs->rsi);
        else
            ret = -EBADF;
        break;
    case 51: /* getsockname */
        ret = linux_getname_call((int)regs->rdi,
                                 (void *)(uintptr_t)regs->rsi, regs->rdx,
                                 false, regs);
        break;
    case 52: /* getpeername */
        ret = linux_getname_call((int)regs->rdi,
                                 (void *)(uintptr_t)regs->rsi, regs->rdx,
                                 true, regs);
        break;
    case 53: /* socketpair */
        ret = linux_socketpair_call((int)regs->rdi, (int)regs->rsi,
                                    (int)regs->rdx,
                                    (int *)(uintptr_t)regs->r10);
        break;
    case 54: /* setsockopt */
        ret = linux_setsockopt_call((int)regs->rdi, (int)regs->rsi,
                                    (int)regs->rdx,
                                    (const void *)(uintptr_t)regs->r10,
                                    (u32)regs->r8, regs);
        break;
    case 55: /* getsockopt */
        ret = linux_getsockopt_call((int)regs->rdi, (int)regs->rsi,
                                    (int)regs->rdx,
                                    (void *)(uintptr_t)regs->r10, regs->r8,
                                    regs);
        break;
    case 56: { /* clone */
        u64 lf = regs->rdi;
        u64 fx = 0;

        if (!(lf & 0x00000100ull)) {
            /* Linux fork-like clone (no CLONE_VM, child stack possibly 0):
             * glibc fork() uses this path.  It needs a full mm fork rather
             * than the thread clone path. */
            u64 ff = 0;

            if (lf & 0x00100000ull) ff |= FX_CLONE_PARENT_SETTID;
            if (lf & 0x01000000ull) ff |= FX_CLONE_CHILD_SETTID;
            if (lf & 0x00200000ull) ff |= FX_CLONE_CHILD_CLEARTID;
            if ((ff & FX_CLONE_PARENT_SETTID) && regs->r8 &&
                !user_range_writable(regs->r8, sizeof(pid_t))) {
                ret = -EFAULT;
                break;
            }
            if ((ff & (FX_CLONE_CHILD_SETTID | FX_CLONE_CHILD_CLEARTID)) &&
                regs->r10 &&
                !user_range_writable(regs->r10, sizeof(pid_t))) {
                ret = -EFAULT;
                break;
            }
            ret = user_fork_current_ex(regs, ff, regs->r8, regs->r10);
            break;
        }
        if (lf & 0x00000100ull) fx |= FX_CLONE_VM;
        if (lf & 0x00000400ull) fx |= FX_CLONE_FILES;
        if (lf & 0x00010000ull) fx |= FX_CLONE_THREAD;
        if (lf & 0x00080000ull) fx |= FX_CLONE_SETTLS;
        if (lf & 0x00100000ull) fx |= FX_CLONE_PARENT_SETTID;
        if (lf & 0x00200000ull) fx |= FX_CLONE_CHILD_CLEARTID;
        if (lf & 0x01000000ull) fx |= FX_CLONE_CHILD_SETTID;
        if (lf & 0x00004000ull) fx |= FX_CLONE_VFORK;
        ret = sys_clone(regs, fx, regs->rsi, regs->r8, regs->rdx,
                        regs->r10);
        break;
    }
    case 57: /* fork */
        ret = sys_fork(regs);
        break;
    case 59: /* execve */
        ret = sys_execve(regs, (const char *)(uintptr_t)regs->rdi);
        break;
    case 60: /* exit (current thread) */
        sys_exit((int)regs->rdi);
        regs->rax = 0;
        return 0;
    case 231: /* exit_group */
        sys_exit_group((int)regs->rdi);
        regs->rax = 0;
        return 0;
    case 61: /* wait4 */
        ret = linux_wait4_call((pid_t)regs->rdi,
                               (int *)(uintptr_t)regs->rsi,
                               (int)regs->rdx);
        break;
    case 62: /* kill */
        ret = sys_kill((pid_t)regs->rdi, (int)regs->rsi);
        break;
    case 63: /* uname: report Linux identity for Linux-ABI binaries */
    {
        struct freax_utsname u;

        memset(&u, 0, sizeof(u));
        strlcpy(u.sysname, "Linux", sizeof(u.sysname));
        strlcpy(u.nodename, sys_hostname, sizeof(u.nodename));
        strlcpy(u.release, "6.4.0-freax", sizeof(u.release));
        strlcpy(u.version, "#1 SMP Freax 1.1.0", sizeof(u.version));
        strlcpy(u.machine, "x86_64", sizeof(u.machine));
        strlcpy(u.domainname, "(none)", sizeof(u.domainname));
        ret = copy_to_user((void *)(uintptr_t)regs->rdi, &u,
                           sizeof(u)) == 0 ? 0 : -EFAULT;
        break;
    }
    case 72: /* fcntl */
        if ((int)regs->rsi == 0 || (int)regs->rsi == 1030) {
            /* F_DUPFD / F_DUPFD_CLOEXEC */
            long minfd = (long)regs->rdx;
            int nfd = -1;

            if (sys_socket_handle((long)(int)regs->rdi))
                ret = -EBADF;
            else if (minfd < 0 || minfd >= FS_MAX_FDS)
                ret = -EINVAL;
            else {
                nfd = fs_dup((int)regs->rdi);
                if (nfd >= 0 && nfd < minfd) {
                    int hi = fs_dup_min((int)regs->rdi, (int)minfd,
                                        (int)regs->rsi == 1030);
                    fs_close(nfd);
                    if (hi < 0)
                        ret = hi;
                    else
                        ret = hi;
                } else if (nfd >= 0) {
                    if ((int)regs->rsi == 1030)
                        fs_fd_set_cloexec(nfd, 1);
                    ret = nfd;
                } else {
                    ret = nfd;
                }
                if ((int)regs->rsi == 1030 && ret >= 0)
                    fs_fd_set_cloexec((int)ret, 1);
            }
        } else if ((int)regs->rsi == 1033) { /* F_ADD_SEALS (accepted no-op) */
            ret = 0;
        } else if ((int)regs->rsi == 1034) { /* F_GET_SEALS */
            ret = 0;
        } else if ((int)regs->rsi == 1) { /* F_GETFD */
            if (sys_socket_handle((long)(int)regs->rdi))
                ret = 0;
            else
                ret = fs_fd_get_cloexec((int)regs->rdi);
        } else if ((int)regs->rsi == 2) { /* F_SETFD */
            if (sys_socket_handle((long)(int)regs->rdi))
                ret = 0;
            else
                ret = fs_fd_set_cloexec((int)regs->rdi, (int)regs->rdx & 1);
        } else if ((int)regs->rsi == 5 || (int)regs->rsi == 36) {
            /* F_GETLK / F_OFD_GETLK: single-user kernel, report unlocked. */
            struct {
                s16 type;
                s16 whence;
                s32 pad;
                s64 start;
                s64 len;
                s32 pid;
                s32 pad2;
            } fl;

            if (copy_from_user(&fl, (const void *)(uintptr_t)regs->rdx,
                               sizeof(fl)) != 0)
                ret = -EFAULT;
            else {
                fl.type = 2; /* F_UNLCK */
                ret = copy_to_user((void *)(uintptr_t)regs->rdx, &fl,
                                   sizeof(fl)) == 0 ? 0 : -EFAULT;
            }
        } else if ((int)regs->rsi == 6 || (int)regs->rsi == 7 ||
                   (int)regs->rsi == 37 || (int)regs->rsi == 38) {
            /* F_SETLK / F_SETLKW / OFD variants: succeed (single user). */
            ret = 0;
        } else if (sys_socket_handle((long)(int)regs->rdi)) {
            ret = sys_socket_fcntl((long)(int)regs->rdi, (int)regs->rsi,
                                   (long)regs->rdx);
        } else {
            ret = fs_fcntl((int)regs->rdi, (int)regs->rsi, (long)regs->rdx);
        }
        break;
    case 73: /* flock */
        ret = 0;
        break;
    case 74: /* fsync */
    case 75: /* fdatasync */
        ret = fs_fsync((int)regs->rdi);
        break;
    case 76: /* truncate */
        ret = sys_truncate_path((const char *)(uintptr_t)regs->rdi,
                                (long)regs->rsi);
        break;
    case 77: /* ftruncate */
        ret = sys_ftruncate((int)regs->rdi, regs->rsi);
        break;
    case 79: /* getcwd */
        ret = linux_getcwd_call((char *)(uintptr_t)regs->rdi,
                                (usize)regs->rsi);
        break;
    case 80:
        ret = sys_chdir((const char *)(uintptr_t)regs->rdi);
        break;
    case 81: /* fchdir */
        ret = sys_fchdir((int)regs->rdi);
        break;
    case 82:
        ret = sys_rename((const char *)(uintptr_t)regs->rdi,
                         (const char *)(uintptr_t)regs->rsi);
        break;
    case 83:
        ret = sys_mkdir((const char *)(uintptr_t)regs->rdi);
        break;
    case 84: {
        char kpath[FS_PATH_MAX];
        ret = copy_user_string(kpath, (const char *)(uintptr_t)regs->rdi);
        if (ret == 0)
            ret = fs_rmdir(kpath);
        break;
    }
    case 87:
        ret = sys_unlink((const char *)(uintptr_t)regs->rdi);
        break;
    case 89:
        ret = linux_readlink_compat(FX_AT_FDCWD,
                                    (const char *)(uintptr_t)regs->rdi,
                                    (char *)(uintptr_t)regs->rsi,
                                    (usize)regs->rdx, 0);
        break;
    case 91: /* fchmod */
        ret = sys_fchmod((int)regs->rdi, (u32)regs->rsi);
        break;
    case 92: /* chown */
        ret = sys_chown((const char *)(uintptr_t)regs->rdi,
                        (u32)regs->rsi, (u32)regs->rdx);
        break;
    case 93: /* fchown */
        ret = sys_fchown((int)regs->rdi, (u32)regs->rsi, (u32)regs->rdx);
        break;
    case 94: /* lchown */
        ret = sys_chown((const char *)(uintptr_t)regs->rdi,
                        (u32)regs->rsi, (u32)regs->rdx);
        break;
    case 96:
        ret = sys_gettimeofday((struct freax_timeval *)(uintptr_t)regs->rdi,
                               (void *)(uintptr_t)regs->rsi);
        break;
    case 97: /* getrlimit */
        ret = sys_getrlimit((int)regs->rdi,
                            (struct freax_rlimit *)(uintptr_t)regs->rsi);
        break;
    case 99: /* sysinfo */
        ret = linux_sysinfo_call((struct linux_sysinfo *)(uintptr_t)regs->rdi);
        break;
    case 100: /* times */
        ret = sys_times((struct freax_tms *)(uintptr_t)regs->rdi);
        break;
    case 137: { /* statfs */
        struct freax_statfs fst;
        char full[FS_PATH_MAX];

        ret = copy_path((const char *)(uintptr_t)regs->rdi, full, sizeof(full));
        if (ret == 0)
            ret = fs_statfs(full, &fst);
        if (ret == 0)
            ret = linux_copy_statfs(&fst, (void *)(uintptr_t)regs->rsi);
        break;
    }
    case 138: { /* fstatfs */
        struct freax_statfs fst;

        ret = fs_fstatfs((int)regs->rdi, &fst);
        if (ret == 0)
            ret = linux_copy_statfs(&fst, (void *)(uintptr_t)regs->rsi);
        break;
    }
    case 102:
        ret = sys_getuid();
        break;
    case 104:
        ret = sys_getgid();
        break;
    case 105: /* setuid */
        ret = sys_setuid((u32)regs->rdi);
        break;
    case 106: /* setgid */
        ret = sys_setgid((u32)regs->rdi);
        break;
    case 107:
        ret = sys_geteuid();
        break;
    case 108:
        ret = sys_getegid();
        break;
    case 109: /* setpgid */
        ret = sys_setpgid((pid_t)regs->rdi, (pid_t)regs->rsi);
        break;
    case 110:
        ret = sys_getppid();
        break;
    case 111: /* getpgrp */
        ret = sys_getpgid(0);
        break;
    case 112: /* setsid */
        ret = sys_setsid();
        break;
    case 113: /* setreuid */
        ret = sys_setreuid((freax_u32)regs->rdi, (freax_u32)regs->rsi);
        break;
    case 114: /* setregid */
        ret = sys_setregid((freax_u32)regs->rdi, (freax_u32)regs->rsi);
        break;
    case 115: /* getgroups */
        ret = sys_getgroups((int)regs->rdi, (u32 *)(uintptr_t)regs->rsi);
        break;
    case 116: /* setgroups */
        ret = sys_setgroups((int)regs->rdi,
                            (const u32 *)(uintptr_t)regs->rsi);
        break;
    case 117: /* setresuid */
        ret = sys_setresuid((freax_u32)regs->rdi, (freax_u32)regs->rsi,
                            (freax_u32)regs->rdx);
        break;
    case 118: /* getresuid */
        ret = sys_getresuid((freax_u32 *)(uintptr_t)regs->rdi,
                            (freax_u32 *)(uintptr_t)regs->rsi,
                            (freax_u32 *)(uintptr_t)regs->rdx);
        break;
    case 119: /* setresgid */
        ret = sys_setresgid((freax_u32)regs->rdi, (freax_u32)regs->rsi,
                            (freax_u32)regs->rdx);
        break;
    case 120: /* getresgid */
        ret = sys_getresgid((freax_u32 *)(uintptr_t)regs->rdi,
                            (freax_u32 *)(uintptr_t)regs->rsi,
                            (freax_u32 *)(uintptr_t)regs->rdx);
        break;
    case 121: /* getpgid */
        ret = sys_getpgid((pid_t)regs->rdi);
        break;
    case 124: /* getsid */
        ret = sys_getsid((pid_t)regs->rdi);
        break;
    case 85: /* creat */
        ret = sys_openat(FX_AT_FDCWD, (const char *)(uintptr_t)regs->rdi,
                         0x241, (int)regs->rsi);
        break;
    case 86: /* link */
        ret = sys_link((const char *)(uintptr_t)regs->rdi,
                       (const char *)(uintptr_t)regs->rsi);
        break;
    case 88: /* symlink */
        ret = sys_symlink((const char *)(uintptr_t)regs->rdi,
                          (const char *)(uintptr_t)regs->rsi);
        break;
    case 221: /* fadvise64 */
        ret = sys_posix_fadvise((int)regs->rdi, (long)regs->rsi,
                                (long)regs->rdx, (int)regs->r10);
        break;
    case 90: /* chmod */
        ret = sys_chmod((const char *)(uintptr_t)regs->rdi,
                        (u32)regs->rsi);
        break;
    case 101: /* ptrace */
        ret = -EPERM;
        break;
    case 125: /* capget */
        ret = linux_capget_call((void *)(uintptr_t)regs->rdi,
                                (void *)(uintptr_t)regs->rsi);
        break;
    case 126: /* capset */
        ret = linux_capset_call((void *)(uintptr_t)regs->rdi,
                                (const void *)(uintptr_t)regs->rsi);
        break;
    case 127: /* rt_sigpending */
        if (regs->rsi != 8)
            ret = -EINVAL;
        else
            ret = sys_sigpending((freax_u64 *)(uintptr_t)regs->rdi);
        break;
    case 128: { /* rt_sigtimedwait */
        u64 set = 0;
        struct task *ct = sched_current();
        const struct freax_timespec *ts = (const struct freax_timespec *)(uintptr_t)regs->rdx;
        u64 deadline = 0;
        bool have_to = false;

        if (!ct || regs->r10 != 8) {
            ret = -EINVAL;
            break;
        }
        if (copy_from_user(&set, (const void *)(uintptr_t)regs->rdi,
                           sizeof(set)) != 0) {
            ret = -EFAULT;
            break;
        }
        if (ts) {
            struct freax_timespec kt;

            if (copy_from_user(&kt, ts, sizeof(kt)) != 0) {
                ret = -EFAULT;
                break;
            }
            if (kt.sec < 0 || kt.nsec < 0 || kt.nsec >= 1000000000ll) {
                ret = -EINVAL;
                break;
            }
            have_to = true;
            deadline = time_uptime_ms() +
                       (u64)kt.sec * 1000ull +
                       (u64)(kt.nsec + 999999ll) / 1000000ull;
        }
        for (;;) {
            u64 pend = __atomic_load_n(&ct->sig_pending, __ATOMIC_ACQUIRE) & set;
            int sig = 0;

            if (pend) {
                for (int i = 1; i <= 31; i++) {
                    if (pend & (1ull << (i - 1))) {
                        sig = i;
                        break;
                    }
                }
                if (sig) {
                    u8 info[128];

                    __atomic_fetch_and(&ct->sig_pending,
                                       ~(1ull << (sig - 1)), __ATOMIC_ACQ_REL);
                    if (regs->rsi) {
                        memset(info, 0, sizeof(info));
                        *(s32 *)info = sig;
                        *(s32 *)(info + 8) = 0; /* SI_USER */
                        if (copy_to_user((void *)(uintptr_t)regs->rsi, info,
                                         sizeof(info)) != 0) {
                            ret = -EFAULT;
                            break;
                        }
                    }
                    ret = sig;
                    break;
                }
            }
            if (have_to && time_uptime_ms() >= deadline) {
                ret = -EAGAIN;
                break;
            }
            if (!have_to && sched_fatal_signal(ct)) {
                ret = -EINTR;
                break;
            }
            sched_sleep_ms(1);
        }
        break;
    }
    case 297: /* rt_tgsigqueueinfo */
        ret = sys_tgkill((pid_t)regs->rdi, (pid_t)regs->rsi,
                         (int)regs->rdx);
        break;
    case 253: /* inotify_init */
    case 294: /* inotify_init1 */
    case 329: /* pkey_mprotect */
    case 330: /* pkey_alloc */
    case 331: /* pkey_free */
        ret = -ENOSYS;
        break;
    case 130: /* rt_sigsuspend */
        if (regs->rsi != 8)
            ret = -EINVAL;
        else
            ret = sys_sigsuspend((const freax_u64 *)(uintptr_t)regs->rdi);
        break;
    case 131: { /* sigaltstack */
        struct linux_stack ls;

        if (!task) {
            ret = -EINVAL;
            break;
        }
        if (regs->rsi) {
            memset(&ls, 0, sizeof(ls));
            ls.sp = task->sig_altstack;
            ls.size = task->sig_altstack_size;
            ls.flags = task->sig_altstack ? (s32)task->sig_altstack_flags :
                       (s32)FX_SS_DISABLE;
            if (copy_to_user((void *)(uintptr_t)regs->rsi, &ls,
                             sizeof(ls)) != 0) {
                ret = -EFAULT;
                break;
            }
        }
        if (regs->rdi) {
            if (copy_from_user(&ls, (const void *)(uintptr_t)regs->rdi,
                               sizeof(ls)) != 0) {
                ret = -EFAULT;
                break;
            }
            if (ls.flags & FX_SS_ONSTACK) {
                ret = -EPERM;
                break;
            }
            if (ls.flags != 0 && ls.flags != FX_SS_DISABLE) {
                ret = -EINVAL;
                break;
            }
            if (ls.flags == FX_SS_DISABLE) {
                task->sig_altstack = 0;
                task->sig_altstack_size = 0;
                task->sig_altstack_flags = FX_SS_DISABLE;
            } else {
                task->sig_altstack = ls.sp;
                task->sig_altstack_size = ls.size;
                task->sig_altstack_flags = 0;
            }
        }
        ret = 0;
        break;
    }
    case 157: /* prctl */
        ret = linux_prctl_call((int)regs->rdi, regs->rsi, regs->rdx,
                               regs->r10, regs->r8);
        break;
    case 160: /* setrlimit */
        ret = sys_setrlimit((int)regs->rdi,
                            (const struct freax_rlimit *)(uintptr_t)regs->rsi);
        break;
    case 158: { /* arch_prctl */
        int code = (int)regs->rdi;

        if (code == 0x1002) { /* ARCH_SET_FS */
            ret = sys_set_tls(regs->rsi);
        } else if (code == 0x1003) { /* ARCH_GET_FS */
            ret = copy_to_user((void *)(uintptr_t)regs->rsi, &task->fs_base,
                               sizeof(task->fs_base)) == 0 ? 0 : -EFAULT;
        } else if (code == 0x1001 || code == 0x1004) {
            ret = 0;
        } else {
            ret = -EINVAL;
        }
        break;
    }
    case 186:
        ret = sys_gettid();
        break;
    case 200: /* tkill */
        ret = sys_tkill((pid_t)regs->rdi, (int)regs->rsi);
        break;
    case 234: /* tgkill */
        ret = sys_tgkill((pid_t)regs->rdi, (pid_t)regs->rsi, (int)regs->rdx);
        break;
    case 201: { /* time */
        s64 now = (s64)time_wall_unix();

        if (regs->rdi &&
            copy_to_user((void *)(uintptr_t)regs->rdi, &now, sizeof(now)) != 0)
            ret = -EFAULT;
        else
            ret = (long)now;
        break;
    }
    case 202: /* futex */
        ret = linux_futex_call(regs->rdi, (u32)regs->rsi, (u32)regs->rdx,
                               regs->r10, regs->r8, (u32)regs->r9);
        break;
    case 213: /* epoll_create */
        if ((int)regs->rdi <= 0)
            ret = -EINVAL;
        else
            ret = lx_epoll_create1(0);
        break;
    case 232: /* epoll_wait */
        ret = lx_epoll_wait_common((int)regs->rdi,
                                   (void *)(uintptr_t)regs->rsi,
                                   (int)regs->rdx, (int)regs->r10);
        break;
    case 233: /* epoll_ctl */
        ret = lx_epoll_ctl((int)regs->rdi, (int)regs->rsi,
                           (int)regs->rdx, (void *)(uintptr_t)regs->r10);
        break;
    case 281: /* epoll_pwait */
        ret = linux_epoll_pwait_common((int)regs->rdi,
                                       (void *)(uintptr_t)regs->rsi,
                                       (int)regs->rdx, (int)regs->r10,
                                       (const void *)(uintptr_t)regs->r8,
                                       regs->r9);
        break;
    case 291: /* epoll_create1 */
        ret = lx_epoll_create1((int)regs->rdi);
        break;
    case 140: /* getpriority */
        ret = sys_getpriority((int)regs->rdi, (int)regs->rsi);
        break;
    case 141: /* setpriority */
        ret = sys_setpriority((int)regs->rdi, (int)regs->rsi, (int)regs->rdx);
        break;
    case 142: /* sched_setparam */
        ret = sys_sched_setparam((pid_t)regs->rdi,
                                 (const struct freax_sched_param *)(uintptr_t)regs->rsi);
        break;
    case 143: /* sched_getparam */
        ret = sys_sched_getparam((pid_t)regs->rdi,
                                 (struct freax_sched_param *)(uintptr_t)regs->rsi);
        break;
    case 144: /* sched_setscheduler */
        ret = sys_sched_setscheduler((pid_t)regs->rdi, (int)regs->rsi,
                                     (const struct freax_sched_param *)(uintptr_t)regs->rdx);
        break;
    case 145: /* sched_getscheduler */
        ret = sys_sched_getscheduler((pid_t)regs->rdi);
        break;
    case 146: /* sched_get_priority_max */
    case 147: { /* sched_get_priority_min */
        int policy = (int)regs->rdi;

        if (policy == FX_SCHED_FIFO || policy == FX_SCHED_RR)
            ret = (nr == 146) ? 99 : 1;
        else if (policy == FX_SCHED_OTHER || policy == FX_SCHED_BATCH ||
                 policy == FX_SCHED_IDLE)
            ret = 0;
        else
            ret = -EINVAL;
        break;
    }
    case 203: /* sched_setaffinity */
        ret = sys_sched_setaffinity((int)regs->rdi, (usize)regs->rsi,
                                    (const u64 *)(uintptr_t)regs->rdx);
        break;
    case 204: /* sched_getaffinity */
        ret = sys_sched_getaffinity((int)regs->rdi, (usize)regs->rsi,
                                    (u64 *)(uintptr_t)regs->rdx);
        break;
    case 217: /* getdents64 */
        ret = linux_getdents64_call((int)regs->rdi,
                                    (void *)(uintptr_t)regs->rsi,
                                    (usize)regs->rdx);
        break;
    case 218: /* set_tid_address */
        task->clear_child_tid = regs->rdi;
        ret = sys_gettid();
        break;
    case 228: { /* clock_gettime */
        u32 clockid = (u32)regs->rdi;

        if (clockid == 2 || clockid == 3) {
            struct task *ct = sched_current();
            struct freax_timespec ts;
            u64 ms = ct ? ct->ticks_used : 0;

            ts.sec = (freax_s64)(ms / 1000ull);
            ts.nsec = (freax_s64)((ms % 1000ull) * 1000000ull);
            ret = copy_to_user((void *)(uintptr_t)regs->rsi, &ts,
                               sizeof(ts)) == 0 ? 0 : -EFAULT;
            break;
        }
        {
            u32 fxid;

            if (linux_clock_id_map(clockid, &fxid) != 0) {
                ret = -EINVAL;
                break;
            }
            ret = sys_clock(fxid,
                            (struct freax_timespec *)(uintptr_t)regs->rsi);
        }
        break;
    }
    case 229: /* clock_getres */
        ret = linux_clock_getres_call((u32)regs->rdi,
                                      (void *)(uintptr_t)regs->rsi);
        break;
    case 230: /* clock_nanosleep */
        ret = linux_clock_nanosleep_call((u32)regs->rdi, (int)regs->rsi,
                                         (const void *)(uintptr_t)regs->rdx,
                                         (void *)(uintptr_t)regs->r10);
        break;
    case 257: /* openat */
        ret = sys_openat((int)regs->rdi, (const char *)(uintptr_t)regs->rsi,
                         (int)regs->rdx, (int)regs->r10);
        break;
    case 258: /* mkdirat */
        ret = sys_mkdirat((int)regs->rdi, (const char *)(uintptr_t)regs->rsi,
                          (u32)regs->rdx);
        break;
    case 98: /* getrusage */
        ret = linux_getrusage_call((int)regs->rdi,
                                   (void *)(uintptr_t)regs->rsi);
        break;
    case 332: /* statx */
        ret = linux_statx_call((int)regs->rdi,
                               (const char *)(uintptr_t)regs->rsi,
                               (int)regs->rdx, (u32)regs->r10,
                               (struct linux_statx *)(uintptr_t)regs->r8);
        break;
    case 262: /* newfstatat */
        ret = linux_stat_path_compat((int)regs->rdi,
                                     (const char *)(uintptr_t)regs->rsi,
                                     (struct linux_abi_stat *)(uintptr_t)regs->rdx);
        break;
    case 263: { /* unlinkat */
        int flags = (int)regs->rdx;

        if (flags == 0) {
            ret = sys_unlinkat((int)regs->rdi,
                               (const char *)(uintptr_t)regs->rsi, 0);
        } else if (flags == 0x200) { /* AT_REMOVEDIR */
            char full[FS_PATH_MAX];
            int rc = at_path((int)regs->rdi,
                             (const char *)(uintptr_t)regs->rsi,
                             full, sizeof(full));

            ret = rc ? rc : fs_rmdir(full);
        } else {
            ret = -EINVAL;
        }
        break;
    }
    case 264: /* renameat */
        ret = sys_renameat((int)regs->rdi,
                           (const char *)(uintptr_t)regs->rsi,
                           (int)regs->rdx,
                           (const char *)(uintptr_t)regs->r10);
        break;
    case 267: /* readlinkat */
        ret = linux_readlink_compat((int)regs->rdi,
                                    (const char *)(uintptr_t)regs->rsi,
                                    (char *)(uintptr_t)regs->rdx,
                                    (usize)regs->r10, 1);
        break;
    case 269: /* faccessat */
    case 439: { /* faccessat2 */
        int flags = (int)regs->r10;

        if (flags & ~(0x100 | 0x200)) {
            ret = -EINVAL;
        } else {
            ret = sys_faccessat((int)regs->rdi,
                                (const char *)(uintptr_t)regs->rsi,
                                (int)regs->rdx, 0);
        }
        break;
    }
    case 270: /* pselect6 */
        ret = linux_pselect6_call((int)regs->rdi,
                                  (void *)(uintptr_t)regs->rsi,
                                  (void *)(uintptr_t)regs->rdx,
                                  (void *)(uintptr_t)regs->r10,
                                  (const void *)(uintptr_t)regs->r8,
                                  (const void *)(uintptr_t)regs->r9, regs);
        break;
    case 271: /* ppoll */
        ret = linux_ppoll_call((void *)(uintptr_t)regs->rdi,
                               (unsigned int)regs->rsi,
                               (const void *)(uintptr_t)regs->rdx,
                               (const void *)(uintptr_t)regs->r10, regs->r8,
                               regs);
        break;
    case 273: /* set_robust_list */
        ret = sys_set_robust_list(regs->rdi);
        break;
    case 280: { /* utimensat */
        int flags = (int)regs->r10;

        if (flags & ~(0x100 | 0x1000)) {
            ret = -EINVAL;
        } else if (!regs->rsi && (int)regs->rdi >= 0) {
            ret = sys_futimens((int)regs->rdi,
                               (const struct freax_timespec *)(uintptr_t)regs->rdx);
        } else {
            ret = sys_utimensat((int)regs->rdi,
                                (const char *)(uintptr_t)regs->rsi,
                                (const struct freax_timespec *)(uintptr_t)regs->rdx,
                                0);
        }
        break;
    }
    case 283: /* timerfd_create */
        ret = linux_timerfd_create_call((int)regs->rdi, (int)regs->rsi);
        break;
    case 284: /* eventfd */
        ret = linux_eventfd2_call((int)regs->rdi, 0);
        break;
    case 286: /* timerfd_settime */
        ret = linux_timerfd_settime_call((int)regs->rdi, (int)regs->rsi,
                                         (const void *)(uintptr_t)regs->rdx,
                                         (void *)(uintptr_t)regs->r10);
        break;
    case 287: /* timerfd_gettime */
        ret = linux_timerfd_gettime_call((int)regs->rdi,
                                         (void *)(uintptr_t)regs->rsi);
        break;
    case 285: /* fallocate */
        ret = sys_fallocate((int)regs->rdi, (int)regs->rsi, (long)regs->rdx,
                            (long)regs->r10);
        break;
    case 319: { /* memfd_create */
        int flags = (int)regs->rsi;
        int fxflags = 0;

        if (flags & ~(1 | 2 | 0x0004u)) {
            ret = -EINVAL;
            break;
        }
        if (flags & 0x0004u) { /* MFD_HUGETLB unsupported */
            ret = -EINVAL;
            break;
        }
        if (flags & 1)
            fxflags |= FX_MFD_CLOEXEC;
        ret = sys_memfd_create((const char *)(uintptr_t)regs->rdi, fxflags);
        break;
    }
    case 288: /* accept4 */
        ret = linux_accept_call((int)regs->rdi,
                                (void *)(uintptr_t)regs->rsi, regs->rdx,
                                (int)regs->r10, regs);
        break;
    case 290: /* eventfd2 */
        ret = linux_eventfd2_call((int)regs->rdi, (int)regs->rsi);
        break;
    case 293: /* pipe2 */
        ret = linux_pipe2_call((int *)(uintptr_t)regs->rdi, (int)regs->rsi);
        break;
    case 299: /* recvmmsg */
        ret = linux_recvmmsg_call((int)regs->rdi, (void *)(uintptr_t)regs->rsi,
                                  (unsigned int)regs->rdx,
                                  (unsigned int)regs->r10,
                                  (const void *)(uintptr_t)regs->r8, regs);
        break;
    case 307: /* sendmmsg */
        ret = linux_sendmmsg_call((int)regs->rdi,
                                  (const void *)(uintptr_t)regs->rsi,
                                  (unsigned int)regs->rdx,
                                  (unsigned int)regs->r10, regs);
        break;
    case 302: /* prlimit64 */
        ret = sys_prlimit64((pid_t)regs->rdi, (int)regs->rsi,
                            (const struct freax_rlimit *)(uintptr_t)regs->rdx,
                            (struct freax_rlimit *)(uintptr_t)regs->r10);
        break;
    case 309: /* getcpu */
        ret = sys_getcpu((freax_u32 *)(uintptr_t)regs->rdi,
                         (freax_u32 *)(uintptr_t)regs->rsi);
        break;
    case 318: /* getrandom */
        ret = sys_getrandom((void *)(uintptr_t)regs->rdi,
                            (usize)regs->rsi, (unsigned int)regs->rdx);
        break;
    case 441: /* epoll_pwait2 */
        ret = linux_epoll_pwait2_call((int)regs->rdi,
                                      (void *)(uintptr_t)regs->rsi,
                                      (int)regs->rdx,
                                      (const void *)(uintptr_t)regs->r10,
                                      (const void *)(uintptr_t)regs->r8,
                                      regs->r9);
        break;
    case 334: /* rseq */
    case 435: /* clone3 */
        ret = -ENOSYS;
        break;
    default:
        pr_err("linux-abi: unsupported syscall nr=%lu pid=%d\n",
               (unsigned long)nr, task ? task->pid : -1);
        ret = -ENOSYS;
        break;
    }
    regs->rax = (u64)ret;
    return ret;
}

int ipv6_loopback_selftest(void);

long syscall_dispatch(struct pt_regs *regs)
{
    static u64 unknown_syscalls;
    long ret;
    struct task *task = sched_current();
    u64 nr = regs->rax;

    if (task)
        task->syscall_regs = regs;

    if (task && (task->flags & TF_LINUX_ABI))
        return linux_abi_dispatch(regs, task);

    if (task && task->syscall_restricted &&
        (nr >= TASK_SYSCALL_WORDS * 64 ||
         !(task->syscall_allowed[nr / 64] & (1ull << (nr % 64))))) {
        audit_log("syscall denied pid=%d nr=%lu", task->pid, (unsigned long)nr);
        regs->rax = (u64)-EPERM;
        return -EPERM;
    }

    switch (regs->rax) {
    case FREAX_SYS_WRITE:
        ret = sys_write((int)regs->rdi, (const void *)(uintptr_t)regs->rsi, (usize)regs->rdx);
        break;
    case FX_poll:
        ret = sys_poll((int)regs->rdi);
        break;
    case FX_peek:
        ret = sys_peek((int)regs->rdi);
        break;
    case FX_pipe:
        ret = sys_pipe((int *)(uintptr_t)regs->rdi);
        break;
    case FX_unix_socket:
        ret = sys_unix_socket((int)regs->rdi);
        break;
    case FX_unix_socketpair:
        ret = sys_unix_socketpair((int)regs->rdi,
                                  (int *)(uintptr_t)regs->rsi);
        break;
    case FX_unix_bind:
        ret = sys_unix_bind_user((int)regs->rdi,
                                 (const char *)(uintptr_t)regs->rsi);
        break;
    case FX_unix_connect:
        ret = sys_unix_connect_user((int)regs->rdi,
                                    (const char *)(uintptr_t)regs->rsi);
        break;
    case FX_unix_listen:
        ret = sys_unix_listen((int)regs->rdi, (int)regs->rsi);
        break;
    case FX_unix_accept:
        ret = sys_unix_accept((int)regs->rdi);
        break;
    case FX_unix_send:
        ret = sys_unix_send((int)regs->rdi, (const void *)(uintptr_t)regs->rsi,
                            (usize)regs->rdx);
        break;
    case FX_unix_recv:
        ret = sys_unix_recv((int)regs->rdi, (void *)(uintptr_t)regs->rsi,
                            (usize)regs->rdx);
        break;
    case FX_unix_unlink:
        ret = sys_unix_unlink_user((const char *)(uintptr_t)regs->rdi);
        break;
    case FX_eventfd:
        ret = sys_eventfd((int)regs->rdi, (int)regs->rsi);
        break;
    case FX_timerfd_create:
        ret = sys_timerfd_create((int)regs->rdi, (int)regs->rsi);
        break;
    case FX_timerfd_settime:
        ret = sys_timerfd_settime((int)regs->rdi, regs->rsi, regs->rdx);
        break;
    case FX_signalfd:
        ret = sys_signalfd((int)regs->rdi, (int)regs->rsi);
        break;
    case FX_shm_open:
        ret = sys_shm_open_user((const char *)(uintptr_t)regs->rdi,
                                (int)regs->rsi);
        break;
    case FX_ftruncate:
        ret = sys_ftruncate((int)regs->rdi, regs->rsi);
        break;
    case FX_shm_unlink:
        ret = sys_shm_unlink_user((const char *)(uintptr_t)regs->rdi);
        break;
    case FX_shm_attach: {
        char name[64];

        if (copy_user_string(name, (const char *)(uintptr_t)regs->rdi) < 0) {
            ret = -EFAULT;
            break;
        }
        ret = sys_shm_attach(name, (u64)regs->rsi, (u32)regs->rdx);
        break;
    }
    case FX_sem_open:
        ret = sys_sem_open_user((const char *)(uintptr_t)regs->rdi,
                                (int)regs->rsi);
        break;
    case FX_sem_wait:
        ret = sys_sem_wait((int)regs->rdi);
        break;
    case FX_sem_trywait:
        ret = sys_sem_trywait((int)regs->rdi);
        break;
    case FX_sem_post:
        ret = sys_sem_post((int)regs->rdi);
        break;
    case FX_sem_unlink:
        ret = sys_sem_unlink_user((const char *)(uintptr_t)regs->rdi);
        break;
    case FX_fcntl:
        if (sys_socket_handle((long)regs->rdi))
            ret = sys_socket_fcntl((long)regs->rdi, (int)regs->rsi,
                                   (long)regs->rdx);
        else
            ret = fs_fcntl((int)regs->rdi, (int)regs->rsi, (long)regs->rdx);
        break;
    case FX_select:
        ret = sys_select((int)regs->rdi,
                         (struct freax_fd_set *)(uintptr_t)regs->rsi,
                         (struct freax_fd_set *)(uintptr_t)regs->rdx,
                         (struct freax_fd_set *)(uintptr_t)regs->r10,
                         (const struct freax_timeval *)(uintptr_t)regs->r8);
        break;
    case FX_pselect6:
        ret = sys_pselect6((int)regs->rdi,
                           (struct freax_fd_set *)(uintptr_t)regs->rsi,
                           (struct freax_fd_set *)(uintptr_t)regs->rdx,
                           (struct freax_fd_set *)(uintptr_t)regs->r10,
                           (const struct freax_timespec *)(uintptr_t)regs->r8,
                           (const freax_u64 *)(uintptr_t)regs->r9);
        break;
    case FX_alarm:
        ret = sys_alarm((unsigned int)regs->rdi);
        break;
    case FX_setitimer:
        ret = sys_setitimer((int)regs->rdi,
                            (const struct freax_itimerval *)(uintptr_t)regs->rsi,
                            (struct freax_itimerval *)(uintptr_t)regs->rdx);
        break;
    case FX_getitimer:
        ret = sys_getitimer((int)regs->rdi,
                            (struct freax_itimerval *)(uintptr_t)regs->rsi);
        break;
    case FX_socket_shutdown:
        ret = sys_socket_shutdown((long)regs->rdi, (int)regs->rsi);
        break;
    case FX_symlink:
        ret = sys_symlink((const char *)(uintptr_t)regs->rdi,
                          (const char *)(uintptr_t)regs->rsi);
        break;
    case FX_readlink:
        ret = sys_readlink((const char *)(uintptr_t)regs->rdi,
                           (char *)(uintptr_t)regs->rsi, (usize)regs->rdx);
        break;
    case FX_readlinkat:
        ret = sys_readlinkat((int)regs->rdi,
                             (const char *)(uintptr_t)regs->rsi,
                             (char *)(uintptr_t)regs->rdx, (usize)regs->r10);
        break;
    case FX_link:
        ret = sys_link((const char *)(uintptr_t)regs->rdi,
                       (const char *)(uintptr_t)regs->rsi);
        break;
    case FX_faccessat:
        ret = sys_faccessat((int)regs->rdi, (const char *)(uintptr_t)regs->rsi,
                            (int)regs->rdx, (int)regs->r10);
        break;
    case FX_truncate:
        ret = sys_truncate_path((const char *)(uintptr_t)regs->rdi,
                                (long)regs->rsi);
        break;
    case FX_linkat:
        ret = sys_linkat((int)regs->rdi, (const char *)(uintptr_t)regs->rsi,
                         (int)regs->rdx, (const char *)(uintptr_t)regs->r10,
                         (int)regs->r8);
        break;
    case FX_symlinkat:
        ret = sys_symlinkat((const char *)(uintptr_t)regs->rdi, (int)regs->rsi,
                            (const char *)(uintptr_t)regs->rdx);
        break;
    case FX_fchdir:
        ret = sys_fchdir((int)regs->rdi);
        break;
    case FX_fstat:
        ret = sys_fstat((int)regs->rdi,
                        (struct freax_stat *)(uintptr_t)regs->rsi);
        break;
    case FX_utimensat:
        ret = sys_utimensat((int)regs->rdi, (const char *)(uintptr_t)regs->rsi,
                            (const struct freax_timespec *)(uintptr_t)regs->rdx,
                            (int)regs->r10);
        break;
    case FX_futimens:
        ret = sys_futimens((int)regs->rdi,
                           (const struct freax_timespec *)(uintptr_t)regs->rsi);
        break;
    case FX_fchmodat2:
        ret = sys_fchmodat2((int)regs->rdi, (const char *)(uintptr_t)regs->rsi,
                            (u32)regs->rdx, (int)regs->r10);
        break;
    case FX_overlay_mount:
        ret = sys_overlay_mount((const char *)(uintptr_t)regs->rdi,
                                (const char *)(uintptr_t)regs->rsi,
                                (const char *)(uintptr_t)regs->rdx);
        break;
    case FX_copy_file_range:
        ret = sys_copy_file_range((int)regs->rdi, (long)regs->rsi,
                                  (int)regs->rdx, (long)regs->r10,
                                  (usize)regs->r8, (unsigned int)regs->r9);
        break;
    case FX_sync_file_range:
        ret = sys_sync_file_range((int)regs->rdi, (long)regs->rsi,
                                  (long)regs->rdx, (int)regs->r10);
        break;
    case FX_close_range:
        ret = sys_close_range((unsigned int)regs->rdi, (unsigned int)regs->rsi,
                              (unsigned int)regs->rdx);
        break;
    case FX_memfd_create:
        ret = sys_memfd_create((const char *)(uintptr_t)regs->rdi,
                               (int)regs->rsi);
        break;
    case FX_seccomp:
        ret = sys_seccomp((const u16 *)(uintptr_t)regs->rdi, (usize)regs->rsi);
        break;
    case FX_exit_group:
        ret = sys_exit_group((int)regs->rdi);
        break;
    case FX_rt_sigqueueinfo:
        ret = sys_rt_sigqueueinfo((pid_t)regs->rdi, (int)regs->rsi,
                                  (const struct freax_siginfo *)(uintptr_t)regs->rdx);
        break;
    case FX_sched_getaffinity:
        ret = sys_sched_getaffinity((int)regs->rdi, (usize)regs->rsi,
                                    (u64 *)(uintptr_t)regs->rdx);
        break;
    case FX_membarrier:
        ret = sys_membarrier((int)regs->rdi, (int)regs->rsi);
        break;
    case FX_sched_rr_get_interval:
        ret = sys_sched_rr_get_interval((pid_t)regs->rdi,
                                        (struct freax_timespec *)(uintptr_t)regs->rsi);
        break;
    case FX_getgroups:
        ret = sys_getgroups((int)regs->rdi, (u32 *)(uintptr_t)regs->rsi);
        break;
    case FX_sched_setaffinity:
        ret = sys_sched_setaffinity((int)regs->rdi, (usize)regs->rsi,
                                    (const u64 *)(uintptr_t)regs->rdx);
        break;
    case FX_sched_setscheduler:
        ret = sys_sched_setscheduler((pid_t)regs->rdi, (int)regs->rsi,
                                     (const struct freax_sched_param *)(uintptr_t)regs->rdx);
        break;
    case FX_sched_getscheduler:
        ret = sys_sched_getscheduler((pid_t)regs->rdi);
        break;
    case FX_sched_getparam:
        ret = sys_sched_getparam((pid_t)regs->rdi,
                                 (struct freax_sched_param *)(uintptr_t)regs->rsi);
        break;
    case FX_setpriority:
        ret = sys_setpriority((int)regs->rdi, (int)regs->rsi, (int)regs->rdx);
        break;
    case FX_getpriority:
        ret = sys_getpriority((int)regs->rdi, (int)regs->rsi);
        break;
    case FX_setgroups:
        ret = sys_setgroups((int)regs->rdi, (const u32 *)(uintptr_t)regs->rsi);
        break;
    case FX_finit_module:
        ret = sys_finit_module((int)regs->rdi,
                               (const char *)(uintptr_t)regs->rsi,
                               (int)regs->rdx);
        break;
    case FX_mlock:
        ret = sys_mlock(regs->rdi, regs->rsi);
        break;
    case FX_munlock:
        ret = sys_munlock(regs->rdi, regs->rsi);
        break;
    case FX_mlockall:
        ret = sys_mlockall((int)regs->rdi);
        break;
    case FX_munlockall:
        ret = sys_munlockall();
        break;
    case FX_sigqueue:
        ret = sys_sigqueue((pid_t)regs->rdi, (int)regs->rsi, (s64)regs->rdx);
        break;
    case FX_sigtimedwait:
        ret = sys_sigtimedwait((const freax_u64 *)(uintptr_t)regs->rdi,
                               (struct freax_siginfo *)(uintptr_t)regs->rsi,
                               (const struct freax_timespec *)(uintptr_t)regs->rdx);
        break;
    case FX_statfs:
        ret = sys_statfs((const char *)(uintptr_t)regs->rdi,
                         (struct freax_statfs *)(uintptr_t)regs->rsi);
        break;
    case FX_fstatfs:
        ret = sys_fstatfs((int)regs->rdi,
                          (struct freax_statfs *)(uintptr_t)regs->rsi);
        break;
    case FX_pollfds:
        ret = sys_pollfds((struct freax_pollfd *)(uintptr_t)regs->rdi,
                          (unsigned int)regs->rsi, (int)regs->rdx);
        break;
    case FX_ppoll:
        ret = sys_ppoll((struct freax_pollfd *)(uintptr_t)regs->rdi,
                        (unsigned int)regs->rsi,
                        (const struct freax_timespec *)(uintptr_t)regs->rdx,
                        (const freax_u64 *)(uintptr_t)regs->r10);
        break;
    case FX_personality:
        ret = sys_personality((unsigned int)regs->rdi);
        break;
    case FX_accept4:
        ret = sys_accept4((long)regs->rdi, (int)regs->rsi);
        break;
    case FX_renameat2:
        ret = sys_renameat2((int)regs->rdi, (const char *)(uintptr_t)regs->rsi,
                            (int)regs->rdx, (const char *)(uintptr_t)regs->r10,
                            (int)regs->r8);
        break;
    case FX_syncfs:
        ret = sys_syncfs((int)regs->rdi);
        break;
    case FX_eventfd2:
        ret = sys_eventfd2((int)regs->rdi, (int)regs->rsi);
        break;
    case FX_timerfd_gettime:
        ret = sys_timerfd_gettime((int)regs->rdi,
                                  (u64 *)(uintptr_t)regs->rsi,
                                  (u64 *)(uintptr_t)regs->rdx);
        break;
    case FX_signalfd4:
        ret = sys_signalfd4((int)regs->rdi, (int)regs->rsi, (int)regs->rdx);
        break;
    case FX_unlinkat:
        ret = sys_unlinkat((int)regs->rdi, (const char *)(uintptr_t)regs->rsi,
                           (int)regs->rdx);
        break;
    case FX_mkdirat:
        ret = sys_mkdirat((int)regs->rdi, (const char *)(uintptr_t)regs->rsi,
                          (u32)regs->rdx);
        break;
    case FX_fchmodat:
        ret = sys_fchmodat((int)regs->rdi, (const char *)(uintptr_t)regs->rsi,
                           (u32)regs->rdx, (int)regs->r10);
        break;
    case FX_fchownat:
        ret = sys_fchownat((int)regs->rdi, (const char *)(uintptr_t)regs->rsi,
                           (u32)regs->rdx, (u32)regs->r10, (int)regs->r8);
        break;
    case FX_fallocate:
        ret = sys_fallocate((int)regs->rdi, (int)regs->rsi, (long)regs->rdx,
                            (long)regs->r10);
        break;
    case FX_sendfile:
        ret = sys_sendfile((int)regs->rdi, (int)regs->rsi,
                           (freax_u64 *)(uintptr_t)regs->rdx, (usize)regs->r10);
        break;
    case FX_prlimit64:
        ret = sys_prlimit64((pid_t)regs->rdi, (int)regs->rsi,
                            (const struct freax_rlimit *)(uintptr_t)regs->rdx,
                            (struct freax_rlimit *)(uintptr_t)regs->r10);
        break;
    case FX_setreuid:
        ret = sys_setreuid((freax_u32)regs->rdi, (freax_u32)regs->rsi);
        break;
    case FX_setregid:
        ret = sys_setregid((freax_u32)regs->rdi, (freax_u32)regs->rsi);
        break;
    case FX_sendmsg:
        ret = sys_sendmsg((int)regs->rdi,
                          (const struct freax_msghdr *)(uintptr_t)regs->rsi,
                          (int)regs->rdx);
        break;
    case FX_recvmsg:
        ret = sys_recvmsg((int)regs->rdi,
                          (struct freax_msghdr *)(uintptr_t)regs->rsi,
                          (int)regs->rdx);
        break;
    case FX_pread64:
        ret = sys_pread64((int)regs->rdi, (void *)(uintptr_t)regs->rsi,
                          (usize)regs->rdx, (long)regs->r10);
        break;
    case FX_pwrite64:
        ret = sys_pwrite64((int)regs->rdi, (const void *)(uintptr_t)regs->rsi,
                           (usize)regs->rdx, (long)regs->r10);
        break;
    case FX_preadv:
        ret = sys_preadv((int)regs->rdi,
                         (const struct freax_iovec *)(uintptr_t)regs->rsi,
                         (int)regs->rdx, (long)regs->r10);
        break;
    case FX_pwritev:
        ret = sys_pwritev((int)regs->rdi,
                          (const struct freax_iovec *)(uintptr_t)regs->rsi,
                          (int)regs->rdx, (long)regs->r10);
        break;
    case FX_tkill:
        ret = sys_tkill((pid_t)regs->rdi, (int)regs->rsi);
        break;
    case FX_pause:
        ret = sys_pause();
        break;
    case FX_sigsuspend:
        ret = sys_sigsuspend((const freax_u64 *)(uintptr_t)regs->rdi);
        break;
    case FX_setresuid:
        ret = sys_setresuid((freax_u32)regs->rdi, (freax_u32)regs->rsi,
                            (freax_u32)regs->rdx);
        break;
    case FX_setresgid:
        ret = sys_setresgid((freax_u32)regs->rdi, (freax_u32)regs->rsi,
                            (freax_u32)regs->rdx);
        break;
    case FX_times:
        ret = sys_times((struct freax_tms *)(uintptr_t)regs->rdi);
        break;
    case FX_getcpu:
        ret = sys_getcpu((freax_u32 *)(uintptr_t)regs->rdi,
                         (freax_u32 *)(uintptr_t)regs->rsi);
        break;
    case FX_set_tid_address:
        ret = sys_set_tid_address((freax_u64 *)(uintptr_t)regs->rdi);
        break;
    case FX_arch_prctl:
        ret = sys_arch_prctl((int)regs->rdi, (unsigned long)regs->rsi);
        break;
    case FX_setsockopt:
        ret = sys_setsockopt((long)regs->rdi, (int)regs->rsi, (int)regs->rdx,
                             (const void *)(uintptr_t)regs->r10, (int)regs->r8);
        break;
    case FX_getsockopt:
        ret = sys_getsockopt((long)regs->rdi, (int)regs->rsi, (int)regs->rdx,
                             (void *)(uintptr_t)regs->r10,
                             (int *)(uintptr_t)regs->r8);
        break;
    case FX_readv:
        ret = sys_readv((int)regs->rdi,
                        (const struct freax_iovec *)(uintptr_t)regs->rsi,
                        (int)regs->rdx);
        break;
    case FX_writev:
        ret = sys_writev((int)regs->rdi,
                         (const struct freax_iovec *)(uintptr_t)regs->rsi,
                         (int)regs->rdx);
        break;
    case FX_dup3:
        ret = sys_dup3((int)regs->rdi, (int)regs->rsi, (int)regs->rdx);
        break;
    case FX_fchmod:
        ret = sys_fchmod((int)regs->rdi, (u32)regs->rsi);
        break;
    case FX_fchown:
        ret = sys_fchown((int)regs->rdi, (u32)regs->rsi, (u32)regs->rdx);
        break;
    case FX_pipe2:
        ret = sys_pipe2((int *)(uintptr_t)regs->rdi, (int)regs->rsi);
        break;
    case FX_clock_getres:
        ret = sys_clock_getres((u32)regs->rdi,
                               (struct freax_timespec *)(uintptr_t)regs->rsi);
        break;
    case FX_clock_nanosleep:
        ret = sys_clock_nanosleep((u32)regs->rdi, (int)regs->rsi,
                                  (const struct freax_timespec *)(uintptr_t)regs->rdx,
                                  (struct freax_timespec *)(uintptr_t)regs->r10);
        break;
    case FX_tgkill:
        ret = sys_tgkill((pid_t)regs->rdi, (pid_t)regs->rsi, (int)regs->rdx);
        break;
    case FX_getresuid:
        ret = sys_getresuid((freax_u32 *)(uintptr_t)regs->rdi,
                            (freax_u32 *)(uintptr_t)regs->rsi,
                            (freax_u32 *)(uintptr_t)regs->rdx);
        break;
    case FX_getresgid:
        ret = sys_getresgid((freax_u32 *)(uintptr_t)regs->rdi,
                            (freax_u32 *)(uintptr_t)regs->rsi,
                            (freax_u32 *)(uintptr_t)regs->rdx);
        break;
    case FX_dup:
        ret = fs_dup((int)regs->rdi);
        break;
    case FX_nanosleep:
        ret = sys_nanosleep((const struct freax_timespec *)(uintptr_t)regs->rdi,
                            (struct freax_timespec *)(uintptr_t)regs->rsi);
        break;
    case FX_getrlimit:
        ret = sys_getrlimit((int)regs->rdi,
                            (struct freax_rlimit *)(uintptr_t)regs->rsi);
        break;
    case FX_setrlimit:
        ret = sys_setrlimit((int)regs->rdi,
                            (const struct freax_rlimit *)(uintptr_t)regs->rsi);
        break;
    case FX_prctl:
        ret = sys_prctl((int)regs->rdi, regs->rsi, regs->rdx, regs->r10,
                        regs->r8);
        break;
    case FX_getrusage:
        ret = sys_getrusage((int)regs->rdi,
                            (struct freax_rusage *)(uintptr_t)regs->rsi);
        break;
    case FX_sigpending:
        ret = sys_sigpending((freax_u64 *)(uintptr_t)regs->rdi);
        break;
    case FX_getsockname:
        ret = sys_getsockname((long)regs->rdi,
                              (struct freax_sockaddr *)(uintptr_t)regs->rsi);
        break;
    case FX_getpeername:
        ret = sys_getpeername((long)regs->rdi,
                              (struct freax_sockaddr *)(uintptr_t)regs->rsi);
        break;
    case FX_dup2:
        ret = sys_dup2((int)regs->rdi, (int)regs->rsi);
        break;
    case FX_tty_raw:
        ret = sys_tty_raw((int)regs->rdi);
        break;
    case FX_fb_info:
        ret = sys_fb_info((struct freax_fb_info *)(uintptr_t)regs->rdi);
        break;
    case FX_input:
        ret = sys_input((struct freax_input_event *)(uintptr_t)regs->rdi);
        break;
    case FX_gfx_hold:
        console_set_fb_hold(regs->rdi != 0);
        ret = 0;
        break;
    case FX_fb_blit:
        ret = sys_fb_blit((u32)regs->rdi, (u32)regs->rsi, (u32)regs->rdx,
                          (u32)regs->r10, (const u32 *)(uintptr_t)regs->r8);
        break;
    case FX_debug:
        if (regs->rdi == 0)
            ret = 0;
        else if (regs->rdi == 1)
            ret = (long)panic_get_count();
        else
            ret = -EINVAL;
        break;
    case FX_ipv6_test:
        ret = ipv6_loopback_selftest();
        break;
    case FX_http_get: {
        struct freax_http_args a;
        char host[128], path[512];
        usize len = 0;
        usize header = 0;
        int status = 0;
        if (copy_from_user(&a, (void *)(uintptr_t)regs->rdi, sizeof(a)) != 0) {
            ret = -EFAULT;
            break;
        }
        if (copy_user_string(host, (const char *)(uintptr_t)a.host) != 0 ||
            copy_user_string(path, (const char *)(uintptr_t)a.path) != 0) {
            ret = -EFAULT;
            break;
        }
        {
            char *kbuf = kmalloc((usize)a.cap);
            if (!kbuf) {
                ret = -ENOMEM;
                break;
            }
            ret = net_http_get(host, (u16)(a.port ? a.port : 80), path,
                               kbuf, (usize)a.cap, &len, &header, &status,
                               a.timeout_ms ? a.timeout_ms : 5000);
            if (ret == 0) {
                if (header <= (usize)a.cap) {
                    usize room = (usize)a.cap - header;

                    if (len > room)
                        len = room;
                    if (copy_to_user((void *)(uintptr_t)a.out, kbuf + header,
                                     len) != 0)
                        ret = -EFAULT;
                } else {
                    ret = -EIO;
                }
            }
            kfree(kbuf);
        }
        if (copy_to_user((void *)(uintptr_t)a.out_len, &len, sizeof(len)) != 0 ||
            copy_to_user((void *)(uintptr_t)a.status, &status, sizeof(status)) != 0)
            ret = -EFAULT;
        break;
    }
    case FX_read:
        ret = sys_read((int)regs->rdi, (void *)(uintptr_t)regs->rsi, (usize)regs->rdx);
        break;
    case FX_seek:
        ret = fs_lseek((int)regs->rdi, (long)regs->rsi, (int)regs->rdx);
        break;
    case FX_fsync:
    case FX_fdatasync:
        ret = fs_fsync((int)regs->rdi);
        break;
    case FX_rename:
        ret = sys_rename((const char *)(uintptr_t)regs->rdi,
                         (const char *)(uintptr_t)regs->rsi);
        break;
    case FX_renameat:
        ret = sys_renameat((int)regs->rdi, (const char *)(uintptr_t)regs->rsi,
                           (int)regs->rdx, (const char *)(uintptr_t)regs->r10);
        break;
    case FX_fsync_path: {
        char kpath[FS_PATH_MAX];
        ret = copy_user_string(kpath, (const char *)(uintptr_t)regs->rdi);
        if (!ret)
            ret = fs_sync_path(kpath);
        break;
    }
    case FX_open:
        ret = sys_open((const char *)(uintptr_t)regs->rdi, (int)regs->rsi,
                       (int)regs->rdx);
        break;
    case FX_openat:
        ret = sys_openat((int)regs->rdi, (const char *)(uintptr_t)regs->rsi,
                         (int)regs->rdx, (int)regs->r10);
        break;
    case FX_getdents64:
        ret = sys_getdents64((const char *)(uintptr_t)regs->rdi, (u32)regs->rsi,
                             (void *)(uintptr_t)regs->rdx, (usize)regs->r10);
        break;
    case FX_readdir:
        ret = sys_readdir((const char *)(uintptr_t)regs->rdi, (u32)regs->rsi,
                          (char *)(uintptr_t)regs->rdx);
        break;
    case FX_mkdir:
        ret = sys_mkdir((const char *)(uintptr_t)regs->rdi);
        break;
    case FX_chdir:
        ret = sys_chdir((const char *)(uintptr_t)regs->rdi);
        break;
    case FX_getcwd:
        ret = sys_getcwd((char *)(uintptr_t)regs->rdi, (usize)regs->rsi);
        break;
    case FX_mount:
        ret = sys_mount((const char *)(uintptr_t)regs->rdi,
                        (const char *)(uintptr_t)regs->rsi);
        break;
    case FX_umount:
        ret = sys_umount((const char *)(uintptr_t)regs->rdi);
        break;
    case FX_chown:
        ret = sys_chown((const char *)(uintptr_t)regs->rdi, (u32)regs->rsi,
                        (u32)regs->rdx);
        break;
    case FX_chmod:
        ret = sys_chmod((const char *)(uintptr_t)regs->rdi, (u32)regs->rsi);
        break;
    case FX_unlink:
        ret = sys_unlink((const char *)(uintptr_t)regs->rdi);
        break;
    case FX_rmdir: {
        char kpath[FS_PATH_MAX];
        ret = copy_user_string(kpath, (const char *)(uintptr_t)regs->rdi);
        if (!ret)
            ret = fs_rmdir(kpath);
        break;
    }
    case FX_close:
        ret = sys_close((int)regs->rdi);
        break;
    case FX_map:
        ret = sys_map((struct freax_map_args *)(uintptr_t)regs->rdi);
        break;
    case FX_unmap:
        ret = sys_unmap(regs->rdi, regs->rsi);
        break;
    case FX_mmap_file:
        ret = sys_mmap_file((int)regs->rdi, regs->rsi, regs->rdx,
                            regs->r10, regs->r8);
        break;
    case FX_msync:
        ret = sys_msync(regs->rdi, regs->rsi, (u32)regs->rdx);
        break;
    case FX_mremap:
        ret = sys_mremap(regs->rdi, regs->rsi, regs->rdx, regs->r10,
                         regs->r8);
        break;
    case FX_madvise:
        ret = sys_madvise(regs->rdi, regs->rsi, (int)regs->rdx);
        break;
    case FX_mincore:
        ret = sys_mincore(regs->rdi, regs->rsi, (u8 *)(uintptr_t)regs->rdx);
        break;
    case FX_posix_fadvise:
        ret = sys_posix_fadvise((int)regs->rdi, (long)regs->rsi,
                                (long)regs->rdx, (int)regs->r10);
        break;
    case FX_protect:
        ret = sys_protect(regs->rdi, regs->rsi, regs->rdx);
        break;
    case FX_stat:
        ret = sys_stat_path((const char *)(uintptr_t)regs->rdi,
                            (struct freax_stat *)(uintptr_t)regs->rsi);
        break;
    case FX_fstatat:
        ret = sys_fstatat((int)regs->rdi, (const char *)(uintptr_t)regs->rsi,
                          (struct freax_stat *)(uintptr_t)regs->rdx,
                          (int)regs->r10);
        break;
    case FREAX_SYS_EXIT:
        sys_exit((int)regs->rdi);
        return 0;
    case FREAX_SYS_GETPID:
        ret = sys_getpid();
        break;
    case FREAX_SYS_GETPPID:
        ret = sys_getppid();
        break;
    case FREAX_SYS_GETTID:
        ret = sys_gettid();
        break;
    case FREAX_SYS_SYSINFO:
        ret = sys_sysinfo((struct freax_sysinfo *)(uintptr_t)regs->rdi);
        break;
    case FX_getuid:
        ret = sys_getuid();
        break;
    case FX_getgid:
        ret = sys_getgid();
        break;
    case FX_geteuid:
        ret = sys_geteuid();
        break;
    case FX_getegid:
        ret = sys_getegid();
        break;
    case FX_setuid:
        ret = sys_setuid((u32)regs->rdi);
        break;
    case FX_setgid:
        ret = sys_setgid((u32)regs->rdi);
        break;
    case FX_cgroup:
        ret = sys_cgroup((int)regs->rdi, (u64)regs->rsi);
        break;
    case FX_audit:
        ret = sys_audit((char *)(uintptr_t)regs->rdi, (usize)regs->rsi);
        break;
    case FREAX_SYS_SET_TLS:
        ret = sys_set_tls(regs->rdi);
        break;
    case FREAX_SYS_RANDOM:
        ret = sys_random((void *)(uintptr_t)regs->rdi, (usize)regs->rsi);
        break;
    case FX_getrandom:
        ret = sys_getrandom((void *)(uintptr_t)regs->rdi, (usize)regs->rsi,
                            (unsigned int)regs->rdx);
        break;
    case FX_getentropy:
        ret = sys_getentropy((void *)(uintptr_t)regs->rdi, (usize)regs->rsi);
        break;
    case FX_sethostname:
        ret = sys_sethostname((const char *)(uintptr_t)regs->rdi,
                              (usize)regs->rsi);
        break;
    case FX_gethostname:
        ret = sys_gethostname((char *)(uintptr_t)regs->rdi, (usize)regs->rsi);
        break;
    case FX_clock_settime:
        ret = sys_clock_settime((u32)regs->rdi,
                                (const struct freax_timespec *)(uintptr_t)regs->rsi);
        break;
    case FREAX_SYS_CLOCK:
        ret = sys_clock((u32)regs->rdi,
                        (struct freax_timespec *)(uintptr_t)regs->rsi);
        break;
    case FREAX_SYS_SLEEP:
        ret = sys_sleep((const struct freax_timespec *)(uintptr_t)regs->rdi,
                        (struct freax_timespec *)(uintptr_t)regs->rsi);
        break;
    case FREAX_SYS_FORK:
        ret = sys_fork(regs);
        break;
    case FREAX_SYS_CLONE:
        ret = sys_clone(regs, regs->rdi, regs->rsi, regs->rdx, regs->r10,
                        regs->r8);
        break;
    case FREAX_SYS_FUTEX:
        ret = sys_futex(regs->rdi, (int)regs->rsi, (u32)regs->rdx,
                        regs->r10, regs->r8);
        break;
    case FREAX_SYS_SET_ROBUST_LIST:
        ret = sys_set_robust_list(regs->rdi);
        break;
    case FX_ioctl:
        ret = sys_ioctl((int)regs->rdi, (unsigned long)regs->rsi,
                        (unsigned long)regs->rdx);
        break;
    case FREAX_SYS_TCGETPGRP:
        ret = sys_tcgetpgrp((int)regs->rdi);
        break;
    case FREAX_SYS_TCSETPGRP:
        ret = sys_tcsetpgrp((int)regs->rdi, (pid_t)regs->rsi);
        break;
    case FREAX_SYS_RT_SIGACTION:
        ret = sys_rt_sigaction((int)regs->rdi,
                               (const struct freax_sigaction *)(uintptr_t)regs->rsi,
                               (struct freax_sigaction *)(uintptr_t)regs->rdx);
        break;
    case FREAX_SYS_RT_SIGPROCMASK:
        ret = sys_rt_sigprocmask((int)regs->rdi, (const u32 *)(uintptr_t)regs->rsi,
                                 (u32 *)(uintptr_t)regs->rdx);
        break;
    case FREAX_SYS_SIGALTSTACK:
        ret = sys_sigaltstack((const struct freax_stack *)(uintptr_t)regs->rdi,
                              (struct freax_stack *)(uintptr_t)regs->rsi);
        break;
    case FREAX_SYS_RT_SIGRETURN:
        if (signal_return(task, regs) != 0)
            sched_exit(128 + FREAX_SIGSEGV);
        return (long)regs->rax;
    case FREAX_SYS_SETPGID:
        ret = sys_setpgid((pid_t)regs->rdi, (pid_t)regs->rsi);
        break;
    case FREAX_SYS_GETPGID:
        ret = sys_getpgid((pid_t)regs->rdi);
        break;
    case FREAX_SYS_SETSID:
        ret = sys_setsid();
        break;
    case FREAX_SYS_GETSID:
        ret = sys_getsid((pid_t)regs->rdi);
        break;
    case FREAX_SYS_WAITID:
        ret = sys_waitid((int)regs->rdi, (pid_t)regs->rsi,
                         (struct freax_siginfo *)(uintptr_t)regs->rdx,
                         (int)regs->r10);
        break;
    case FREAX_SYS_EXECVE:
        ret = sys_execve(regs, (const char *)(uintptr_t)regs->rdi);
        break;
    case FREAX_SYS_KILL:
        ret = sys_kill((pid_t)regs->rdi, (int)regs->rsi);
        break;
    case FREAX_SYS_WAIT4:
        ret = sys_wait4((pid_t)regs->rdi, (int *)(uintptr_t)regs->rsi,
                        (int)regs->rdx);
        break;
    case FREAX_SYS_YIELD:
        ret = sys_yield();
        break;
    case FX_socket:
        ret = sys_socket((int)regs->rdi);
        break;
    case FX_bind:
        ret = sys_bind((long)regs->rdi, (u32)regs->rsi);
        break;
    case FX_connect:
        ret = sys_connect((long)regs->rdi,
                          (const struct freax_sockaddr *)(uintptr_t)regs->rsi);
        break;
    case FX_listen:
        ret = sys_listen((long)regs->rdi, (int)regs->rsi);
        break;
    case FX_accept:
        ret = sys_accept((long)regs->rdi);
        break;
    case FX_send:
        ret = sys_send((long)regs->rdi, (const void *)(uintptr_t)regs->rsi,
                       (usize)regs->rdx);
        break;
    case FX_sendto:
        ret = sys_sendto((long)regs->rdi, (const void *)(uintptr_t)regs->rsi,
                         (usize)regs->rdx,
                         (const struct freax_sockaddr *)(uintptr_t)regs->r10);
        break;
    case FX_recv:
        ret = sys_recv((long)regs->rdi, (void *)(uintptr_t)regs->rsi,
                       (usize)regs->rdx);
        break;
    case FX_recvfrom:
        ret = sys_recvfrom((long)regs->rdi, (void *)(uintptr_t)regs->rsi,
                           (usize)regs->rdx,
                           (struct freax_sockaddr *)(uintptr_t)regs->r10);
        break;
    case FX_netinfo:
        ret = sys_netinfo((struct freax_netinfo *)(uintptr_t)regs->rdi);
        break;
    case FX_netfilter:
        ret = sys_netfilter((int)regs->rdi,
                            (const struct freax_netfilter_rule *)(uintptr_t)regs->rsi);
        break;
    case FX_filter:
        ret = sys_filter((long)regs->rdi, (const void *)(uintptr_t)regs->rsi,
                         (u32)regs->rdx);
        break;
    case FX_epoll_create:
        ret = fx_epoll_create((int)regs->rdi);
        break;
    case FX_epoll_ctl:
        ret = fx_epoll_ctl((int)regs->rdi, (int)regs->rsi, (long)regs->rdx,
                           (u32)regs->r10);
        break;
    case FX_epoll_wait:
        ret = sys_epoll_wait_user((int)regs->rdi,
                                  (struct freax_epoll_event *)(uintptr_t)regs->rsi,
                                  (int)regs->rdx, (int)regs->r10);
        break;
    case FX_ping:
        ret = sys_ping((u32)regs->rdi);
        break;
    case FX_unshare:
        ret = sys_unshare((long)regs->rdi);
        break;
    case FX_restrict:
        ret = sys_restrict((const u16 *)(uintptr_t)regs->rdi, (usize)regs->rsi);
        break;
    case FX_capget:
        ret = sys_capget();
        break;
    case FX_capdrop:
        ret = sys_capdrop(regs->rdi);
        break;
    case FX_init_module:
        ret = sys_init_module((const void *)(uintptr_t)regs->rdi,
                              (usize)regs->rsi,
                              (const char *)(uintptr_t)regs->rdx);
        break;
    case FX_delete_module:
        ret = sys_delete_module((const char *)(uintptr_t)regs->rdi);
        break;
    case FX_uname:
        ret = sys_uname((struct freax_utsname *)(uintptr_t)regs->rdi);
        break;
    case FX_audio_info:
        ret = sys_audio_info((struct freax_audio_info *)(uintptr_t)regs->rdi);
        break;
    case FX_audio_play:
        ret = sys_audio_play((const void *)(uintptr_t)regs->rdi,
                             (usize)regs->rsi, (u32)regs->rdx);
        break;
    case FX_audio_volume:
        ret = sys_audio_volume((int)regs->rdi);
        break;
    case FX_audio_submit:
        ret = sys_audio_submit((const void *)(uintptr_t)regs->rdi,
                               (usize)regs->rsi, (u32)regs->rdx);
        break;
    case FX_audio_drain:
        ret = audio_drain();
        break;
    case FX_audio_flush:
        ret = audio_flush();
        break;
    case FX_gettimeofday:
        ret = sys_gettimeofday((struct freax_timeval *)(uintptr_t)regs->rdi,
                               (void *)(uintptr_t)regs->rsi);
        break;
    case FX_access:
        ret = sys_access((const char *)(uintptr_t)regs->rdi, (int)regs->rsi);
        break;
    case FX_sync:
        ret = sys_sync();
        break;
    case FX_clear:
        console_clear();
        ret = 0;
        break;
    case FX_console_gen:
        ret = (long)console_kmsg_generation();
        break;
    case FX_shutdown:
        machine_poweroff();
        ret = 0;
        break;
    case FX_reboot:
        machine_restart();
        ret = 0;
        break;
    case FREAX_SYS_BRK:
        if (!task || !task->mm) {
            ret = -EINVAL;
        } else if (regs->rdi > task->mm->brk_end &&
                   rlimit_as_blocks(task, regs->rdi - task->mm->brk_end)) {
            ret = (long)task->mm->brk_end;
        } else {
            ret = (long)mm_brk(task->mm, regs->rdi);
        }
        break;
    default:
        if (unknown_syscalls++ < 8)
            pr_warn("syscall: unsupported nr=%lu pid=%d\n", (unsigned long)nr,
                    task ? task->pid : -1);
        ret = -ENOSYS;
        break;
    }
    regs->rax = (u64)ret;
    return ret;
}
