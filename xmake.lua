set_project("freax-kernel")
set_version("1.1.0")
set_xmakever("2.9.8")
set_languages("gnu11", "gnu++20")

-- Keep one compiler/linker implementation until xmake has feature parity with
-- the Makefile (including UEFI/BIOS, modules and image assembly). These targets
-- expose the supported workflow without maintaining a second source graph.
target("freax")
    set_kind("phony")
    set_default(true)
    on_build(function ()
        local jobs = os.cpuinfo().ncpu or 1
        os.execv("make", {"-j" .. tostring(jobs), "build/freax.elf"})
    end)
    on_clean(function ()
        os.execv("rm", {"-rf", "build", "freax.img", "include/generated/autoconf.h", ".config", "bootloader/build"})
    end)

task("defconfig")
    set_menu({usage = "xmake defconfig", description = "Write the default Kconfig configuration."})
    on_run(function ()
        os.execv("make", {"defconfig"})
    end)

task("kernel")
    set_menu({usage = "xmake kernel", description = "Build the kernel ELF only. Does not start it."})
    on_run(function ()
        os.execv("make", {"build/freax.elf"})
    end)

task("check")
    set_menu({usage = "xmake check", description = "Run repository static checks. Does not boot the kernel."})
    on_run(function ()
        os.execv("make", {"check"})
    end)

task("test")
    set_menu({usage = "xmake test", description = "Invoke Make's integration target. It may boot a QEMU guest."})
    on_run(function ()
        os.execv("make", {"test"})
    end)

task("clean")
    set_menu({usage = "xmake clean", description = "Remove generated build artifacts."})
    on_run(function ()
        os.execv("rm", {"-rf", "build", "freax.img", "include/generated/autoconf.h", ".config", "bootloader/build"})
    end)
