#include <freax/types.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/vfs.h>
#include <freax/fs.h>
#include <freax/pci.h>
#include <freax/printk.h>
#include <freax/bluetooth.h>
#include <freax/wifi.h>
#include <freax/time.h>
#include <freax/mm.h>
#include <freax/mm_types.h>
#include <freax/user.h>
#include <freax/sched.h>
#include <freax/net.h>
#include <freax/blkdev.h>
#include <freax/spinlock.h>
#include <freax/audit.h>
#include <freax/audio.h>
#include <freax/irqsoff.h>
#include <freax/module.h>
#include <freax/panic.h>
#include <freax/version.h>
#include <freax/vmmouse.h>
#include <asm/boot.h>
#include <asm/console.h>
#include <asm/percpu.h>
#include <asm/setup.h>
#include <asm/serial.h>
#include <asm/smp.h>

#define PROC_TEXT_MAX 2048

static struct vfs_node proc_root = {
    .type = VFS_DIR,
    .ino = 1,
    .size = 0,
    .mode = 0555,
    .path = "/proc",
};

static const char *const proc_names[] = {
    "uptime", "meminfo", "tasks", "version", "audit", "irqsoff", "modules",
    "build", "cmdline", "cpuinfo", "firmware", "display", "pci", "serial",
    "partitions", "net", "kmsg", "bluetooth", "tlb", "gpu", "rng",
    "vmmouse", "sb16", "battery", "stat", "mounts", "mountinfo", "health",
};

usize gpu_proc_dump(char *buf, usize cap);
usize virtio_rng_proc_dump(char *buf, usize cap);
usize acpi_battery_proc_dump(char *buf, usize cap);

static usize gen_self_maps(char *buf, usize cap);
static usize gen_maps_for(struct task *t, char *buf, usize cap);

static int proc_parse_pid(const char *name, pid_t *out)
{
    long v = 0;
    int digits = 0;

    if (!name || !*name)
        return 0;
    for (const char *p = name; *p; p++) {
        if (*p < '0' || *p > '9')
            return 0;
        v = v * 10 + (*p - '0');
        digits++;
        if (v > 0x7fffffffL)
            return 0;
    }
    if (!digits || v <= 0)
        return 0;
    *out = (pid_t)v;
    return 1;
}

static int proc_parse_fd(const char *name, int *out)
{
    long v = 0;
    int digits = 0;

    if (!name || !*name)
        return 0;
    for (const char *p = name; *p; p++) {
        if (*p < '0' || *p > '9')
            return 0;
        v = v * 10 + (*p - '0');
        digits++;
        if (v >= FS_MAX_FDS)
            return 0;
    }
    if (!digits)
        return 0;
    *out = (int)v;
    return 1;
}

static int proc_is_task_dir(const char *path)
{
    usize n;

    if (!path)
        return 0;
    n = strlen(path);
    while (n > 1 && path[n - 1] == '/')
        n--;
    if (n == 0)
        return 0;
    if ((n == strlen("/proc/self/task") &&
         !strncmp(path, "/proc/self/task", n)) ||
        (n == strlen("/proc/thread-self/task") &&
         !strncmp(path, "/proc/thread-self/task", n)))
        return 1;
    return 0;
}

static int proc_thread_dir_tid(const char *path, pid_t *tid)
{
    const char *pref[2] = { "/proc/self/task/", "/proc/thread-self/task/" };
    char b[32];
    usize n;

    if (!path)
        return 0;
    for (int i = 0; i < 2; i++) {
        usize pl = strlen(pref[i]);

        if (strncmp(path, pref[i], pl) != 0)
            continue;
        n = strlen(path + pl);
        if (n == 0 || n >= sizeof(b))
            return 0;
        for (usize k = 0; k < n; k++) {
            if (path[pl + k] == '/') {
                if (k + 1 != n)
                    return 0;
                n = k;
                break;
            }
            b[k] = path[pl + k];
        }
        if (n == 0 || n >= sizeof(b))
            return 0;
        memcpy(b, path + pl, n);
        b[n] = 0;
        return proc_parse_pid(b, tid);
    }
    return 0;
}

static int proc_thread_file(const char *path, pid_t *tid, char *file,
                            usize fcap)
{
    const char *pref[2] = { "/proc/self/task/", "/proc/thread-self/task/" };
    char b[32];
    usize pl, n;
    const char *slash;

    if (!path)
        return 0;
    for (int i = 0; i < 2; i++) {
        pl = strlen(pref[i]);
        if (strncmp(path, pref[i], pl) != 0)
            continue;
        slash = strchr(path + pl, '/');
        if (!slash || !slash[1])
            return 0;
        n = (usize)(slash - (path + pl));
        if (n == 0 || n >= sizeof(b))
            return 0;
        memcpy(b, path + pl, n);
        b[n] = 0;
        if (!proc_parse_pid(b, tid))
            return 0;
        strlcpy(file, slash + 1, fcap);
        return 1;
    }
    return 0;
}

int proc_task_nlink(const char *path)
{
    char norm[FS_PATH_MAX];
    struct task *t = sched_current();
    pid_t ids[128];
    int n;
    usize len;

    if (!path || !proc_is_task_dir(path))
        return -1;
    len = strlen(path);
    while (len > 1 && path[len - 1] == '/')
        len--;
    if (len >= sizeof(norm))
        return -1;
    memcpy(norm, path, len);
    norm[len] = 0;
    if (!proc_is_task_dir(norm))
        return -1;
    if (!t)
        return 3;
    n = sched_thread_ids(t->tgid, ids, 128);
    return 2 + n;
}

static int gen_task_stat_line(struct task *t, char *buf, usize cap)
{
    int threads = sched_thread_ids(t->tgid, NULL, 0);

    if (threads <= 0)
        threads = 1;
    return snprintf(buf, cap,
        "%d (%s) S %d %d %d 0 -1 0 0 0 0 0 %lu %lu 0 0 20 0 %d 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n",
        t->pid, t->name[0] ? t->name : "task", t->ppid, t->pgid, t->sid,
        (unsigned long)sched_ticks_of(t), (unsigned long)sched_ticks_of(t),
        threads);
}

static int gen_task_status(struct task *t, char *buf, usize cap)
{
    int threads = sched_thread_ids(t->tgid, NULL, 0);

    if (threads <= 0)
        threads = 1;
    return snprintf(buf, cap,
        "Name:\t%.15s\nState:\tS (sleeping)\nTgid:\t%d\nPid:\t%d\nPPid:\t%d\n"
        "Uid:\t%u\t%u\t%u\t%u\nGid:\t%u\t%u\t%u\t%u\n"
        "Threads:\t%d\nVmSize:\t0 kB\nVmRSS:\t0 kB\n",
        t->name[0] ? t->name : "task", t->tgid, t->pid, t->ppid,
        t->uid, t->uid, t->uid, t->uid, t->gid, t->gid, t->gid, t->gid,
        threads);
}

static int proc_parse_pid_path(const char *path, pid_t *pid,
                               const char **rest)
{
    const char *p;
    long v = 0;
    int d = 0;

    if (!path || strncmp(path, "/proc/", 6) != 0)
        return 0;
    p = path + 6;
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        d++;
        if (v > 0x7fffffffL)
            return 0;
        p++;
    }
    if (!d || (*p && *p != '/') || v <= 0)
        return 0;
    *pid = (pid_t)v;
    *rest = p;
    return 1;
}

static struct task *proc_task_lookup(pid_t pid)
{
    struct task *t = sched_find_task(pid);

    if (!t)
        return NULL;
    if (t->tgid != pid && t->pid != pid) {
        sched_put_task(t);
        return NULL;
    }
    return t;
}

static int proc_pid_task_file(const char *path, pid_t *pid, pid_t *tid,
                              char *file, usize fcap)
{
    pid_t p;
    const char *rest, *q;
    char nb[32];
    usize n;

    if (!proc_parse_pid_path(path, &p, &rest))
        return 0;
    if (strncmp(rest, "/task/", 6) != 0)
        return 0;
    q = rest + 6;
    n = 0;
    while (*q >= '0' && *q <= '9') {
        if (n + 1 < sizeof(nb))
            nb[n++] = *q;
        q++;
    }
    if (!n || *q != '/' || !q[1])
        return 0;
    nb[n] = 0;
    if (!proc_parse_pid(nb, tid))
        return 0;
    *pid = p;
    strlcpy(file, q + 1, fcap);
    return 1;
}

static int proc_pid_task_dir(const char *path, pid_t *pid, pid_t *tid,
                             const char **file)
{
    pid_t p;
    const char *rest, *q;
    char nb[32];
    usize n;

    if (!proc_parse_pid_path(path, &p, &rest))
        return 0;
    if (strncmp(rest, "/task/", 6) != 0)
        return 0;
    q = rest + 6;
    n = 0;
    while (*q >= '0' && *q <= '9') {
        if (n + 1 < sizeof(nb))
            nb[n++] = *q;
        q++;
    }
    if (!n || (*q && *q != '/'))
        return 0;
    nb[n] = 0;
    if (!proc_parse_pid(nb, tid))
        return 0;
    *pid = p;
    if (file)
        *file = (*q == '/') ? q + 1 : q;
    return 1;
}

static int proc_gen_task_file(struct task *t, const char *file,
                              char *buf, usize cap)
{
    int n;

    if (!t || !file || !buf || !cap)
        return 0;
    if (!strcmp(file, "comm"))
        return snprintf(buf, cap, "%.15s\n", t->name[0] ? t->name : "task");
    if (!strcmp(file, "status"))
        return gen_task_status(t, buf, cap);
    if (!strcmp(file, "stat"))
        return gen_task_stat_line(t, buf, cap);
    if (!strcmp(file, "cmdline")) {
        const char *nm = t->name[0] ? t->name : "task";
        usize sl = strlen(nm) + 1;

        if (sl > cap)
            sl = cap;
        memcpy(buf, nm, sl);
        return (int)sl;
    }
    if (!strcmp(file, "oom_score_adj") || !strcmp(file, "oom_adj"))
        return snprintf(buf, cap, "0\n");
    if (!strcmp(file, "maps")) {
        return (int)gen_maps_for(t, buf, cap);
    }
    if (!strcmp(file, "environ"))
        return 0;
    if (!strcmp(file, "auxv"))
        return 0;
    n = 0;
    return n;
}

static int gen_thread_file(pid_t tid, const char *file, char *buf, usize cap)
{
    struct task *t;
    struct task *self = sched_current();
    pid_t ids[128];
    int n;

    if (!buf || !cap)
        return -EINVAL;
    t = sched_find_task(tid);
    if (!t)
        return 0;
    buf[0] = 0;
    if (!strcmp(file, "comm")) {
        n = snprintf(buf, cap, "%.15s\n", t->name[0] ? t->name : "task");
    } else if (!strcmp(file, "status")) {
        int threads = sched_thread_ids(t->tgid, ids, 128);

        n = snprintf(buf, cap,
                     "Name:\t%s\nState:\tS (sleeping)\nTgid:\t%d\nPid:\t%d\nPPid:\t%d\n"
                     "Uid:\t%u\t%u\t%u\t%u\nGid:\t%u\t%u\t%u\t%u\n"
                     "Threads:\t%d\nVmSize:\t0 kB\nVmRSS:\t0 kB\n",
                     t->name[0] ? t->name : "task", t->tgid, t->pid, t->ppid,
                     t->uid, t->uid, t->uid, t->uid, t->gid, t->gid, t->gid,
                     t->gid, threads);
    } else if (!strcmp(file, "stat")) {
        n = gen_task_stat_line(t, buf, cap);
    } else if (!strcmp(file, "maps")) {
        if (self && self->pid == tid)
            n = (int)gen_self_maps(buf, cap);
        else
            n = snprintf(buf, cap, "\n");
    } else if (!strcmp(file, "cmdline")) {
        const char *nm = t->name[0] ? t->name : "task";
        usize sl = strlen(nm) + 1;

        if (sl > cap)
            sl = cap;
        memcpy(buf, nm, sl);
        n = (int)sl;
    } else {
        n = 0;
    }
    sched_put_task(t);
    if (n < 0)
        n = 0;
    if ((usize)n >= cap)
        n = (int)cap - 1;
    return n;
}

static struct spinlock dhcp_write_lock = SPINLOCK_INITIALIZER("proc-dhcp");
static bool dhcp_write_busy;

static usize gen_uptime(char *buf, usize cap)
{
    u64 ms = time_uptime_ms();
    int n = snprintf(buf, cap, "%lu.%02lu %lu.%02lu\n",
                     (unsigned long)(ms / 1000), (unsigned long)((ms % 1000) / 10),
                     (unsigned long)(ms / 1000), (unsigned long)((ms % 1000) / 10));

    return n > 0 ? (usize)n : 0;
}

static usize gen_meminfo(char *buf, usize cap)
{
    struct meminfo mi;
    int n;

    memset(&mi, 0, sizeof(mi));
    mm_get_info(&mi);
    n = snprintf(buf, cap, "MemTotal: %lu kB\nMemFree: %lu kB\n",
                 (unsigned long)(mi.total_bytes >> 10),
                 (unsigned long)(mi.free_bytes >> 10));
    return n > 0 ? (usize)n : 0;
}

static usize gen_stat(char *buf, usize cap)
{
    u32 ncpu = smp_cpus_online();
    usize used = 0;
    int n;
    u64 total_ticks = time_ticks();
    u64 up_ms = time_uptime_ms();

    n = snprintf(buf, cap, "cpu  %lu 0 %lu %lu 0 0 0 0 0 0\n",
                 (unsigned long)(total_ticks / 2),
                 (unsigned long)(total_ticks / 2),
                 (unsigned long)(total_ticks));
    if (n <= 0 || (usize)n >= cap)
        return 0;
    used = (usize)n;
    for (u32 c = 0; c < ncpu && used + 96 < cap; c++) {
        unsigned long t = (unsigned long)(total_ticks / (u64)(ncpu ? ncpu : 1));

        n = snprintf(buf + used, cap - used, "cpu%u %lu 0 %lu %lu 0 0 0 0 0 0\n",
                     c, t / 2, t / 2, t);
        if (n <= 0)
            break;
        used += (usize)n;
    }
    if (used + 256 < cap) {
        n = snprintf(buf + used, cap - used,
                     "intr 0\nctxt %lu\nbtime %lu\nprocesses %u\n"
                     "procs_running 1\nprocs_blocked 0\nsoftirq 0\n",
                     (unsigned long)sched_switch_count(),
                     (unsigned long)(time_wall_unix() - up_ms / 1000),
                     sched_task_count());
        if (n > 0)
            used += (usize)n;
    }
    return used < cap ? used : cap - 1;
}

static usize gen_mountinfo(char *buf, usize cap, int tab_format)
{
    u32 count = vfs_mount_count();
    usize used = 0;
    int n;

    for (u32 i = 0; i < count && used + 192 < cap; i++) {
        const char *path = NULL;
        const char *type;
        const char *src;

        if (vfs_mount_at(i, &path) != 0)
            continue;
        if (!path)
            path = "";
        if (!path[0])
            path = "/";
        type = vfs_mount_type_at(i);
        if (!strcmp(type, "ext2") || !strcmp(type, "fat32") ||
            !strcmp(type, "exfat") || !strcmp(type, "f2fs"))
            src = "/dev/sda";
        else if (!strcmp(type, "proc"))
            src = "proc";
        else if (!strcmp(type, "sysfs"))
            src = "sysfs";
        else if (!strcmp(type, "devtmpfs"))
            src = "devtmpfs";
        else if (!strcmp(type, "ramfs"))
            src = "tmpfs";
        else
            src = "none";
        if (tab_format)
            n = snprintf(buf + used, cap - used,
                         "%s %s %s rw,relatime 0 0\n", src, path, type);
        else
            n = snprintf(buf + used, cap - used,
                         "%u 1 0:1 / %s rw,relatime shared:%u - %s %s rw\n",
                         i + 1, path, i + 1, type, src);
        if (n <= 0)
            break;
        used += (usize)n;
    }
    return used < cap ? used : cap - 1;
}

static usize gen_tasks(char *buf, usize cap)
{
    int n = sched_task_lines(buf, cap);

    return n > 0 ? (usize)n : 0;
}

static usize gen_tlb(char *buf, usize cap)
{
    int n = snprintf(buf, cap, "confirmed=%lu cpus=%u\n",
                     (unsigned long)smp_tlb_confirmed_count(),
                     smp_cpus_online());

    return n > 0 ? (usize)n : 0;
}


static usize gen_health(char *buf, usize cap)
{
    struct meminfo mi;
    u64 retries = 0, slow = 0, timeouts = 0;
    u32 cpus = smp_cpus_online();
    u32 tasks = sched_task_count();
    u32 blocks = blkdev_count();
    u32 mounts = vfs_mount_count();
    u64 confirmed = smp_tlb_confirmed_count();
    u64 panics = panic_get_count();
    u64 irq_us = irqsoff_max_ns() / 1000ull;
    int n;

    memset(&mi, 0, sizeof(mi));
    mm_get_info(&mi);
    smp_tlb_get_stats(&retries, &slow, &timeouts);
    n = snprintf(buf, cap,
                 "state=ok\nversion=%s\nuptime_ms=%lu\ncpus_online=%u\n"
                 "tasks=%u\nmemory_total_kb=%lu\nmemory_free_kb=%lu\n"
                 "block_devices=%u\nmounts=%u\n"
                 "tlb_confirmed=%lu\ntlb_retries=%lu\ntlb_slow=%lu\ntlb_timeouts=%lu\n"
                 "irqsoff_max_us=%lu\nirqsoff_samples=%lu\npanics=%lu\n",
                 FREAX_VERSION_STRING, (unsigned long)time_uptime_ms(), cpus,
                 tasks, (unsigned long)(mi.total_bytes >> 10),
                 (unsigned long)(mi.free_bytes >> 10), blocks, mounts,
                 (unsigned long)confirmed, (unsigned long)retries,
                 (unsigned long)slow, (unsigned long)timeouts,
                 (unsigned long)irq_us, (unsigned long)irqsoff_samples(),
                 (unsigned long)panics);
    return n > 0 ? (usize)n : 0;
}

static usize gen_kmsg(char *buf, usize cap)
{
    return printk_ring_peek(buf, cap);
}

static usize gen_version(char *buf, usize cap)
{
    int n = snprintf(buf, cap, "Freax %s (%s) %s %s\n", FREAX_VERSION_STRING,
                     FREAX_VERSION_TAG, freax_build_date(), freax_build_commit());

    return n > 0 ? (usize)n : 0;
}

static usize gen_build(char *buf, usize cap)
{
    int n = snprintf(buf, cap, "version=%s\ntag=%s\ndate=%s\ntime=%s\ncommit=%s\n",
                     FREAX_VERSION_STRING, FREAX_VERSION_TAG, freax_build_date(),
                     freax_build_time(), freax_build_commit());

    return n > 0 ? (usize)n : 0;
}

static usize gen_cmdline(char *buf, usize cap)
{
    const char *cmdline = boot_cmdline();
    int n = snprintf(buf, cap, "%s\n", cmdline ? cmdline : "");

    return n > 0 ? (usize)n : 0;
}

static usize gen_cpuinfo(char *buf, usize cap)
{
    int n = snprintf(buf, cap, "vendor : %s\nmodel  : %s\ncores  : %u online / %u total\n",
                     arch_cpu_vendor(), arch_cpu_model(), percpu_cpu_count(),
                     arch_cpu_count());

    return n > 0 ? (usize)n : 0;
}

static usize gen_firmware(char *buf, usize cap)
{
    const char *name = "unknown";
    int n;

    if (boot_firmware() == FREAX_FIRMWARE_UEFI)
        name = "UEFI";
    else if (boot_firmware() == FREAX_FIRMWARE_BIOS)
        name = "BIOS";
    n = snprintf(buf, cap, "%s\n", name);
    return n > 0 ? (usize)n : 0;
}

static usize gen_pci(char *buf, usize cap)
{
    usize used = 0;
    u32 count = pci_device_count();

    for (u32 i = 0; i < count; i++) {
        const struct pci_dev *d = pci_device_get(i);
        int n;

        if (!d)
            continue;
        n = snprintf(buf + used, used < cap ? cap - used : 0,
                     "%02x:%02x.%u %04x:%04x class=%02x:%02x irq=%u\n",
                     d->bus, d->slot, d->func, d->vendor, d->device,
                     d->class_code, d->subclass, d->irq);
        if (n > 0 && used + (usize)n < cap)
            used += (usize)n;
    }
    return used;
}

static usize gen_display(char *buf, usize cap)
{
    struct fb_info *fb = console_fb();
    int n;

    if (fb)
        n = snprintf(buf, cap, "%ux%ux%u framebuffer\n", fb->width, fb->height,
                     fb->bpp);
    else
        n = snprintf(buf, cap, "80x25 text\n");
    return n > 0 ? (usize)n : 0;
}

static usize gen_gpu(char *buf, usize cap)
{
    return gpu_proc_dump(buf, cap);
}

static usize gen_rng(char *buf, usize cap)
{
    return virtio_rng_proc_dump(buf, cap);
}

static usize gen_vmmouse(char *buf, usize cap)
{
    return vmmouse_proc_dump(buf, cap);
}

static usize gen_sb16(char *buf, usize cap)
{
    return sb16_proc_dump(buf, cap);
}

static usize gen_serial(char *buf, usize cap)
{
    struct serial_stats st;
    int n;

    serial_get_stats(&st);
    n = snprintf(buf, cap,
                 "irq=%lu bytes=%lu ring_drop=%lu overrun=%lu frame=%lu parity=%lu\n"
                 "lsr=0x%x iir=0x%x fcr=0x%x ring_used=%u present=%u\n",
                 (unsigned long)st.irq, (unsigned long)st.bytes,
                 (unsigned long)st.ring_drop, (unsigned long)st.overrun,
                 (unsigned long)st.frame, (unsigned long)st.parity,
                 st.lsr, st.iir, st.fcr, st.ring_used, st.present);
    return n > 0 ? (usize)n : 0;
}

static usize gen_audit(char *buf, usize cap)
{
    u32 total = audit_count();
    u32 start = total > 16 ? total - 16 : 0;
    usize used = 0;

    for (u32 i = start; i < total; i++) {
        struct audit_entry e;
        int n;

        if (audit_read(i, &e) != 0)
            continue;
        n = snprintf(buf + used, cap - used, "[%u] pid=%u uid=%u %s\n", i,
                     e.pid, e.uid, e.text);
        if (n <= 0 || used + (usize)n >= cap)
            break;
        used += (usize)n;
    }
    return used;
}

static usize gen_modules(char *buf, usize cap)
{
    return module_list(buf, cap);
}

static usize gen_irqsoff(char *buf, usize cap)
{
    int n = snprintf(buf, cap, "max_us=%lu max_addr=0x%lx samples=%lu tracing=%u\n",
                     (unsigned long)(irqsoff_max_ns() / 1000ull),
                     (unsigned long)irqsoff_max_addr(),
                     (unsigned long)irqsoff_samples(),
                     (unsigned)irqsoff_active);

    return n > 0 ? (usize)n : 0;
}

static usize gen_partitions(char *buf, usize cap)
{
    struct blkdev *dev;
    usize used = 0;

    for (dev = blkdev_first(); dev; dev = blkdev_next(dev)) {
        int n = snprintf(buf + used, cap - used, "%s %lu %lu\n", dev->name,
                         (unsigned long)dev->sectors,
                         (unsigned long)(dev->sectors / 2));
        if (n <= 0 || used + (usize)n >= cap)
            break;
        used += (usize)n;
    }
    return used;
}

static usize gen_lease(char *buf, usize cap)
{
    struct net_dhcp_lease l;
    int n;

    if (!net_dhcp_have_lease())
        return 0;
    net_dhcp_get_lease(&l);
    n = snprintf(buf, cap, "%u.%u.%u.%u %u.%u.%u.%u %u.%u.%u.%u %u.%u.%u.%u %u\n",
                 (l.ip >> 24) & 0xff, (l.ip >> 16) & 0xff, (l.ip >> 8) & 0xff,
                 l.ip & 0xff, (l.mask >> 24) & 0xff, (l.mask >> 16) & 0xff,
                 (l.mask >> 8) & 0xff, l.mask & 0xff, (l.gateway >> 24) & 0xff,
                 (l.gateway >> 16) & 0xff, (l.gateway >> 8) & 0xff,
                 l.gateway & 0xff, (l.dns >> 24) & 0xff, (l.dns >> 16) & 0xff,
                 (l.dns >> 8) & 0xff, l.dns & 0xff, l.lease_secs);
    return n > 0 ? (usize)n : 0;
}

static usize gen_self_maps_inner(char *buf, usize cap, struct task *t);
static usize gen_maps_for(struct task *t, char *buf, usize cap)
{
    usize r;

    if (!t)
        return 0;
    mm_lock();
    r = gen_self_maps_inner(buf, cap, t);
    mm_unlock();
    return r;
}

static usize gen_self_maps(char *buf, usize cap)
{
    return gen_maps_for(sched_current(), buf, cap);
}

static usize gen_self_maps_inner(char *buf, usize cap, struct task *t)
{
    usize used = 0;
    int n;
    int stack_done = 0;

    if (!t || !t->mm || !buf || !cap)
        return 0;
    if (!(t->flags & TF_USER))
        return 0;
    /* The main stack VMA is fixed near USER_STACK_TOP. */
    {
        u64 st_start = USER_STACK_TOP - (256ull * PAGE_SIZE);
        u64 st_end = USER_STACK_TOP;

        const struct vm_area *vma;
        list_for_each_entry(vma, &t->mm->vmas, node) {
            if (vma->end == USER_STACK_TOP) {
                st_start = vma->start;
                st_end = vma->end;
                break;
            }
        }
        n = snprintf(buf, cap,
                     "%lx-%lx rw-p 00000000 00:00 0                          [stack]\n",
                     (unsigned long)st_start, (unsigned long)st_end);
        if (n > 0)
            used += (usize)n;
        stack_done = 1;
    }
    (void)stack_done;
    {
    const struct vm_area *vma;
    list_for_each_entry(vma, &t->mm->vmas, node) {
        char perms[5];
        const char *name;
        usize skip = 0;

        if (vma->end == USER_STACK_TOP)
            continue;
        perms[0] = (vma->flags & VM_READ) ? 'r' : '-';
        perms[1] = (vma->flags & VM_WRITE) ? 'w' : '-';
        perms[2] = (vma->flags & VM_EXEC) ? 'x' : '-';
        perms[3] = (vma->flags & VM_SHARED) ? 's' : 'p';
        perms[4] = 0;
        name = (vma->flags & VM_FILE) && vma->file[0] ? vma->file : "[anon]";
        n = snprintf(buf + used, cap - used,
                     "%lx-%lx %s %lx 00:00 0                          %s\n",
                     (unsigned long)vma->start, (unsigned long)vma->end,
                     perms, (unsigned long)vma->file_offset, name);
        if (n <= 0 || (usize)n >= cap - used)
            break;
        used += (usize)n;
        (void)skip;
    }
    }
    return used;
}

static usize proc_generate(const char *name, char *buf, usize cap)
{
    if (!strcmp(name, "uptime"))
        return gen_uptime(buf, cap);
    if (!strcmp(name, "meminfo"))
        return gen_meminfo(buf, cap);
    if (!strcmp(name, "stat"))
        return gen_stat(buf, cap);
    if (!strcmp(name, "mountinfo"))
        return gen_mountinfo(buf, cap, 0);
    if (!strcmp(name, "mounts"))
        return gen_mountinfo(buf, cap, 1);
    if (!strcmp(name, "tasks"))
        return gen_tasks(buf, cap);
    if (!strcmp(name, "version"))
        return gen_version(buf, cap);
    if (!strcmp(name, "kmsg"))
        return gen_kmsg(buf, cap);
    if (!strcmp(name, "audit"))
        return gen_audit(buf, cap);
    if (!strcmp(name, "irqsoff"))
        return gen_irqsoff(buf, cap);
    if (!strcmp(name, "modules"))
        return gen_modules(buf, cap);
    if (!strcmp(name, "build"))
        return gen_build(buf, cap);
    if (!strcmp(name, "cmdline"))
        return gen_cmdline(buf, cap);
    if (!strcmp(name, "cpuinfo"))
        return gen_cpuinfo(buf, cap);
    if (!strcmp(name, "firmware"))
        return gen_firmware(buf, cap);
    if (!strcmp(name, "display"))
        return gen_display(buf, cap);
    if (!strcmp(name, "gpu"))
        return gen_gpu(buf, cap);
    if (!strcmp(name, "rng"))
        return gen_rng(buf, cap);
    if (!strcmp(name, "vmmouse"))
        return gen_vmmouse(buf, cap);
    if (!strcmp(name, "sb16"))
        return gen_sb16(buf, cap);
    if (!strcmp(name, "battery"))
        return acpi_battery_proc_dump(buf, cap);
    if (!strcmp(name, "pci"))
        return gen_pci(buf, cap);
    if (!strcmp(name, "serial"))
        return gen_serial(buf, cap);
    if (!strcmp(name, "partitions"))
        return gen_partitions(buf, cap);
    if (!strcmp(name, "lease"))
        return gen_lease(buf, cap);
    if (!strcmp(name, "bluetooth"))
        return bt_proc_dump(buf, cap);
    if (!strcmp(name, "wifi"))
        return wifi_proc_dump(buf, cap);
    if (!strcmp(name, "tlb"))
        return gen_tlb(buf, cap);
    if (!strcmp(name, "health"))
        return gen_health(buf, cap);
    return 0;
}

static int proc_lookup(const struct vfs_node *dir, const char *name,
                       struct vfs_node *out)
{
    if ((!dir->path[0] || !strcmp(dir->path, "/proc")) &&
        (!strcmp(name, "self") || !strcmp(name, "thread-self"))) {
        out->type = VFS_DIR;
        out->mode = 0555;
        out->ino = 60;
        out->size = 0;
        snprintf(out->path, sizeof(out->path), "/proc/%s", name);
        return 0;
    }
    if (!dir->path[0] || !strcmp(dir->path, "/proc")) {
        pid_t pid;

        if (proc_parse_pid(name, &pid)) {
            struct task *t = proc_task_lookup(pid);

            if (!t)
                return -ENOENT;
            sched_put_task(t);
            out->type = VFS_DIR;
            out->mode = 0555;
            out->ino = 65;
            out->size = 0;
            snprintf(out->path, sizeof(out->path), "/proc/%s", name);
            return 0;
        }
    }
    if (!strcmp(dir->path, "/proc/self") ||
        !strcmp(dir->path, "/proc/thread-self")) {
        if (!strcmp(name, "task")) {
            out->type = VFS_DIR;
            out->mode = 0555;
            out->ino = 70;
            out->size = 0;
            snprintf(out->path, sizeof(out->path), "%s/task", dir->path);
            return 0;
        }
        if (!strcmp(name, "fd")) {
            out->type = VFS_DIR;
            out->mode = 0555;
            out->ino = 71;
            out->size = 0;
            snprintf(out->path, sizeof(out->path), "%s/fd", dir->path);
            return 0;
        }
        static const char *const self_files[] = {
            "maps", "stat", "status", "cmdline", "auxv", "mountinfo",
            "mounts", "cwd", "exe", "comm", "oom_score_adj", "environ"
        };
        for (u32 i = 0; i < sizeof(self_files) / sizeof(self_files[0]); i++) {
            if (strcmp(name, self_files[i]))
                continue;
            out->type = VFS_FILE;
            out->mode = 0444;
            out->ino = 61 + i;
            out->size = 0;
            snprintf(out->path, sizeof(out->path), "%s/%s", dir->path, name);
            return 0;
        }
        return -ENOENT;
    }
    if (!strcmp(dir->path, "/proc/self/fd") ||
        !strcmp(dir->path, "/proc/thread-self/fd")) {
        int fdnum;

        if (proc_parse_fd(name, &fdnum) && fs_fd_is_open(fdnum)) {
            out->type = VFS_FILE;
            out->mode = 0444;
            out->ino = 90 + (u64)fdnum;
            out->size = 0;
            snprintf(out->path, sizeof(out->path), "%s/%s", dir->path, name);
            return 0;
        }
        return -ENOENT;
    }
    if (!strcmp(dir->path, "/proc/sys") || !strcmp(dir->path, "/proc/sys/fs") ||
        (!strcmp(dir->path, "/proc") && !strcmp(name, "sys"))) {
        const char *np = NULL;

        if (!strcmp(dir->path, "/proc") && !strcmp(name, "sys"))
            np = "/proc/sys";
        else if (!strcmp(dir->path, "/proc/sys") && !strcmp(name, "fs"))
            np = "/proc/sys/fs";
        else if (!strcmp(dir->path, "/proc/sys/fs") && !strcmp(name, "inotify"))
            np = "/proc/sys/fs/inotify";
        if (np) {
            out->type = VFS_DIR;
            out->mode = 0555;
            out->ino = 75;
            out->size = 0;
            strlcpy(out->path, np, sizeof(out->path));
            return 0;
        }
    }
    if (!strcmp(dir->path, "/proc/sys/fs/inotify") &&
        !strcmp(name, "max_user_watches")) {
        out->type = VFS_FILE;
        out->mode = 0444;
        out->ino = 76;
        out->size = 0;
        strlcpy(out->path, "/proc/sys/fs/inotify/max_user_watches",
                sizeof(out->path));
        return 0;
    }
    if (proc_is_task_dir(dir->path)) {
        pid_t tid;

        if (!proc_parse_pid(name, &tid) ||
            !sched_current() ||
            !sched_is_thread(sched_current()->tgid, tid))
            return -ENOENT;
        out->type = VFS_DIR;
        out->mode = 0555;
        out->ino = 72;
        out->size = 0;
        snprintf(out->path, sizeof(out->path), "%s/%s", dir->path, name);
        return 0;
    }
    {
        pid_t tid;
        static const char *const tfiles[] = {
            "stat", "status", "comm", "maps", "cmdline", "auxv"
        };

        if (proc_thread_dir_tid(dir->path, &tid)) {
            for (u32 i = 0; i < sizeof(tfiles) / sizeof(tfiles[0]); i++) {
                if (strcmp(name, tfiles[i]))
                    continue;
                out->type = VFS_FILE;
                out->mode = 0444;
                out->ino = 80 + i;
                out->size = 0;
                snprintf(out->path, sizeof(out->path), "%s/%s", dir->path,
                         name);
                return 0;
            }
            return -ENOENT;
        }
    }
    {
        pid_t pp;
        const char *rest;

        if (proc_parse_pid_path(dir->path, &pp, &rest)) {
            struct task *t = proc_task_lookup(pp);
            static const char *const pfiles[] = {
                "stat", "status", "comm", "cmdline", "maps", "oom_score_adj",
                "environ", "auxv", "exe", "cwd"
            };
            static const char *const tfiles[] = {
                "stat", "status", "comm", "maps", "cmdline", "auxv"
            };

            if (!t)
                return -ENOENT;
            sched_put_task(t);
            if (!rest[0]) {
                if (!strcmp(name, "task") || !strcmp(name, "fd")) {
                    out->type = VFS_DIR;
                    out->mode = 0555;
                    out->ino = 73;
                    out->size = 0;
                    snprintf(out->path, sizeof(out->path), "%s/%s", dir->path,
                             name);
                    return 0;
                }
                for (u32 i = 0; i < sizeof(pfiles) / sizeof(pfiles[0]); i++) {
                    if (strcmp(name, pfiles[i]))
                        continue;
                    out->type = VFS_FILE;
                    out->mode = 0444;
                    out->ino = 92 + i;
                    out->size = 0;
                    snprintf(out->path, sizeof(out->path), "%s/%s", dir->path,
                             name);
                    return 0;
                }
                return -ENOENT;
            }
            if (!strcmp(rest, "/task")) {
                pid_t tid;

                if (!proc_parse_pid(name, &tid) || !sched_is_thread(pp, tid))
                    return -ENOENT;
                out->type = VFS_DIR;
                out->mode = 0555;
                out->ino = 72;
                out->size = 0;
                snprintf(out->path, sizeof(out->path), "%s/%s", dir->path,
                         name);
                return 0;
            }
            if (!strcmp(rest, "/fd")) {
                int fdnum;

                if (proc_parse_fd(name, &fdnum) && fs_fd_is_open(fdnum)) {
                    out->type = VFS_FILE;
                    out->mode = 0444;
                    out->ino = 90 + (u64)fdnum;
                    snprintf(out->path, sizeof(out->path), "%s/%s", dir->path,
                             name);
                    return 0;
                }
                return -ENOENT;
            }
            {
                pid_t tid;
                const char *file;

                if (proc_pid_task_dir(dir->path, &pp, &tid, &file)) {
                    if (file && file[0])
                        return -ENOENT;
                    if (!strcmp(dir->path, ""))
                        return -ENOENT;
                    /* dir path is /proc/pp/task/tid; match file names */
                    for (u32 i = 0; i < sizeof(tfiles) / sizeof(tfiles[0]); i++) {
                        if (strcmp(name, tfiles[i]))
                            continue;
                        out->type = VFS_FILE;
                        out->mode = 0444;
                        out->ino = 80 + i;
                        out->size = 0;
                        snprintf(out->path, sizeof(out->path), "%s/%s",
                                 dir->path, name);
                        return 0;
                    }
                    return -ENOENT;
                }
            }
        }
    }
    if ((!dir->path[0] || !strcmp(dir->path, "/proc")) && !strcmp(name, "net")) {
        out->type = VFS_DIR;
        out->mode = 0555;
        out->ino = 100;
        out->size = 0;
        snprintf(out->path, sizeof(out->path), "/proc/net");
        return 0;
    }
    if (!strcmp(dir->path, "/proc/net")) {
        if (strcmp(name, "lease") && strcmp(name, "dhcp") &&
            strcmp(name, "wifi"))
            return -ENOENT;
        out->type = VFS_FILE;
        out->mode = !strcmp(name, "dhcp") ? 0222 :
                    !strcmp(name, "wifi") ? 0666 : 0444;
        out->ino = !strcmp(name, "dhcp") ? 102 :
                   !strcmp(name, "wifi") ? 103 : 101;
        out->size = 0;
        snprintf(out->path, sizeof(out->path), "/proc/net/%s", name);
        return 0;
    }
    for (u32 i = 0; i < sizeof(proc_names) / sizeof(proc_names[0]); i++) {
        if (strcmp(name, proc_names[i]))
            continue;
        out->type = VFS_FILE;
        out->mode = 0444;
        out->ino = i + 2;
        out->size = 0;
        snprintf(out->path, sizeof(out->path), "/proc/%s", name);
        return 0;
    }
    return -ENOENT;
}

static int proc_readdir(const struct vfs_node *dir, u32 index, char *name,
                        u32 *type, struct vfs_node *out)
{
    static const char *const net_names[] = { "lease", "dhcp", "wifi" };
    (void)out;
    if (!strcmp(dir->path, "/proc/self/fd") ||
        !strcmp(dir->path, "/proc/thread-self/fd")) {
        int seen = 0;

        if (index == 0) {
            strlcpy(name, ".", FS_NAME_MAX);
            if (type) *type = FS_TYPE_DIR;
            return 0;
        }
        if (index == 1) {
            strlcpy(name, "..", FS_NAME_MAX);
            if (type) *type = FS_TYPE_DIR;
            return 0;
        }
        for (int fd = 0; fd < FS_MAX_FDS; fd++) {
            if (!fs_fd_is_open(fd))
                continue;
            if ((u32)seen == index - 2) {
                snprintf(name, FS_NAME_MAX, "%d", fd);
                if (type) *type = FS_TYPE_FILE;
                return 0;
            }
            seen++;
        }
        return -1;
    }
    {
        pid_t pp;
        const char *rest;

        if (proc_parse_pid_path(dir->path, &pp, &rest)) {
            struct task *t = proc_task_lookup(pp);
            static const char *const pnames[] = {
                ".", "..", "stat", "status", "comm", "cmdline",
                "maps", "oom_score_adj", "task", "fd"
            };
            static const char *const tnames[] = {
                "stat", "status", "comm", "maps", "cmdline", "auxv"
            };

            if (!t)
                return -1;
            if (!rest[0]) {
                if (index >= sizeof(pnames) / sizeof(pnames[0])) {
                    sched_put_task(t);
                    return -1;
                }
                strlcpy(name, pnames[index], FS_NAME_MAX);
                if (type)
                    *type = (!strcmp(pnames[index], "task") ||
                             !strcmp(pnames[index], "fd")) ?
                            FS_TYPE_DIR : FS_TYPE_FILE;
                sched_put_task(t);
                return 0;
            }
            if (!strcmp(rest, "/task")) {
                pid_t ids[128];
                int tn = sched_thread_ids(pp, ids, 128);

                if (index == 0) {
                    strlcpy(name, ".", FS_NAME_MAX);
                    if (type) *type = FS_TYPE_DIR;
                    return 0;
                }
                if (index == 1) {
                    strlcpy(name, "..", FS_NAME_MAX);
                    if (type) *type = FS_TYPE_DIR;
                    return 0;
                }
                if ((int)(index - 2) >= tn)
                    return -1;
                snprintf(name, FS_NAME_MAX, "%d", ids[index - 2]);
                if (type) *type = FS_TYPE_DIR;
                return 0;
            }
            if (!strcmp(rest, "/fd")) {
                if (index == 0) {
                    strlcpy(name, ".", FS_NAME_MAX);
                    if (type) *type = FS_TYPE_DIR;
                    return 0;
                }
                if (index == 1) {
                    strlcpy(name, "..", FS_NAME_MAX);
                    if (type) *type = FS_TYPE_DIR;
                    return 0;
                }
                int seen = 0;

                for (int fd = 0; fd < FS_MAX_FDS; fd++) {
                    if (!fs_fd_is_open(fd))
                        continue;
                    if ((u32)seen == index - 2) {
                        snprintf(name, FS_NAME_MAX, "%d", fd);
                        if (type) *type = FS_TYPE_FILE;
                        return 0;
                    }
                    seen++;
                }
                return -1;
            }
            {
                pid_t tid;
                const char *file;

                if (proc_pid_task_dir(dir->path, &pp, &tid, &file) &&
                    (!file || !file[0])) {
                    if (index >= sizeof(tnames) / sizeof(tnames[0]))
                        return -1;
                    strlcpy(name, tnames[index], FS_NAME_MAX);
                    if (type) *type = FS_TYPE_FILE;
                    return 0;
                }
            }
            sched_put_task(t);
            return -1;
        }
    }
    if (proc_is_task_dir(dir->path)) {
        struct task *t = sched_current();
        pid_t ids[128];
        int n = t ? sched_thread_ids(t->tgid, ids, 128) : 0;

        if (index == 0) {
            strlcpy(name, ".", FS_NAME_MAX);
            if (type) *type = FS_TYPE_DIR;
            return 0;
        }
        if (index == 1) {
            strlcpy(name, "..", FS_NAME_MAX);
            if (type) *type = FS_TYPE_DIR;
            return 0;
        }
        if (n < 0 || (usize)(index - 2) >= (usize)n)
            return -1;
        snprintf(name, FS_NAME_MAX, "%d", ids[index - 2]);
        if (type) *type = FS_TYPE_DIR;
        return 0;
    }
    {
        pid_t tid;

        if (proc_thread_dir_tid(dir->path, &tid)) {
            static const char *const tnames[] = {
                "stat", "status", "comm", "maps", "cmdline", "auxv"
            };

            if (index >= sizeof(tnames) / sizeof(tnames[0]))
                return -1;
            strlcpy(name, tnames[index], FS_NAME_MAX);
            if (type) *type = FS_TYPE_FILE;
            return 0;
        }
    }
    if (!strcmp(dir->path, "/proc/self") ||
        !strcmp(dir->path, "/proc/thread-self")) {
        static const char *const self_names[] = {
            "maps", "stat", "status", "cmdline", "auxv", "mountinfo",
            "mounts", "cwd", "exe", "comm", "oom_score_adj", "environ"
        };
        if (index >= sizeof(self_names) / sizeof(self_names[0]))
            return -1;
        strlcpy(name, self_names[index], FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_FILE;
        return 0;
    }
    if (!strcmp(dir->path, "/proc/net")) {
        if (index >= sizeof(net_names) / sizeof(net_names[0]))
            return -1;
        strlcpy(name, net_names[index], FS_NAME_MAX);
        if (type)
            *type = FS_TYPE_FILE;
        return 0;
    }
    if (index >= sizeof(proc_names) / sizeof(proc_names[0]))
        return -1;
    strlcpy(name, proc_names[index], FS_NAME_MAX);
    if (type)
        *type = FS_TYPE_FILE;
    return 0;
}

static int proc_read(const struct vfs_node *node, void *buf, usize len,
                     usize pos)
{
    char text[PROC_TEXT_MAX];
    usize n;
    const char *name;

    if (!buf)
        return -EINVAL;
    {
        pid_t pp;
        const char *rest;

        if (proc_parse_pid_path(node->path, &pp, &rest)) {
            pid_t tid = pp;
            char file[32];
            const char *fp;
            struct task *t;
            int rn;

            if (strncmp(rest, "/task/", 6) == 0) {
                if (!proc_pid_task_file(node->path, &pp, &tid, file,
                                        sizeof(file)))
                    return -ENOENT;
                fp = file;
            } else if (rest[0] == '/') {
                fp = rest + 1;
            } else {
                return -ENOENT;
            }
            if (!fp || !fp[0])
                return -ENOENT;
            t = sched_find_task(tid);
            if (!t)
                return 0;
            if (tid != pp && t->tgid != pp) {
                sched_put_task(t);
                return -ENOENT;
            }
            rn = proc_gen_task_file(t, fp, text, sizeof(text));
            sched_put_task(t);
            if (rn < 0)
                return rn;
            n = (usize)rn;
            if (pos >= n)
                return 0;
            if (pos + len > n)
                len = n - pos;
            memcpy(buf, text + pos, len);
            return (int)len;
        }
    }
    {
        pid_t tid;
        char file[24];

        if (proc_thread_file(node->path, &tid, file, sizeof(file))) {
            int rn = gen_thread_file(tid, file, text, sizeof(text));

            if (rn < 0)
                return rn;
            n = (usize)rn;
            if (pos >= n)
                return 0;
            if (pos + len > n)
                len = n - pos;
            memcpy(buf, text + pos, len);
            return (int)len;
        }
    }
    if (!strcmp(node->path, "/proc/sys/fs/inotify/max_user_watches")) {
        n = (usize)snprintf(text, sizeof(text), "65536\n");
        if (pos >= n)
            return 0;
        if (pos + len > n)
            len = n - pos;
        memcpy(buf, text + pos, len);
        return (int)len;
    }
    if (!strncmp(node->path, "/proc/self/", 11) ||
        !strncmp(node->path, "/proc/thread-self/", 18)) {
        const char *fname = strrchr(node->path, '/');
        struct task *t = sched_current();
        int rn = 0;

        fname = fname ? fname + 1 : node->path;
        if (t && (!strcmp(fname, "stat") || !strcmp(fname, "status") ||
                  !strcmp(fname, "comm") || !strcmp(fname, "oom_score_adj") ||
                  !strcmp(fname, "cmdline")))
            rn = proc_gen_task_file(t, fname, text, sizeof(text));
        if (rn > 0) {
            n = (usize)rn;
            if (pos >= n)
                return 0;
            if (pos + len > n)
                len = n - pos;
            memcpy(buf, text + pos, len);
            return (int)len;
        }
        if (!strcmp(fname, "maps")) {
            n = gen_self_maps(text, sizeof(text));
            if (pos >= n)
                return 0;
            if (pos + len > n)
                len = n - pos;
            memcpy(buf, text + pos, len);
            return (int)len;
        }
    }
    if (!strcmp(node->path, "/proc/self/maps") ||
        !strcmp(node->path, "/proc/thread-self/maps")) {
        n = gen_self_maps(text, sizeof(text));
        if (pos >= n)
            return 0;
        if (pos + len > n)
            len = n - pos;
        memcpy(buf, text + pos, len);
        return (int)len;
    }
    if (!strcmp(node->path, "/proc/self/mountinfo") ||
        !strcmp(node->path, "/proc/thread-self/mountinfo"))
        n = gen_mountinfo(text, sizeof(text), 0);
    else if (!strcmp(node->path, "/proc/self/mounts") ||
             !strcmp(node->path, "/proc/thread-self/mounts"))
        n = gen_mountinfo(text, sizeof(text), 1);
    else {
        name = strrchr(node->path, '/');
        if (!name)
            return -ENOENT;
        name++;
        if (!strcmp(name, "tasks")) {
            static char big[32768];
            int bn = sched_task_lines(big, sizeof(big));

            if (bn < 0)
                return bn;
            if (pos >= (usize)bn)
                return 0;
            if (pos + len > (usize)bn)
                len = (usize)bn - pos;
            memcpy(buf, big + pos, len);
            return (int)len;
        }
        n = proc_generate(name, text, sizeof(text));
    }
    if (pos >= n)
        return 0;
    if (pos + len > n)
        len = n - pos;
    memcpy(buf, text + pos, len);
    return (int)len;
}

static int proc_write(const struct vfs_node *node, const void *buf, usize len,
                      usize pos)
{
    const char *name;
    const char *p = buf;
    u64 flags;
    int ret;

    if (pos != 0)
        return -EINVAL;
    name = strrchr(node->path, '/');
    name = name ? name + 1 : node->path;
    if (!strcmp(name, "oom_score_adj") || !strcmp(name, "oom_adj"))
        return (int)len;
    if (!strcmp(name, "bluetooth")) {
        if (!buf || !len)
            return -EINVAL;
        bt_request_scan();
        return (int)len;
    }
    if (!strcmp(name, "wifi")) {
        int rc = wifi_proc_command(buf, len);

        return rc < 0 ? rc : (int)len;
    }
    if (strcmp(name, "dhcp"))
        return -EROFS;
    if (!buf || !len)
        return -EINVAL;
    while (len && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) {
        p++;
        len--;
    }
    if (!len || *p != '1')
        return -EINVAL;
    for (;;) {
        flags = spin_lock_irqsave(&dhcp_write_lock);
        if (!dhcp_write_busy) {
            dhcp_write_busy = true;
            spin_unlock_irqrestore(&dhcp_write_lock, flags);
            break;
        }
        spin_unlock_irqrestore(&dhcp_write_lock, flags);
        sched_sleep_ms(10);
    }
    {
        struct net_dhcp_lease lease;

        ret = net_dhcp_run(&lease, 6000);
    }
    flags = spin_lock_irqsave(&dhcp_write_lock);
    dhcp_write_busy = false;
    spin_unlock_irqrestore(&dhcp_write_lock, flags);
    return ret == 0 ? (int)len : ret;
}

static int proc_create(const struct vfs_node *dir, const char *name, u32 mode,
                       struct vfs_node *out)
{
    (void)dir;
    (void)name;
    (void)mode;
    (void)out;
    return -EROFS;
}


static const struct vfs_ops proc_ops = {
    .lookup = proc_lookup,
    .readdir = proc_readdir,
    .read = proc_read,
    .write = proc_write,
    .create = proc_create,
    .name = "proc",
};

void proc_init(void)
{
    if (vfs_mount_add("/proc", &proc_ops, &proc_root) == 0)
        pr_info("procfs: mounted /proc\n");
}
