#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/version.h>
#include <freax/fs.h>
#include <freax/lowlevel.h>
#include <freax/sched.h>

static bool shell_spin;

void shell_set_spin(bool on)
{
    shell_spin = on;
    if (on)
        pr_info("[spin] shell spinner active\n");
}
#include <freax/mm.h>
#include <freax/time.h>
#include <asm/serial.h>
#include <asm/console.h>
#include <asm/setup.h>

#define SHELL_LINE_MAX 256
#define SHELL_PROMPT   "freax> "

static char shell_line[SHELL_LINE_MAX];
static usize shell_len;
static bool shell_stop;
static bool shell_started;

static void shell_write(const char *buf, usize len)
{
    for (usize i = 0; i < len; i++) {
        if (buf[i] == '\n')
            serial_write_byte('\r');
        console_putc(buf[i]);
        serial_write_byte(buf[i]);
    }
}

static void shell_puts(const char *text)
{
    shell_write(text, strlen(text));
}

static void shell_putc(char c)
{
    shell_write(&c, 1);
}

static void shell_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void shell_printf(const char *fmt, ...)
{
    char buf[SHELL_LINE_MAX];
    __builtin_va_list ap;
    int n;

    __builtin_va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    __builtin_va_end(ap);
    if (n <= 0)
        return;
    shell_write(buf, MIN((usize)n, sizeof(buf) - 1));
}

static char *skip_spaces(char *text)
{
    while (*text == ' ' || *text == '\t')
        text++;
    return text;
}

static void trim_right(char *text)
{
    usize n = strlen(text);

    while (n > 0 && (text[n - 1] == ' ' || text[n - 1] == '\t'))
        text[--n] = 0;
}

static void cmd_help(char *arg)
{
    (void)arg;
    shell_puts("help              show this list\n");
    shell_puts("ver               kernel version\n");
    shell_puts("ls [path]         list a directory\n");
    shell_puts("cat <file>        print a file\n");
    shell_puts("echo <text> > <f> write text to a file\n");
    shell_puts("mkdir <dir>       create a directory\n");
    shell_puts("rm <file>         remove a file\n");
    shell_puts("ps                list tasks\n");
    shell_puts("meminfo           memory statistics\n");
    shell_puts("uptime            uptime and ticks\n");
    shell_puts("dmesg             drain the printk ring\n");
    shell_puts("clear             clear the screen\n");
    shell_puts("halt              stop the machine\n");
    fxlow_shell_help(shell_write);
}

static void cmd_ver(char *arg)
{
    (void)arg;
    shell_printf("%s %s (%s)\n", FREAX_NAME, FREAX_VERSION_STRING,
                 FREAX_VERSION_TAG);
    shell_printf("build: %s %s commit %s\n", freax_build_date(), freax_build_time(),
                 freax_build_commit());
    shell_printf("author: %s abi: %d\n", FREAX_AUTHOR, FREAX_ABI_VERSION);
}

static void print_entry(const char *name, usize size, u32 type)
{
    shell_printf("%c %8lu  %s\n", type == FS_TYPE_DIR ? 'd' : '-', size, name);
}

static void cmd_ls(char *arg)
{
    const char *path = (arg && *arg) ? arg : "/";
    usize size = 0;
    u32 type = 0;
    int ret = fs_stat(path, &size, &type);

    if (ret < 0) {
        shell_printf("ls: %s: error %d\n", path, ret);
        return;
    }
    if (type == FS_TYPE_FILE) {
        print_entry(path, size, type);
        return;
    }
    for (u32 index = 0; ; index++) {
        char name[FS_NAME_MAX];
        char full[FS_PATH_MAX];
        usize child_size = 0;
        u32 child_type = FS_TYPE_FILE;
        usize plen = strlen(path);

        ret = fs_readdir(path, index, name, sizeof(name), &child_type);
        if (ret < 0)
            break;
        snprintf(full, sizeof(full), "%s%s%s", path, path[plen - 1] == '/' ? "" : "/",
                 name);
        if (fs_stat(full, &child_size, &child_type) < 0)
            child_size = 0;
        print_entry(name, child_size, child_type);
    }
}

static void cmd_cat(char *arg)
{
    char buf[256];
    int fd;
    int n;

    if (!arg || !*arg) {
        shell_puts("cat: missing file\n");
        return;
    }
    fd = fs_open(arg, FS_O_RDONLY);
    if (fd < 0) {
        shell_printf("cat: %s: error %d\n", arg, fd);
        return;
    }
    while ((n = fs_read(fd, buf, sizeof(buf))) > 0)
        shell_write(buf, (usize)n);
    if (n < 0)
        shell_printf("cat: read error %d\n", n);
    fs_close(fd);
}

static void cmd_echo(char *arg)
{
    char *gt = arg ? strchr(arg, '>') : NULL;

    if (!gt) {
        shell_printf("%s\n", arg ? arg : "");
        return;
    }
    *gt = 0;
    char *text = skip_spaces(arg);
    char *file = skip_spaces(gt + 1);

    trim_right(text);
    trim_right(file);
    if (!*file) {
        shell_puts("echo: missing output file\n");
        return;
    }
    int fd = fs_open(file, FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);

    if (fd < 0) {
        shell_printf("echo: %s: error %d\n", file, fd);
        return;
    }
    if (*text)
        fs_write(fd, text, strlen(text));
    fs_write(fd, "\n", 1);
    fs_close(fd);
}

static void cmd_mkdir(char *arg)
{
    int ret;

    if (!arg || !*arg) {
        shell_puts("mkdir: missing directory\n");
        return;
    }
    ret = fs_mkdir(arg);
    if (ret < 0 && ret != -EEXIST)
        shell_printf("mkdir: %s: error %d\n", arg, ret);
}

static void cmd_rm(char *arg)
{
    int ret;

    if (!arg || !*arg) {
        shell_puts("rm: missing file\n");
        return;
    }
    ret = fs_unlink(arg);
    if (ret < 0)
        shell_printf("rm: %s: error %d\n", arg, ret);
}

static void cmd_meminfo(char *arg)
{
    struct meminfo info;

    (void)arg;
    mm_get_info(&info);
    shell_printf("total:    %lu MiB\n", info.total_bytes >> 20);
    shell_printf("usable:   %lu MiB\n", info.usable_bytes >> 20);
    shell_printf("free:     %lu MiB\n", info.free_bytes >> 20);
    shell_printf("reserved: %lu KiB\n", info.reserved_bytes >> 10);
}

static void cmd_uptime(char *arg)
{
    u64 ms = time_uptime_ms();

    (void)arg;
    shell_printf("uptime: %lu.%03lu s ticks: %lu wall: %lu\n", ms / 1000, ms % 1000,
                 time_ticks(), time_wall_unix());
}

static void cmd_dmesg(char *arg)
{
    char buf[256];
    usize n;

    (void)arg;
    while ((n = printk_ring_read(buf, sizeof(buf))) > 0)
        shell_write(buf, n);
}

static void cmd_clear(char *arg)
{
    (void)arg;
    console_clear();
    serial_puts("\033[2J\033[H");
}

static void cmd_halt(char *arg)
{
    (void)arg;
    shell_puts("halt: stopping\n");
    shell_stop = true;
}

static void shell_exec(char *line)
{
    char *cmd = skip_spaces(line);
    char *arg = NULL;
    char *space;

    trim_right(cmd);
    if (!*cmd)
        return;
    space = strchr(cmd, ' ');
    if (space) {
        *space = 0;
        arg = skip_spaces(space + 1);
    }
    if (strcmp(cmd, "help") == 0)
        cmd_help(arg);
    else if (strcmp(cmd, "ver") == 0)
        cmd_ver(arg);
    else if (strcmp(cmd, "ls") == 0)
        cmd_ls(arg);
    else if (strcmp(cmd, "cat") == 0)
        cmd_cat(arg);
    else if (strcmp(cmd, "echo") == 0)
        cmd_echo(arg);
    else if (strcmp(cmd, "mkdir") == 0)
        cmd_mkdir(arg);
    else if (strcmp(cmd, "rm") == 0)
        cmd_rm(arg);
    else if (strcmp(cmd, "ps") == 0)
        sched_dump();
    else if (strcmp(cmd, "meminfo") == 0)
        cmd_meminfo(arg);
    else if (strcmp(cmd, "uptime") == 0)
        cmd_uptime(arg);
    else if (strcmp(cmd, "dmesg") == 0)
        cmd_dmesg(arg);
    else if (strcmp(cmd, "clear") == 0)
        cmd_clear(arg);
    else if (strcmp(cmd, "halt") == 0)
        cmd_halt(arg);
    else if (fxlow_shell_command(cmd, arg, shell_write))
        ;
    else
        shell_printf("%s: command not found\n", cmd);
}

static void shell_prompt(void)
{
    shell_puts(SHELL_PROMPT);
}

static void shell_main(void *arg)
{
    (void)arg;
    shell_prompt();
    for (;;) {
        int c;

        if (shell_stop)
            arch_halt();
        c = shell_spin ? serial_read_byte() : serial_getchar_blocking();
        if (shell_spin && c < 0) {
            sched_yield();
            continue;
        }
        if (c < 0)
            continue;
        if (c == '\r' || c == '\n') {
            shell_putc('\n');
            shell_line[shell_len] = 0;
            shell_exec(shell_line);
            shell_len = 0;
            shell_prompt();
        } else if (c == '\b' || c == 0x7f) {
            if (shell_len > 0) {
                shell_len--;
                serial_write("\b \b", 3);
            }
        } else if (c >= 32 && c < 127) {
            if (shell_len + 1 < sizeof(shell_line)) {
                shell_line[shell_len++] = (char)c;
                shell_putc((char)c);
            }
        }
    }
}

void shell_start(void)
{
    if (shell_started)
        return;
    shell_started = true;
    fs_init();
    if (!kthread_create("shell", shell_main, NULL))
        pr_warn("shell: cannot create thread\n");
}