#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/mm.h>
#include <freax/panic.h>
#include <freax/sched.h>
#include <freax/mm_types.h>
#include <freax/syscall.h>
#include <freax/user.h>
#include <freax/fs.h>
#include <freax/fpu.h>
#include <freax/pidns.h>
#include <asm/pgtable.h>
#include <asm/boot.h>
#include <asm/cpu.h>
#include <asm/idt.h>
#include <uapi/freax/syscall.h>
#include <user_image.h>

#define EXEC_ARG_MAX_ARGS 32
#define EXEC_ARG_MAX_LEN 256
#define INIT_ELF_MAX (64 * 1024)

static u8 init_elf[INIT_ELF_MAX] __attribute__((aligned(16)));

static void exec_snapshot_arg(char *dst, const char *src, usize cap)
{
    usize j = 0;

    if (!src) {
        dst[0] = 0;
        return;
    }
    if ((u64)(uintptr_t)src >= (u64)USER_TOP) {
        usize n = strlen(src);

        if (n >= cap)
            n = cap - 1;
        memcpy(dst, src, n);
        dst[n] = 0;
        return;
    }
    for (; j + 1 < cap; j++) {
        char c;

        if (copy_from_user(&c, src + j, 1) != 0)
            break;
        dst[j] = c;
        if (!c)
            break;
    }
    dst[j] = 0;
}

static void user_trampoline(void *arg)
{
    struct task *t = sched_current();

    (void)arg;
    if (!t)
        panic("user: no current task");
    sched_trampoline_enter();
    syscall_set_user_context(t->kstack_top);
    gdt_set_kernel_stack(t->kstack_top);
    user_enter_ring3(t->user_rip, t->user_rsp);
}

static void user_fork_child_trampoline(void *arg)
{
    struct task *t = sched_current();

    (void)arg;
    if (!t || !t->fork_frame)
        panic("user: fork child without frame");
    sched_trampoline_enter();
    syscall_set_user_context(t->kstack_top);
    gdt_set_kernel_stack(t->kstack_top);
    write_msr(MSR_FS_BASE, t->fs_base);
    if (t->fork_frame && t->set_child_tid) {
        pid_t self = t->pid_ns ? pidns_to_local(t->pid_ns, t->pid) : t->pid;

        (void)copy_to_user((void *)(uintptr_t)t->set_child_tid, &self,
                           sizeof(self));
    }
    user_enter_ring3_regs(t->fork_frame);
}

int user_fork_current_ex(void *frame, u64 flags, u64 ptid, u64 ctid)
{
    struct task *parent = sched_current();
    struct mm_struct *child_mm;
    struct task *child;
    struct pt_regs *copy;
    u64 irq;
    int result = -ENOMEM;
    pid_t child_pid = 0;

    if (!parent || !parent->mm || !frame)
        return -EINVAL;
    copy = kmalloc(sizeof(*copy));
    if (!copy)
        return -ENOMEM;
    memcpy(copy, frame, sizeof(*copy));
    copy->rax = 0;
    if (parent->rlimit_nproc != FX_RLIMIT_INFINITY &&
        sched_user_task_count(parent->uid) >= parent->rlimit_nproc)
        return -EAGAIN;
    if (parent->cgroup_pids_max &&
        sched_cgroup_task_count(parent->cgroup_id) >=
        parent->cgroup_pids_max)
        return -EAGAIN;
    child_mm = mm_fork(parent->mm);
    if (!child_mm) {
        kfree(copy);
        return -ENOMEM;
    }
    irq = irq_save();
    child = kthread_create_stopped("user", user_fork_child_trampoline);
    if (child) {
        if (!child->fds)
            result = -ENOMEM;
        else if (parent->fds)
            result = fs_fd_table_copy(child->fds, parent->fds);
        else
            result = 0;
    }
    if (child && result == 0) {
        child->flags |= TF_USER | (parent->flags & TF_LINUX_ABI);
        child->tgid = child->pid;
        child->mm = child_mm;
        child->cr3 = child_mm->pml4_phys;
        child->fork_frame = copy;
        child->user_rip = copy->rip;
        child->user_rsp = copy->rsp;
        child->set_child_tid = (flags & FX_CLONE_CHILD_SETTID) ? ctid : 0;
        child->clear_child_tid = (flags & FX_CLONE_CHILD_CLEARTID) ? ctid : 0;
        child->fs_base = parent->fs_base;
        memcpy(child->sig_handler, parent->sig_handler, sizeof(child->sig_handler));
        memcpy(child->sig_restorer, parent->sig_restorer, sizeof(child->sig_restorer));
        memcpy(child->sig_flags, parent->sig_flags, sizeof(child->sig_flags));
        memcpy(child->sig_mask, parent->sig_mask, sizeof(child->sig_mask));
        child->sig_altstack = parent->sig_altstack;
        child->sig_altstack_size = parent->sig_altstack_size;
        child->cgroup_id = parent->cgroup_id;
        child->cgroup_pids_max = parent->cgroup_pids_max;
        child->rlimit_nofile = parent->rlimit_nofile;
        child->rlimit_nofile_max = parent->rlimit_nofile_max;
        child->rlimit_as = parent->rlimit_as;
        child->rlimit_nproc = parent->rlimit_nproc;
        child->pgid = parent->pgid;
        child->sid = parent->sid;
        child->uid = parent->uid;
        child->capabilities = parent->capabilities;
        child->syscall_restricted = parent->syscall_restricted;
        memcpy(child->syscall_allowed, parent->syscall_allowed,
               sizeof(child->syscall_allowed));
        result = pidns_register(parent->child_ns ? parent->child_ns : parent->pid_ns,
                                child->pid);
        if (result >= 0) {
            child->pid_ns = parent->child_ns ? parent->child_ns : parent->pid_ns;
            if (parent->child_ns)
                parent->child_ns = NULL;
            else
                pidns_get(child->pid_ns);
        }
        child->cpu_quota_pct = parent->cpu_quota_pct;
        child->quota_period_ms = parent->quota_period_ms;
        child->cpu_affinity = parent->cpu_affinity;
        child->gid = parent->gid;
        fpu_clone(child, parent);
        strlcpy(child->cwd, parent->cwd, sizeof(child->cwd));
        strlcpy(child->exe_path, parent->exe_path, sizeof(child->exe_path));
        if (result >= 0) {
            child_pid = child->pid;
            if ((flags & FX_CLONE_PARENT_SETTID) && ptid) {
                pid_t local = parent->pid_ns ?
                    pidns_to_local(parent->pid_ns, child->pid) : child->pid;

                (void)copy_to_user((void *)(uintptr_t)ptid, &local,
                                   sizeof(local));
            }
            sched_start_task(child);
        }
    }
    irq_restore(irq);
    if (!child || result < 0) {
        if (child) {
            child->mm = NULL;
            child->fork_frame = NULL;
            sched_discard_task(child);
        }
        mm_release_user(child_mm);
        mm_destroy(child_mm);
        kfree(copy);
        return child ? result : -ENOMEM;
    }
    return parent->pid_ns ? pidns_to_local(parent->pid_ns, child_pid) :
           child_pid;
}

int user_fork_current(void *frame)
{
    return user_fork_current_ex(frame, 0, 0, 0);
}

int user_clone_current(void *frame, u64 flags, u64 stack, u64 tls, u64 ptid, u64 ctid)
{
    struct task *parent = sched_current();
    struct task *child;
    struct pt_regs *copy;
    u64 irq;
    int result = -ENOMEM;
    pid_t local;
    pid_t child_pid = 0;

    if (!parent || !parent->mm || !frame || !stack)
        return -EINVAL;
    if (!(flags & FX_CLONE_VM))
        return -EINVAL;
    if (flags & ~(FX_CLONE_VM | FX_CLONE_SETTLS | FX_CLONE_THREAD |
                  FX_CLONE_FILES | FX_CLONE_CHILD_CLEARTID |
                  FX_CLONE_CHILD_SETTID | FX_CLONE_PARENT_SETTID |
                  FX_CLONE_VFORK))
        return -EINVAL;
    copy = kmalloc(sizeof(*copy));
    if (!copy)
        return -ENOMEM;
    memcpy(copy, frame, sizeof(*copy));
    copy->rax = 0;
    if (stack)
        copy->rsp = stack;
    irq = irq_save();
    child = kthread_create_stopped("user", user_fork_child_trampoline);
    if (child) {
        if (flags & FX_CLONE_FILES) {
            if (child->fds) {
                fs_fd_table_free(child->fds);
                child->fds = NULL;
            }
            if (parent->fds) {
                child->fds = parent->fds;
                fs_fd_table_get(parent->fds);
            }
            result = 0;
        } else if (!child->fds) {
            result = -ENOMEM;
        } else if (parent->fds) {
            result = fs_fd_table_copy(child->fds, parent->fds);
        } else {
            result = 0;
        }
    }
    if (child && result == 0) {
        child->flags |= TF_USER | (parent->flags & TF_LINUX_ABI);
        child->mm = parent->mm;
        child->cr3 = parent->mm->pml4_phys;
        child->fork_frame = copy;
        child->user_rip = copy->rip;
        child->user_rsp = copy->rsp;
        child->fs_base = (flags & FX_CLONE_SETTLS) ? tls : parent->fs_base;
        memcpy(child->sig_handler, parent->sig_handler, sizeof(child->sig_handler));
        memcpy(child->sig_restorer, parent->sig_restorer, sizeof(child->sig_restorer));
        memcpy(child->sig_flags, parent->sig_flags, sizeof(child->sig_flags));
        memcpy(child->sig_mask, parent->sig_mask, sizeof(child->sig_mask));
        child->sig_altstack = parent->sig_altstack;
        child->sig_altstack_size = parent->sig_altstack_size;
        child->tgid = (flags & FX_CLONE_THREAD) ? parent->tgid : child->pid;
        child->pgid = parent->pgid;
        child->sid = parent->sid;
        child->clear_child_tid = (flags & FX_CLONE_CHILD_CLEARTID) ? ctid : 0;
        child->set_child_tid = (flags & FX_CLONE_CHILD_SETTID) ? ctid : 0;
        if (flags & FX_CLONE_VFORK) {
            u32 *sync = kmalloc(sizeof(*sync));

            if (sync) {
                *sync = 0;
                child->vfork_done = sync;
            }
        }
        child->uid = parent->uid;
        child->gid = parent->gid;
        child->capabilities = parent->capabilities;
        child->syscall_restricted = parent->syscall_restricted;
        memcpy(child->syscall_allowed, parent->syscall_allowed,
               sizeof(child->syscall_allowed));
        child->cpu_quota_pct = parent->cpu_quota_pct;
        child->quota_period_ms = parent->quota_period_ms;
        child->cpu_affinity = parent->cpu_affinity;
        child->rlimit_nofile = parent->rlimit_nofile;
        child->rlimit_nofile_max = parent->rlimit_nofile_max;
        child->rlimit_as = parent->rlimit_as;
        child->rlimit_nproc = parent->rlimit_nproc;
        fpu_clone(child, parent);
        strlcpy(child->cwd, parent->cwd, sizeof(child->cwd));
        strlcpy(child->exe_path, parent->exe_path, sizeof(child->exe_path));
        result = pidns_register(parent->child_ns ? parent->child_ns : parent->pid_ns,
                                child->pid);
        if (result >= 0) {
            child->pid_ns = parent->child_ns ? parent->child_ns : parent->pid_ns;
            if (parent->child_ns)
                parent->child_ns = NULL;
            else
                pidns_get(child->pid_ns);
            local = parent->pid_ns ? pidns_to_local(parent->pid_ns, child->pid) :
                    child->pid;
            __atomic_add_fetch(&parent->mm->refcount, 1, __ATOMIC_ACQ_REL);
            if ((flags & FX_CLONE_PARENT_SETTID) && ptid)
                copy_to_user((void *)(uintptr_t)ptid, &local, sizeof(local));
            if ((flags & FX_CLONE_CHILD_SETTID) && ctid)
                copy_to_user((void *)(uintptr_t)ctid, &local, sizeof(local));
            child_pid = child->pid;
            sched_start_task(child);
        }
    }
    irq_restore(irq);
    if (!child || result < 0) {
        if (child) {
            child->mm = NULL;
            child->fork_frame = NULL;
            sched_discard_task(child);
        }
        kfree(copy);
        return child ? result : -ENOMEM;
    }
    if ((flags & FX_CLONE_VFORK) && child->vfork_done) {
        u32 *sync = child->vfork_done;

        while (!__atomic_load_n(sync, __ATOMIC_ACQUIRE))
            sched_sleep_ms(1);
        kfree(sync);
    }
    return parent->pid_ns ? pidns_to_local(parent->pid_ns, child_pid) :
           child_pid;
}

static int spawn_image(const u8 *image, usize len, const char *name)
{
    struct mm_struct *mm;
    struct task *task;
    u64 entry = 0;
    u64 stack = 0;
    u64 irq;
    int ret;
    int pid = 0;
    int linux_abi = elf_is_linux_image(image, len);

    mm = mm_create();
    if (!mm)
        return -ENOMEM;
    ret = elf_load(mm, image, len, &entry, &stack);
    if (ret != 0) {
        mm_release_user(mm);
        mm_destroy(mm);
        return ret;
    }
    irq = irq_save();
    task = kthread_create_stopped(name, user_trampoline);
    if (task) {
        task->flags |= TF_USER;
        if (linux_abi)
            task->flags |= TF_LINUX_ABI;
        task->capabilities = FREAX_CAP_SYS_MODULE;
        task->mm = mm;
        task->cr3 = mm->pml4_phys;
        task->user_rip = entry;
        task->user_rsp = stack;
        pid = task->pid;
        sched_start_task(task);
    }
    irq_restore(irq);
    if (!task) {
        mm_release_user(mm);
        mm_destroy(mm);
        return -ENOMEM;
    }
    pr_info("exec: %s entry=%lx stack=%lx pid=%d\n", name, entry, stack, pid);
    return pid;
}

static int read_full(int fd, void *buf, usize size)
{
    usize total = 0;

    while (total < size) {
        int n = fs_read(fd, (u8 *)buf + total, size - total);

        if (n <= 0)
            return total ? (int)total : n;
        total += (usize)n;
    }
    return (int)total;
}

static int spawn_path(const char *path)
{
    u32 type = 0;
    usize size = 0;
    void *buf;
    int fd;
    int ret;

    if (fs_stat(path, &size, &type) != 0 || type != FS_TYPE_FILE ||
        size == 0 || size > FS_FILE_MAX)
        return -ENOENT;
    if (size <= INIT_ELF_MAX) {
        buf = init_elf;
    } else {
        buf = kmalloc(size);
        if (!buf)
            return -ENOMEM;
    }
    fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0) {
        if (buf != init_elf)
            kfree(buf);
        return fd;
    }
    ret = read_full(fd, buf, size);
    fs_close(fd);
    if (ret <= 0) {
        if (buf != init_elf)
            kfree(buf);
        return -ENOEXEC;
    }
    ret = spawn_image(buf, (usize)ret, path);
    if (buf != init_elf)
        kfree(buf);
    return ret < 0 ? ret : 0;
}

int user_spawn_hello(void)
{
    return spawn_image(freax_user_image, sizeof(freax_user_image), "init") < 0 ?
           -ENOEXEC : 0;
}

int user_exec_path(const char *path)
{
    return user_exec_path_args(path, NULL, 0);
}

int user_exec_path_args(const char *path, char *const argv[], int argc)
{
    return user_exec_path_env(path, argv, argc, NULL, 0);
}

int user_exec_path_env(const char *path, char *const argv[], int argc,
                       char *const envp[], int envc)
{
    struct task *t = sched_current();
    struct mm_struct *mm;
    struct mm_struct *old;
    void *buf;
    usize size = 0;
    u32 type = 0;
    u64 entry = 0;
    u64 stack = 0;
    u64 flags;
    int linux_abi;
    int fd;
    int ret;

    if (!t || !(t->flags & TF_USER))
        return -EINVAL;
    {
        static char rpath[FS_PATH_MAX];

        if ((!strcmp(path, "/proc/self/exe") ||
             !strcmp(path, "/proc/thread-self/exe")) && t->exe_path[0]) {
            strlcpy(rpath, t->exe_path, sizeof(rpath));
            path = rpath;
        }
    }
    if (fs_stat(path, &size, &type) != 0 || type != FS_TYPE_FILE)
        return -ENOENT;
    ret = fs_exec_check(path);
    if (ret != 0)
        return ret;
    if (size == 0 || size > FS_FILE_MAX)
        return -ENOEXEC;
    if (size > (8ull * 1024 * 1024)) {
        /* Large Linux ELF images (Electron/Chromium apps) cannot be read
         * whole into kmalloc; detect the ABI from the header and let the
         * file-backed ELF loader stream segments directly into pages. */
        u8 *hdr = kmalloc(16384);

        if (!hdr) {
            pr_err("exec: large header alloc failed\n");
            return -ENOMEM;
        }
        fd = fs_open(path, FS_O_RDONLY);
        if (fd < 0) {
            kfree(hdr);
            return fd;
        }
        ret = 0;
        while (ret < 16384 && (usize)ret < size) {
            int n = fs_read(fd, hdr + ret,
                            (usize)(16384 - ret));

            if (n <= 0)
                break;
            ret += n;
        }
        fs_close(fd);
        linux_abi = ret > 0 ? elf_is_linux_image(hdr, (usize)ret) : 0;
        kfree(hdr);
        if (!linux_abi)
            return -ENOEXEC;
        mm = mm_create();
        if (!mm) {
            pr_err("exec large: mm_create failed\n");
            return -ENOMEM;
        }
        {
            char *kargv[EXEC_ARG_MAX_ARGS];
            char *kargs = NULL;
            int kargc = 0;

            if (argv && argc > 0) {
                if (argc > EXEC_ARG_MAX_ARGS)
                    argc = EXEC_ARG_MAX_ARGS;
                kargs = kmalloc((usize)argc * EXEC_ARG_MAX_LEN);
                if (!kargs) {
                    mm_release_user(mm);
                    mm_destroy(mm);
                    return -ENOMEM;
                }
                for (int i = 0; i < argc; i++) {
                    kargv[i] = kargs + (usize)i * EXEC_ARG_MAX_LEN;
                    exec_snapshot_arg(kargv[i], argv[i], EXEC_ARG_MAX_LEN);
                }
                kargc = argc;
            }
            ret = elf_load_path_args(mm, path, size, &entry, &stack,
                                     kargc ? kargv : NULL, kargc,
                                     envp, envc);
            kfree(kargs);
        }
        if (ret != 0) {
            mm_release_user(mm);
            mm_destroy(mm);
            return ret;
        }
        goto image_loaded;
    }
    buf = kmalloc(size);
    if (!buf)
        return -ENOMEM;
    fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0) {
        kfree(buf);
        return fd;
    }
    ret = read_full(fd, buf, size);
    fs_close(fd);
    if (ret <= 0) {
        kfree(buf);
        return -ENOEXEC;
    }
    linux_abi = elf_is_linux_image(buf, (usize)ret);
    mm = mm_create();
    if (!mm) {
        kfree(buf);
        return -ENOMEM;
    }
    {
        char *kargv[EXEC_ARG_MAX_ARGS];
        char *kargs = NULL;
        int kargc = 0;

        if (argv && argc > 0) {
            if (argc > EXEC_ARG_MAX_ARGS)
                argc = EXEC_ARG_MAX_ARGS;
            kargs = kmalloc((usize)argc * EXEC_ARG_MAX_LEN);
            if (!kargs) {
                mm_release_user(mm);
                mm_destroy(mm);
                kfree(buf);
                return -ENOMEM;
            }
            for (int i = 0; i < argc; i++) {
                kargv[i] = kargs + (usize)i * EXEC_ARG_MAX_LEN;
                exec_snapshot_arg(kargv[i], argv[i], EXEC_ARG_MAX_LEN);
            }
            kargc = argc;
        }
        ret = elf_load_args(mm, buf, size, &entry, &stack,
                            kargc ? kargv : NULL, kargc, envp, envc);
        kfree(kargs);
    }
    kfree(buf);
    if (ret != 0) {
        mm_release_user(mm);
        mm_destroy(mm);
        return ret;
    }
image_loaded:
    old = t->mm;
    if (old)
        mm->max_pages = old->max_pages;
    fs_close_cloexec();
    flags = irq_save();
    t->mm = mm;
    t->cr3 = mm->pml4_phys;
    t->user_rip = entry;
    t->user_rsp = stack;
    strlcpy(t->exe_path, path, sizeof(t->exe_path));
    if (linux_abi)
        t->flags |= TF_LINUX_ABI;
    else
        t->flags &= ~(u32)TF_LINUX_ABI;
    fpu_reset(t);
    mm_switch(mm);
    syscall_set_user_context(t->kstack_top);
    gdt_set_kernel_stack(t->kstack_top);
    irq_restore(flags);
    if (old)
        mm_put(old);
    if (t->vfork_done) {
        void *d = t->vfork_done;

        t->vfork_done = NULL;
        __atomic_store_n((u32 *)d, 1u, __ATOMIC_RELEASE);
    }
    return 0;
}

void user_init(void)
{
    const char *cmd = boot_cmdline();
    const char *arg = cmd ? strstr(cmd, "init=") : NULL;
    char path[FS_PATH_MAX];

    syscall_init();
    path[0] = 0;
    if (arg) {
        usize n = 0;

        arg += 5;
        while (arg[n] && arg[n] != ' ' && n + 1 < sizeof(path)) {
            path[n] = arg[n];
            n++;
        }
        path[n] = 0;
    }
    if (path[0]) {
        int ret = spawn_path(path);

        if (ret == 0) {
            pr_info("exec: init path=%s\n", path);
            return;
        }
        pr_err("user: init path=%s failed=%d\n", path, ret);
    }
    if (user_spawn_hello() != 0)
        pr_err("user: init spawn failed\n");
}

void user_fault_terminate(struct pt_regs *regs, u64 va)
{
    struct task *t = sched_current();

    {
        u64 sr = 0, ar = 0, code0 = 0, code1 = 0;
        if (t && t->fs_base) {
            (void)copy_from_user(&sr, (const void *)(uintptr_t)(t->fs_base + 0x640), 8);
            (void)copy_from_user(&ar, (const void *)(uintptr_t)(t->fs_base + 0x648), 8);
        }
        (void)copy_from_user(&code0, (const void *)(uintptr_t)regs->rip, 8);
        (void)copy_from_user(&code1, (const void *)(uintptr_t)(regs->rip + 8), 8);
        pr_err("[user] pid %d tgid=%d comm=%s segfault at %016lx rip=%016lx err=%lx "
               "rax=%lx rdi=%lx rsi=%lx rdx=%lx rsp=%lx fs=%lx sr=%lx ar=%lx\n",
               t ? t->pid : -1, t ? t->tgid : -1,
               t ? t->name : "?", va, regs->rip,
               regs->error, regs->rax, regs->rdi, regs->rsi, regs->rdx,
               regs->rsp, t ? t->fs_base : 0, sr, ar);
        pr_err("  regs rbx=%lx rcx=%lx rbp=%lx r8=%lx r9=%lx r10=%lx r11=%lx r12=%lx r13=%lx r14=%lx r15=%lx\n",
               regs->rbx, regs->rcx, regs->rbp, regs->r8, regs->r9,
               regs->r10, regs->r11, regs->r12, regs->r13, regs->r14,
               regs->r15);
        pr_err("  code=%016lx %016lx\n", (unsigned long)code0,
               (unsigned long)code1);
        {
            u64 stk[8] = {0};
            (void)copy_from_user(stk, (const void *)(uintptr_t)regs->rsp,
                                 sizeof(stk));
            pr_err("  stk=%lx,%lx,%lx,%lx,%lx,%lx,%lx,%lx\n",
                   stk[0], stk[1], stk[2], stk[3], stk[4], stk[5], stk[6], stk[7]);
        }
        if (t && t->mm) {
            pr_err("  fault-vma va=%lx\n", va);
            mm_debug_vma_near(t->mm, va);
            pr_err("  rsp-vma va=%lx\n", regs->rsp);
            mm_debug_vma_near(t->mm, regs->rsp);
            pr_err("  rip-vma va=%lx\n", regs->rip);
            mm_debug_vma_near(t->mm, regs->rip);
        }
    }
    sched_exit(128 + FREAX_SIGSEGV);
}
