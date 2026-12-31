#include <uapi/freax/syscall.h>

static volatile long fork_tlb_probe = 7;

static long sc3(long nr, long a1, long a2, long a3)
{
    long ret;

    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(nr), "D"(a1), "S"(a2), "d"(a3)
                     : "rcx", "r11", "memory");
    return ret;
}

static int slen(const char *s)
{
    int n = 0;

    while (s[n])
        n++;
    return n;
}

static void puts_(const char *s)
{
    sc3(FREAX_SYS_WRITE, 1, (long)s, slen(s));
}

static void puti(long v)
{
    char buf[24];
    int i = 23;

    buf[23] = 0;
    if (v < 0) {
        puts_("-");
        v = -v;
    }
    if (v == 0)
        buf[--i] = '0';
    while (v > 0) {
        buf[--i] = (char)('0' + (v % 10));
        v /= 10;
    }
    puts_(&buf[i]);
}

static long fork_(void)
{
    long ret;

    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"((long)FREAX_SYS_FORK)
                     : "rcx", "r11", "memory");
    return ret;
}

static long wait_(long pid, int *status)
{
    return sc3(FREAX_SYS_WAIT4, pid, (long)status, 0);
}

static void printf_bad(int v)
{
    puts_("[init] bad=");
    puti(v);
    puts_("\n");
}

static void load_hostname(void)
{
    char buf[65];
    long fd = sc3(FX_open, (long)"/home/root/.config/hostname", 0, 0);
    long n;

    if (fd < 0)
        return;
    n = sc3(FX_read, fd, (long)buf, sizeof(buf) - 1);
    sc3(FX_close, fd, 0, 0);
    if (n <= 0)
        return;
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' ||
                    buf[n - 1] == ' '))
        n--;
    if (n == 0)
        return;
    buf[n] = 0;
    sc3(FX_sethostname, (long)buf, n, 0);
}

static int text_has(const char *hay, const char *needle)
{
    int hl = slen(hay);
    int nl = slen(needle);

    for (int i = 0; i + nl <= hl; i++) {
        int j = 0;

        while (j < nl && hay[i + j] == needle[j])
            j++;
        if (j == nl)
            return 1;
    }
    return 0;
}

static int cmdline_has(const char *needle)
{
    static char buf[512];
    int fd;
    int n;

    fd = sc3(FX_open, (long)"/proc/cmdline", 0, 0);
    if (fd < 0)
        return 0;
    n = sc3(FX_read, fd, (long)buf, sizeof(buf) - 1);
    sc3(FX_close, fd, 0, 0);
    if (n <= 0)
        return 0;
    buf[n] = 0;
    return text_has(buf, needle);
}

static void exit_(int code) __attribute__((noreturn));

static void exit_(int code)
{
    sc3(FREAX_SYS_EXIT, code, 0, 0);
    __builtin_unreachable();
}

void user_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    int spin = 1;
    int status = 0;
    long pid;

    puts_("[user] hello from user mode\n");
    {
        int pfd[2];
        char signal = 'x';
        long initial = fork_tlb_probe;
        int bad = 0;

        if (sc3(FX_pipe, (long)pfd, 0, 0) != 0)
            bad = 1;
        else {
            pid = fork_();
            if (pid == 0) {
                char received;

                if (sc3(FX_read, pfd[0], (long)&received, 1) != 1 ||
                    fork_tlb_probe != initial)
                    exit_(1);
                exit_(0);
            }
            if (pid < 0) {
                bad = 1;
            } else {
                long write_result;
                long wait_result;

                fork_tlb_probe = initial + 1;
                write_result = sc3(FX_write, pfd[1], (long)&signal, 1);
                if (write_result != 1)
                    sc3(FX_close, pfd[1], 0, 0);
                wait_result = wait_(pid, &status);
                if (write_result != 1 || wait_result != pid || status != 0)
                    bad = 1;
            }
            sc3(FX_close, pfd[0], 0, 0);
            sc3(FX_close, pfd[1], 0, 0);
        }
        puts_(bad ? "[init] fork-tlb-cow=FAIL\n" : "[init] fork-tlb-cow=PASS\n");
        if (bad)
            exit_(1);
    }
    puts_("[init] cow-check begin\n");
    pid = fork_();
    if (pid == 0) {
        spin = 22;
        puts_("[init] child spin=");
        puti(spin);
        puts_("\n");
        exit_(0);
    }
    if (pid < 0) {
        puts_("[init] fork failed\n");
        exit_(1);
    }
    if (wait_(pid, &status) == pid)
        puts_("[init] child reaped\n");
    spin = 11;
    puts_("[init] parent spin=");
    puti(spin);
    puts_(spin == 11 ? " cow-ok\n" : " cow-broken\n");

    puts_("[init] exec-check begin\n");
    pid = fork_();
    if (pid == 0) {
        long r = sc3(FREAX_SYS_EXECVE, (long)"/bin/hello", 0, 0);

        puts_("[init] exec failed\n");
        exit_((int)r);
    }
    if (wait_(pid, &status) == pid) {
        puts_("[init] exec child status=");
        puti(status);
        puts_(status == 42 ? " exec-ok\n" : " exec-bad\n");
    }

    puts_("[init] segv-check begin\n");
    pid = fork_();
    if (pid == 0) {
        long addr = 8;
        volatile long *bad = (volatile long *)addr;

        __asm__ volatile("movq $1, (%0)" : : "r"(bad) : "memory");
        puts_("[init] segv missed\n");
        exit_(0);
    }
    if (wait_(pid, &status) == pid) {
        puts_("[init] segv child status=");
        puti(status);
        puts_(status == 139 ? " segv-ok\n" : " segv-bad\n");
    }
    puts_("[init] api-check begin\n");
    {
        struct freax_sysinfo si;
        struct freax_timespec ts;
        unsigned char rnd[8];
        long bad = 0;

        if (sc3(FX_sysinfo, (long)&si, 0, 0) != 0)
            bad |= 1;
        if (si.abi_major != FREAX_ABI_MAJOR || si.name[0] != 'F')
            bad |= 2;
        if (sc3(FX_clock, FREAX_CLOCK_MONOTONIC, (long)&ts, 0) != 0 || ts.sec < 0)
            bad |= 4;
        if (sc3(FX_random, (long)rnd, 8, 0) != 8)
            bad |= 8;
        if (sc3(FX_set_tls, 0x700000000000ull, 0, 0) != 0)
            bad |= 16;
        puts_(bad == 0 ? "[init] api-ok\n" : "[init] api-bad\n");
        if (bad)
            exit_(bad);
    }

    puts_("[init] file-api begin\n");
    {
        const char *path = "/tmp/api.txt";
        const char *payload = "payload";
        char rb[16];
        struct freax_stat st;
        long fd;
        int bad = 0;

        fd = sc3(FX_open, (long)path, 0x241, 0644);
        if (fd < 0)
            bad |= 1;
        if (fd >= 0) {
            if (sc3(FX_write, fd, (long)payload, 7) != 7)
                bad |= 2;
            sc3(FX_close, fd, 0, 0);
        }
        if (sc3(FX_stat, (long)path, (long)&st, 0) != 0 || st.size != 7)
            bad |= 4;
        fd = sc3(FX_open, (long)path, 0, 0);
        if (fd < 0) {
            bad |= 8;
        } else {
            for (int i = 0; i < 16; i++)
                rb[i] = 0;
            if (sc3(FX_read, fd, (long)rb, 7) != 7)
                bad |= 16;
            for (int i = 0; i < 7; i++)
                if (rb[i] != payload[i])
                    bad |= 32;
            sc3(FX_close, fd, 0, 0);
        }
        puts_(bad == 0 ? "[init] file-api-ok\n" : "[init] file-api-bad\n");
        if (bad)
            exit_(bad);
    }

    puts_("[init] open-create-semantics begin\n");
    {
        const char *path = "/home/root/open-create-test";
        const char *initial = "abcdef";
        char rb[8];
        struct freax_stat st;
        long fd;
        int bad = 0;

        /* ISO and rescue media have no persistent home partition. */
        if (sc3(FX_stat, (long)"/home/root", (long)&st, 0) != 0) {
            puts_("[init] open-create-semantics-skip no-home\n");
        } else {
        fd = sc3(FX_open, (long)path, 0x241, 0644);
        if (fd < 0) {
            bad |= 1;
        } else {
            if (sc3(FX_write, fd, (long)initial, 6) != 6)
                bad |= 2;
            sc3(FX_close, fd, 0, 0);
        }
        /* O_CREAT without O_TRUNC must preserve the existing tail. */
        fd = sc3(FX_open, (long)path, 0x41, 0644);
        if (fd < 0) {
            bad |= 4;
        } else {
            if (sc3(FX_write, fd, (long)"x", 1) != 1)
                bad |= 8;
            sc3(FX_close, fd, 0, 0);
        }
        for (int pass = 0; pass < 2; pass++) {
            for (int i = 0; i < 8; i++)
                rb[i] = 0;
            fd = sc3(FX_open, (long)path, pass ? 0x40 : 0, 0644);
            if (fd < 0) {
                bad |= 16;
            } else {
                if (sc3(FX_read, fd, (long)rb, 6) != 6)
                    bad |= 32;
                for (int i = 0; i < 6; i++)
                    if (rb[i] != "xbcdef"[i])
                        bad |= 64;
                if (pass && sc3(FX_ftruncate, fd, 0, 0) == 0)
                    bad |= 1024;
                sc3(FX_close, fd, 0, 0);
            }
        }
        /* O_CREAT|O_EXCL must reject an existing path. */
        fd = sc3(FX_open, (long)path, 0x0c1, 0644);
        if (fd >= 0) {
            bad |= 128;
            sc3(FX_close, fd, 0, 0);
        }
        fd = sc3(FX_open, (long)path, 0x241, 0644);
        if (fd < 0) {
            bad |= 256;
        } else {
            sc3(FX_close, fd, 0, 0);
        }
        if (sc3(FX_stat, (long)path, (long)&st, 0) != 0 || st.size != 0)
            bad |= 512;
        puts_(bad == 0 ? "[init] open-create-semantics-ok\n" :
              "[init] open-create-semantics-bad\n");
        if (bad) {
            puts_("[init] open-create-semantics code=");
            puti(bad);
            puts_("\n");
            exit_(bad);
        }
        }
    }

    puts_("[init] mmap-api begin\n");
    {
        struct freax_map_args args;
        volatile char *p;
        long base;
        int bad = 0;

        args.addr = 0;
        args.length = 8192;
        args.prot = FREAX_PROT_READ | FREAX_PROT_WRITE;
        args.flags = FREAX_MAP_PRIVATE | FREAX_MAP_ANONYMOUS;
        base = sc3(FX_map, (long)&args, 0, 0);
        if (base <= 0) {
            bad = 1;
        } else {
            p = (volatile char *)base;
            for (int i = 0; i < 8192; i += 64)
                p[i] = (char)i;
            for (int i = 0; i < 8192; i += 64)
                if (p[i] != (char)i)
                    bad |= 2;
            if (sc3(FX_protect, base, 8192, FREAX_PROT_READ) != 0)
                bad |= 4;
            if (sc3(FX_unmap, base, 8192, 0) != 0)
                bad |= 8;
        }
        puts_(bad == 0 ? "[init] mmap-ok\n" : "[init] mmap-bad\n");
        if (bad)
            exit_(bad);
    }

    puts_("[init] ext2-read begin\n");
    {
        const char *want = "hello from ext2\n";
        char eb[32];
        struct freax_stat est;
        long fd2;
        int bad2 = 0;

        fd2 = sc3(FX_open, (long)"/mnt/hello.txt", 0, 0);
        if (fd2 < 0) {
            bad2 = 1;
        } else {
            long n;

            for (int i = 0; i < 32; i++)
                eb[i] = 0;
            n = sc3(FX_read, fd2, (long)eb, 15);
            if (n != 15)
                bad2 |= 2;
            for (int i = 0; i < 15; i++)
                if (eb[i] != want[i])
                    bad2 |= 4;
            sc3(FX_close, fd2, 0, 0);
        }
        if (sc3(FX_stat, (long)"/mnt/hello.txt", (long)&est, 0) != 0 ||
            est.size != 16)
            bad2 |= 8;
        puts_(bad2 == 0 ? "[init] ext2-read-ok\n" : "[init] ext2-read-bad\n");
        if (bad2)
            printf_bad(bad2);
    }

    puts_("[init] ext2-write begin\n");
    {
        const char *wpath = "/mnt/newwrite.txt";
        const char *wdata = "written by freax";
        char wb[24];
        long fd3;
        int bad3 = 0;

        fd3 = sc3(FX_open, (long)wpath, 0x241, 0644);
        if (fd3 < 0) {
            bad3 = 1;
        } else {
            if (sc3(FX_write, fd3, (long)wdata, 16) != 16)
                bad3 |= 2;
            sc3(FX_close, fd3, 0, 0);
            fd3 = sc3(FX_open, (long)wpath, 0, 0);
            if (fd3 < 0) {
                bad3 |= 4;
            } else {
                for (int i = 0; i < 24; i++)
                    wb[i] = 0;
                if (sc3(FX_read, fd3, (long)wb, 16) != 16)
                    bad3 |= 8;
                for (int i = 0; i < 16; i++)
                    if (wb[i] != wdata[i])
                        bad3 |= 16;
                sc3(FX_close, fd3, 0, 0);
            }
        }
        puts_(bad3 == 0 ? "[init] ext2-write-ok\n" : "[init] ext2-write-bad\n");
        if (bad3)
            printf_bad(bad3);
    }

    puts_("[init] ext2-truncate begin\n");
    {
        const char *tpath = "/mnt/trunc.txt";
        char tb[40];
        struct freax_stat tst;
        long fd4;
        int bad4 = 0;

        fd4 = sc3(FX_open, (long)tpath, 0x241, 0644);
        if (fd4 < 0) {
            bad4 = 1;
        } else {
            if (sc3(FX_write, fd4, (long)"written by freax", 16) != 16)
                bad4 |= 2;
            if (sc3(FX_ftruncate, fd4, 32, 0) != 0)
                bad4 |= 2;
            sc3(FX_close, fd4, 0, 0);
            if (sc3(FX_stat, (long)tpath, (long)&tst, 0) != 0 || tst.size != 32)
                bad4 |= 4;
            fd4 = sc3(FX_open, (long)tpath, 0, 0);
            if (fd4 < 0) {
                bad4 |= 8;
            } else {
                for (int i = 0; i < 40; i++)
                    tb[i] = 0x5a;
                if (sc3(FX_read, fd4, (long)tb, 32) != 32)
                    bad4 |= 16;
                for (int i = 16; i < 32; i++)
                    if (tb[i] != 0)
                        bad4 |= 32;
                sc3(FX_close, fd4, 0, 0);
            }
            fd4 = sc3(FX_open, (long)tpath, 0x241, 0644);
            if (fd4 < 0) {
                bad4 |= 64;
            } else {
                if (sc3(FX_ftruncate, fd4, 8, 0) != 0)
                    bad4 |= 128;
                sc3(FX_close, fd4, 0, 0);
                if (sc3(FX_stat, (long)tpath, (long)&tst, 0) != 0 || tst.size != 8)
                    bad4 |= 256;
            }
        }
        puts_(bad4 == 0 ? "[init] ext2-truncate-ok\n" : "[init] ext2-truncate-bad\n");
        if (bad4)
            printf_bad(bad4);
    }

    puts_("[init] ext2-stress begin\n");
    {
        long fd5 = sc3(FX_open, (long)"/mnt/hello.txt", 0, 0);
        int bad5 = 0;

        if (fd5 < 0) {
            puts_("[init] ext2-stress-skip\n");
        } else {
            sc3(FX_close, fd5, 0, 0);
            for (int i = 0; i < 200; i++) {
                char sb[16];
                long n;

                fd5 = sc3(FX_open, (long)"/mnt/hello.txt", 0, 0);
                if (fd5 < 0) {
                    bad5 |= 1;
                    break;
                }
                n = sc3(FX_read, fd5, (long)sb, 15);
                sc3(FX_close, fd5, 0, 0);
                if (n != 15 || sb[0] != 'h' || sb[14] != '2')
                    bad5 |= 2;
            }
            puts_(bad5 == 0 ? "[init] ext2-stress-ok\n" : "[init] ext2-stress-bad\n");
            if (bad5)
                printf_bad(bad5);
        }
    }

    puts_("[init] libc-test begin\n");
    {
        int st = -1;
        long lp;

        lp = fork_();
        if (lp == 0) {
            long r = sc3(FREAX_SYS_EXECVE, (long)"/bin/libctest", 0, 0);

            puts_("[init] libc exec failed\n");
            exit_((int)r);
        }
        if (wait_(lp, &st) == lp) {
            puts_(st == 0 ? "[init] libc-ok\n" : "[init] libc-bad\n");
            if (st != 0) {
                puts_("[init] libc status=");
                puti(st);
                puts_("\n");
            }
        }
    }


    puts_("[init] stack-grow begin\n");
    pid = fork_();
    if (pid == 0) {
        volatile char big[32768];
        int bad = 0;

        for (int i = 0; i < (int)sizeof(big); i += 512) {
            big[i] = (char)i;
            if (big[i] != (char)i)
                bad++;
        }
        puts_(bad == 0 ? "[init] stack-grow-ok\n" : "[init] stack-grow-bad\n");
        exit_(bad);
    }
    if (wait_(pid, &status) == pid && status != 0)
        puts_("[init] stack-grow child failed\n");

    puts_("[init] fork-stress begin\n");
    for (int i = 0; i < 32; i++) {
        pid = fork_();
        if (pid == 0) {
            spin = i + 100;
            exit_(spin & 0x7f);
        }
        if (pid < 0) {
            puts_("[init] fork-stress fork failed\n");
            exit_(3);
        }
        if (wait_(pid, &status) != pid) {
            puts_("[init] fork-stress wait failed\n");
            exit_(4);
        }
    }
    puts_("[init] fork-stress-ok\n");
    puts_("[init] argv-test begin\n");
    {
        char *av[4];
        int st = -1;
        long ap;

        for (int s = 0; s <= 5; s++) {
            char num[2];

            num[0] = (char)('0' + s);
            num[1] = 0;
            av[0] = "argtest";
            av[1] = num;
            av[2] = 0;
            ap = fork_();
            if (ap == 0) {
                sc3(FREAX_SYS_EXECVE, (long)"/bin/argtest", (long)av, 0);
                exit_(77);
            }
            st = -1;
            wait_(ap, &st);
            puts_("[init] step ");
            puti(s);
            puts_(" status=");
            puti(st);
            puts_(st == s ? " ok\n" : " FAIL\n");
        }
    }

    load_hostname();
    puts_("[init] shell-handoff begin\n");
    if (!cmdline_has("kshell=1") && fork_() == 0) {
        if (cmdline_has("desktop=1")) {
            static char *dav[] = { "/bin/desktop", "--desktop-mode", 0 };

            sc3(FREAX_SYS_EXECVE, (long)"/bin/desktop", (long)dav, 0);
            puts_("[init] desktop exec failed\n");
            exit_(9);
        }
        sc3(FREAX_SYS_EXECVE, (long)"/bin/fsh", 0, 0);
        puts_("[init] fsh exec failed\n");
        exit_(9);
    }
    puts_("[init] shell-handoff-done\n");
    exit_(0);
}
