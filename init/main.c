#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/compiler.h>
#include <freax/version.h>
#include <freax/netdev.h>
#include <freax/blkdev.h>
#include <freax/keyboard.h>
#include <freax/usbmouse.h>
#include <freax/mm.h>
#include <freax/mm_types.h>
#include <freax/time.h>
#include <freax/panic.h>
#include <asm/boot.h>
#include <asm/setup.h>
#include <asm/serial.h>
#include <asm/console.h>
#include <asm/gdt.h>
#include <asm/idt.h>
#include <asm/apic.h>
#include <asm/percpu.h>
#include <asm/smp.h>
#include <asm/pgtable.h>
#include <asm/cpu.h>
#include <boot.h>
#include <freax/ktest.h>
#include <freax/sched.h>
int ahci_init(void);
int nvme_init(void);
int xhci_init(void);
int gpu_init(void);
int virtio_rng_init(void);
#include <freax/rcu.h>
#include <freax/user.h>
#include <freax/fs.h>
#if defined(__x86_64__)
#include <freax/audio.h>
#endif
#include <freax/random.h>
#include <freax/futex.h>
#include <freax/wifi.h>

struct earlycon_console {
    struct console con;
};

static struct earlycon_console serial_con;
static struct earlycon_console screen_con;
static bool screen_boot_splash;

static void serial_console_write(struct console *con, const char *buf, usize len)
{
    (void)con;
    serial_write(buf, len);
}

static void screen_console_write(struct console *con, const char *buf, usize len)
{
    (void)con;
    if (screen_boot_splash)
        return;
    console_write(buf, len);
}

static void screen_console_clear(struct console *con)
{
    (void)con;
    if (screen_boot_splash)
        return;
    console_clear();
}

static void register_consoles(void)
{
    if (serial_is_present()) {
        serial_con.con.name = "ttyS0";
        serial_con.con.write = serial_console_write;
        serial_con.con.level = LOGLEVEL_DEBUG;
        console_register(&serial_con.con);
    }

    screen_con.con.name = "tty0";
    screen_con.con.write = screen_console_write;
    screen_con.con.clear = screen_console_clear;
    screen_con.con.level = LOGLEVEL_INFO;
    console_register(&screen_con.con);
}

#define STACK_CANARY 0x5A5A5A5A5A5A5A5Aull

extern u8 boot_stack[];
extern u8 boot_stack_top[];

static inline u64 *stack_top_slot(void)
{
    return (u64 *)((uintptr_t)boot_stack_top - sizeof(u64));
}

static void stack_canary_init(void)
{
    *(u64 *)boot_stack = STACK_CANARY;
    *stack_top_slot() = STACK_CANARY;
}

static bool stack_canary_ok(void)
{
    return *(u64 *)boot_stack == STACK_CANARY && *stack_top_slot() == STACK_CANARY;
}

static void banner(void)
{
    if (strstr(boot_cmdline(), "desktop=1") && console_have_fb() &&
        console_boot_splash_start()) {
        screen_boot_splash = true;
    } else {
        console_set_colors(0x00F3E8D0, 0x00101418);
        console_brand_banner();
        console_set_colors(0x00E8EDF2, 0x00101418);
    }
    pr_info("\n");
    pr_info("%s %s (%s)\n", FREAX_NAME, FREAX_VERSION_STRING, FREAX_VERSION_TAG);
    pr_info("build: %s %s commit %s\n", freax_build_date(), freax_build_time(),
            freax_build_commit());
    pr_info("Powered by %s\n", FREAX_AUTHOR);
    pr_info("abi=%d boot-abi=%x\n", FREAX_ABI_VERSION,
            boot_info() ? boot_info()->abi_version : 0);
    pr_info("firmware: %s\n", boot_firmware() == FREAX_FIRMWARE_UEFI ? "UEFI" :
            boot_firmware() == FREAX_FIRMWARE_BIOS ? "BIOS" : "unknown");
    pr_info("cmdline: %s\n", boot_cmdline());
    pr_info("%s booting...\n", FREAX_NAME);
}

static void parse_cmdline_loglevel(const char *cmdline)
{
    const char *p = cmdline;

    while (p && *p) {
        if (strncmp(p, "loglevel=", 9) == 0) {
            int lvl = atoi(p + 9);

            printk_set_level(lvl);
        } else if (strncmp(p, "quiet", 5) == 0) {
            printk_set_level(LOGLEVEL_WARN);
        } else if (strncmp(p, "debug", 5) == 0) {
            printk_set_level(LOGLEVEL_DEBUG);
        }
        while (*p && *p != ' ')
            p++;
        while (*p == ' ')
            p++;
    }
}

static void timer_tick_handler(struct pt_regs *regs, void *data)
{
    (void)data;
    if (regs) {
        struct task *ct = sched_current();

        smp_note_tick(regs->rip);
        if (ct) {
            ct->dbg_live_rip = regs->rip;
            ct->dbg_live_cs = regs->cs;

        }
    }
    time_tick();
    sched_tick();
}

static bool apic_enabled;

static void print_tick_state(void)
{
    u64 timer_irq = apic_enabled ? irq_count_local(APIC_TIMER_VECTOR) : 0;

    char buf[320];
    u32 cpus = smp_cpus_online();
    int n = snprintf(buf, sizeof(buf),
                     "[tick] src=%s ticks=%lu timer_irq=%lu pit_irq=%lu base_us=%lu "
                     "lat_p99_us=%lu lat_max_us=%lu lat_n=%lu cpus=%u",
                     time_tick_source_name(), time_ticks(), timer_irq,
                     irq_count(IRQ_TIMER), time_irq_latency_baseline_us(),
                     time_irq_latency_p99_us(), time_irq_latency_max_us(),
                     time_irq_latency_samples(), cpus);
    for (u32 i = 0; i < cpus && n > 0 && n < (int)sizeof(buf) - 24; i++)
        n += snprintf(buf + n, sizeof(buf) - (usize)n, " t%u=%lu", i,
                      time_cpu_irq_ticks(i));
    if (n > 0 && n < (int)sizeof(buf) - 2)
        n += snprintf(buf + n, sizeof(buf) - (usize)n, "\n");
    if (n > 0) {
        console_kmsg_bump();
        serial_write(buf, MIN((usize)n, sizeof(buf)));
    }
}

extern void sched_trace_dump(void);

static void boot_splash_thread(void *arg)
{
    (void)arg;
    while (console_boot_splash_active()) {
        console_boot_splash_spin();
        sched_sleep_ms(90);
    }
}

static void heartbeat_main(void *arg)
{
    (void)arg;
    u64 next_hb = 1000;
    u64 next_tick = 1000;
    bool dumped = false;

    for (;;) {
        sched_sleep_ms(1000);
        u64 ms = time_uptime_ms();

        if (!dumped && ms >= 12000 && strstr(boot_cmdline(), "trace=1")) {
            dumped = true;
            sched_trace_dump();
        }
        if (ms >= next_tick) {
            time_latency_refresh();
            print_tick_state();
            next_tick += 1500;
            if (ms > next_tick)
                next_tick = ms + 1000;
        }
        if (ms >= next_hb) {
            time_note_drop(ms - next_hb);
            if (!stack_canary_ok())
                panic("boot stack canary corrupted");
            char hb[96];
            struct meminfo mi;

            mm_get_info(&mi);
            int n = snprintf(hb, sizeof(hb), "[hb] uptime_ms=%lu wall=%lu tasks=%u "
                            "switches=%lu free=%lu MiB\n", ms, time_wall_unix(),
                            sched_task_count(), sched_switch_count(),
                            mi.free_bytes >> 20);

            if (n > 0) {
                console_kmsg_bump();
                serial_write(hb, (usize)n);
            }
            {
                static u64 reported[64];
                u32 ncpu = smp_cpus_online();

                for (u32 c = 0; c < ncpu && c < 64; c++) {
                    u64 age = smp_tick_age_us(c);

                    if (age > 2000000ull && !reported[c]) {
                        char db[160];
                        int m = snprintf(db, sizeof(db),
                                         "[wdt] cpu%u stale %lu us lastrip=%lx\n",
                                         c, (unsigned long)age,
                                         (unsigned long)smp_dbg_rip(c));
                        if (m > 0)
                            serial_write(db, (usize)m);
                        smp_nmi_dump_cpu(c);
                        reported[c] = 1;
                    } else if (age < 500000ull) {
                        reported[c] = 0;
                    }
                }
            }
            next_hb += 5000;
            if (ms > next_hb)
                next_hb = ms + 5000;
        }
        sched_yield();
    }
}

static void blk_hotplug_main(void *arg)
{
    u32 last = blkdev_count();

    (void)arg;
    while (sched_task_count() > 0) {
        u32 now;

        sched_sleep_ms(2000);
        ata_pio_rescan();
        virtio_blk_scan();
        ahci_init();
        now = blkdev_count();
        if (now != last) {
            last = now;
            fs_mount_new_devices();
            ext2_mount_home();
        }
    }
}

static void timer_init(bool apic_ok)
{
    if (apic_ok) {
        if (apic_timer_init()) {
            ioapic_init(apic_id());
            idt_set_apic_mode(true);
            if (irq_request_local(APIC_TIMER_VECTOR, timer_tick_handler, NULL,
                                  "apic-timer") == 0) {
                apic_timer_start_periodic();
                time_set_tick_source(TICK_SRC_APIC);
                apic_enabled = true;
                return;
            }
        }
        pr_info("apic: timer unavailable, fallback to 8259 + PIT\n");
        idt_set_apic_mode(false);
    }
    time_pit_start();
    irq_request(IRQ_TIMER, timer_tick_handler, NULL, "pit");
    time_set_tick_source(TICK_SRC_PIT);
}

static void print_system_summary(void)
{
    struct meminfo mem;

    mm_get_info(&mem);
    pr_info("cpu: %s %s\n", arch_cpu_vendor(), arch_cpu_model());
    pr_info("cpu cores: %u\n", arch_cpu_count());
    pr_info("meminfo: %lu MiB total, %lu MiB free\n", mem.total_bytes >> 20,
            mem.free_bytes >> 20);
    pr_info("firmware: %s\n",
            boot_firmware() == FREAX_FIRMWARE_UEFI ? "UEFI" :
            boot_firmware() == FREAX_FIRMWARE_BIOS ? "BIOS" : "unknown");
    pr_info("loader: %s\n", boot_loader_name());
    pr_info("framebuffer: %s\n", console_have_fb() ? "yes" : "no");
    if (console_have_fb()) {
        struct fb_info *fb = console_fb();

        pr_info("display: %ux%ux%u framebuffer\n", fb->width, fb->height, fb->bpp);
    } else {
        pr_info("display: 80x25 text\n");
    }
}

void kmain(u64 boot_info_phys)
{
    bool apic_ok = false;

    (void)boot_info_phys;
    cli();
    stack_canary_init();
    serial_early_init();
    register_consoles();
    early_console_init();
    banner();
    parse_cmdline_loglevel(boot_cmdline());
    pr_debug("stage: cpu\n");
    arch_cpu_init();
    arch_early_init();
    pr_debug("stage: gdt\n");
    gdt_init();
    pr_debug("stage: idt\n");
    idt_init();
    pr_debug("stage: mm\n");
    mm_init();
    pr_debug("stage: paging\n");
    paging_init();
    mm_arch_init();
    pr_debug("stage: time\n");
    time_init();
    pr_debug("stage: slab\n");
    slab_init();
    random_init();
    pr_debug("stage: apic\n");
    if (!strstr(boot_cmdline(), "apic=off") && apic_init()) {
        apic_ok = true;
    } else if (strstr(boot_cmdline(), "apic=off")) {
        pr_info("apic: disabled by cmdline, fallback to 8259 + PIT\n");
    }
    pr_debug("stage: percpu\n");
    percpu_init();
    pr_debug("stage: timer\n");
    timer_init(apic_ok);
    pr_debug("stage: smp\n");
    ktest_smp_prepare(boot_cmdline());
    smp_boot();
    if (strstr(boot_cmdline(), "fd-alloc-fail=idle"))
        fs_fd_table_test_fail_next_alloc();
    sched_init();
    rcu_init();
    futex_init();
    sti();
    if (console_boot_splash_active())
        kthread_create("bootsplash", boot_splash_thread, NULL);
    ktest_run(boot_cmdline());
    print_system_summary();
    pr_info("boot complete, kernel idle\n");
    if (strstr(boot_cmdline(), "stoptest=1"))
        panic("STOP screen test: intentional panic");
    fs_init();
    ata_pio_init();
    ahci_init();
    nvme_init();
    xhci_init();
    audio_init();
    gpu_init();
    virtio_rng_init();
    kthread_create("blkhot", blk_hotplug_main, NULL);
    proc_init();
    sysfs_init();
    if (ext2_mount_scan() == 0)
        ext2_read_root();
    fxlow_mount_scan();
    fs_mount_seen_reset();
    keyboard_init();
    psmouse_init();
    acpi_init_events();
    acpi_runtime_start_c();
    screen_con.con.level = LOGLEVEL_EMERG;
    wifi_pci_init();
    net_init();
    serial_irq_enable();
    user_init();
    if (strstr(boot_cmdline(), "shellspin=1"))
        shell_set_spin(true);
    if (strstr(boot_cmdline(), "kshell=1"))
        shell_start();
    kthread_create("heartbeat", heartbeat_main, NULL);
    for (;;) {
        sti();
        halt();
    }
}
