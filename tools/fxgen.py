#!/usr/bin/env python3
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
GEN = ROOT / "include" / "generated"
CROSS = os.environ.get("CROSS", os.path.expanduser("~/.local/x86_64-elf/bin/x86_64-elf-"))
COMMIT = os.environ.get("FREAX_BUILD_COMMIT", "fx-local")
SRC_DIRS = ["arch", "init", "kernel", "mm", "lib", "fs", "block", "net",
            "drivers", "security", "ipc", "crypto"]

CFLAGS = (
    "-std=gnu11 -ffreestanding -fno-stack-protector -fno-pic -fno-pie "
    "-DFREAX_BUILD_COMMIT=\\\"%s\\\" -mno-red-zone -mcmodel=kernel "
    "-mno-mmx -mno-sse -mno-sse2 -fno-omit-frame-pointer -mno-80387 "
    "-mno-fp-ret-in-387 -Wall -Wextra -Werror -Wno-unused-parameter "
    "-Wno-address-of-packed-member -O2 -g -MMD -MP "
    "-fno-asynchronous-unwind-tables -Iinclude -Iinclude/uapi "
    "-Iinclude/generated -Iarch/x86_64/include" % COMMIT
)
MODULE_CFLAGS = (
    "-std=gnu11 -ffreestanding -fno-stack-protector -fno-pic -fno-pie "
    "-mno-red-zone -mcmodel=large -mno-mmx -mno-sse -mno-sse2 -mno-80387 "
    "-mno-fp-ret-in-387 -O2 -fno-asynchronous-unwind-tables -Iinclude "
    "-Iinclude/uapi -Iinclude/generated -Iarch/x86_64/include"
)
UEFI_CFLAGS = (
    "--target=x86_64-pc-win32 -std=gnu11 -ffreestanding -fno-stack-protector "
    "-mno-red-zone -mno-mmx -mno-sse -mno-sse2 -fshort-wchar -fno-builtin "
    "-Wall -Wextra -Wno-unused-parameter -Wno-address-of-packed-member -O2 -g "
    "-MMD -MP -fno-asynchronous-unwind-tables -Ibootloader/include"
)
BIOS64_CFLAGS = (
    "-std=gnu11 -ffreestanding -fno-stack-protector -fno-pic -fno-pie "
    "-mno-red-zone -mno-mmx -mno-sse -mno-sse2 -mcmodel=large -fno-builtin "
    "-Wall -Wextra -Wno-unused-parameter -O2 -g -MMD -MP "
    "-fno-asynchronous-unwind-tables -Ibootloader/include"
)


def sources(directory):
    base = ROOT / directory
    return sorted(p for p in base.rglob("*") if p.is_file())


def kernel_sources():
    found = []
    for name in SRC_DIRS:
        found.extend(p for p in (ROOT / name).rglob("*.c"))
        found.extend(p for p in (ROOT / name).rglob("*.S") if p.name != "trampoline16.S")
    return sorted(set(found))


def rel(path):
    return str(path.relative_to(ROOT))


def obj_for(path):
    return str((BUILD / "obj" / path.relative_to(ROOT)).with_suffix(".o"))


def uefi_sources():
    found = []
    for name in ("bootloader/arch/x86_64/uefi", "bootloader/lib"):
        found.extend((ROOT / name).rglob("*.c"))
    return sorted(set(found))


def main():
    if not shutil.which("ninja"):
        raise SystemExit("ninja is not installed")
    BUILD.mkdir(exist_ok=True)
    GEN.mkdir(parents=True, exist_ok=True)
    (BUILD / "modules").mkdir(exist_ok=True)
    (ROOT / "bootloader" / "build" / "obj" / "uefi").mkdir(parents=True, exist_ok=True)
    (ROOT / "bootloader" / "build" / "obj" / "bios").mkdir(parents=True, exist_ok=True)
    out = []
    out.append("ninja_required_version = 1.10")
    out.append(f"cross = {CROSS}")
    out.append("cc = ${cross}gcc")
    out.append("ld = ${cross}ld")
    out.append("objcopy = ${cross}objcopy")
    out.append("nm = ${cross}nm")
    out.append("nasm = nasm")
    out.append("clang = clang")
    out.append("lldlink = lld-link")
    out.append(f"cflags = {CFLAGS}")
    out.append(f"module_cflags = {MODULE_CFLAGS}")
    out.append(f"uefi_cflags = {UEFI_CFLAGS}")
    out.append(f"bios64_cflags = {BIOS64_CFLAGS}")
    out.append("")
    out.append("rule cc_kernel")
    out.append("  command = $cc $cflags -MF $out.d -c $in -o $out")
    out.append("  depfile = $out.d")
    out.append("  deps = gcc")
    out.append("  description = CC $out")
    out.append("rule ld_kernel")
    out.append("  command = $ld -nostdlib -z max-page-size=0x1000 -T $ldscript -o $out $objs")
    out.append("  description = LD $out")
    out.append("rule cc_module")
    out.append("  command = $cc $module_cflags -MMD -MP -MF $out.d -c $in -o $out")
    out.append("  depfile = $out.d")
    out.append("  deps = gcc")
    out.append("  description = CC-MODULE $out")
    out.append("rule cc_uefi")
    out.append("  command = $clang $uefi_cflags -MF $out.d -c $in -o $out")
    out.append("  depfile = $out.d")
    out.append("  deps = gcc")
    out.append("  description = CC-UEFI $out")
    out.append("rule lld_uefi")
    out.append("  command = $lldlink /subsystem:efi_application /entry:efi_main "
               "/nodefaultlib /out:$out $in")
    out.append("  description = LINK-UEFI $out")
    out.append("rule cc_plain")
    out.append("  command = $cc -c $in -o $out")
    out.append("  description = CC-PLAIN $out")
    out.append("rule cc_bios")
    out.append("  command = $cc $bios64_cflags -MF $out.d -c $in -o $out")
    out.append("  depfile = $out.d")
    out.append("  deps = gcc")
    out.append("  description = CC-BIOS $out")
    out.append("rule ld_bios")
    out.append("  command = $ld -m elf_x86_64 --no-warn-rwx-segments -nostdlib "
               "-T $ldscript -o $out $objs")
    out.append("  description = LD-BIOS $out")
    out.append("rule objcopy")
    out.append("  command = $objcopy -O binary $in $out")
    out.append("rule nasm")
    out.append("  command = $nasm -f bin -o $out $in")
    out.append("rule kconfig")
    config_mode = "oldconfig" if (ROOT / ".config").exists() else "defconfig"
    out.append("  command = python3 scripts/kconfig.py . " + config_mode)
    out.append("rule userhdr")
    out.append("  command = python3 tools/mkuserblob.py --format elf --carray "
               "--name freax_user_image --out $out usr/start.S usr/hello.c")
    out.append("rule modkey")
    out.append("  command = python3 tools/sign_module.py keygen --key $out")
    out.append("rule modpub")
    out.append("  command = python3 tools/sign_module.py init --key $key --header $out")
    out.append("rule sha")
    out.append("  command = python3 tools/gen_sha512_constants.py $out")
    out.append("rule policy")
    out.append("  command = python3 tools/gen_module_unload_policy.py $mod1 $mod2 $out")
    out.append("  restat = 1")
    out.append("rule trampbin")
    out.append("  command = $objcopy -O binary $elf $binout && python3 tools/bin2c.py "
               "$binout $elf smp_trampoline $out $nm")
    out.append("rule mkstage2")
    out.append("  command = python3 bootloader/tools/mkstage2.py $out $in")
    out.append("rule image")
    out.append("  command = python3 tools/mkimage.py")
    out.append("rule check")
    out.append("  command = python3 scripts/make_check.py")
    out.append("rule test")
    out.append("  command = bash tests/run_all.sh")
    out.append("rule test_apps")
    out.append("  command = PATH=%s/tools/qemu-rdrand:$$PATH python3 tests/native_apps.py" % ROOT)
    out.append("rule clean")
    out.append("  command = rm -rf build freax.img include/generated/autoconf.h "
               ".config bootloader/build")
    out.append("rule regen")
    out.append("  command = python3 tools/fxgen.py")
    out.append("  generator = 1")
    out.append("")

    out.append("build include/generated/autoconf.h: kconfig Kconfig scripts/kconfig.py")
    out.append("build include/generated/user_image.h: userhdr usr/start.S "
               "usr/hello.c usr/user.ld tools/mkuserblob.py")
    out.append("build build/module_signing_key.pem: modkey tools/sign_module.py")
    out.append("build include/generated/module_pubkey.h: modpub "
               "build/module_signing_key.pem tools/sign_module.py")
    out.append("  key = build/module_signing_key.pem")
    out.append("build include/generated/sha512_k.h: sha tools/gen_sha512_constants.py")
    out.append("build build/modules/hellomod.unsigned.ko: cc_module usr/mods/hellomod.c")
    out.append("build build/modules/holdmod.unsigned.ko: cc_module usr/mods/holdmod.c")
    out.append("build include/generated/module_unload_policy.h: policy "
               "build/modules/hellomod.unsigned.ko build/modules/holdmod.unsigned.ko "
               "tools/gen_module_unload_policy.py")
    out.append("  mod1 = build/modules/hellomod.unsigned.ko")
    out.append("  mod2 = build/modules/holdmod.unsigned.ko")
    out.append("build build/trampoline16.o: cc_plain arch/x86_64/kernel/trampoline16.S")
    out.append("build build/trampoline.elf: ld_kernel build/trampoline16.o "
               "arch/x86_64/kernel/trampoline.ld")
    out.append("  ldscript = arch/x86_64/kernel/trampoline.ld")
    out.append("  objs = build/trampoline16.o")
    out.append("  ldflags_extra =")
    out.append("build include/generated/trampoline_blob.h: trampbin "
               "build/trampoline.elf tools/bin2c.py")
    out.append("  elf = build/trampoline.elf")
    out.append("  binout = build/trampoline.bin")
    out.append("")

    objs = []
    for src in kernel_sources():
        obj = obj_for(src)
        Path(obj).parent.mkdir(parents=True, exist_ok=True)
        normal = ""
        if src.name == "user.c" and src.parent.name == "kernel":
            normal += " include/generated/user_image.h"
        if src.name == "smp.c" and src.parent.name == "kernel":
            normal += " include/generated/trampoline_blob.h"
        if src.name == "signature.c" and src.parent.name == "module":
            normal += " include/generated/module_pubkey.h include/generated/sha512_k.h"
        if src.name == "module.c" and src.parent.name == "module":
            normal += " include/generated/module_unload_policy.h"
        implicit = f" |{normal}" if normal else ""
        out.append(f"build {obj}: cc_kernel {rel(src)}{implicit} || "
                   "include/generated/autoconf.h")
        objs.append(obj)
    out.append("")
    out.append("build build/freax.elf: ld_kernel " + " ".join(objs) + " arch/x86_64/boot/linker.ld")
    out.append("  ldscript = arch/x86_64/boot/linker.ld")
    out.append("  objs = " + " ".join(objs))
    out.append("")

    uefi_objs = []
    for src in uefi_sources():
        obj = "bootloader/build/obj/uefi/" + rel(src).replace("bootloader/", "")
        Path(ROOT / obj).parent.mkdir(parents=True, exist_ok=True)
        out.append(f"build {obj}: cc_uefi {rel(src)}")
        uefi_objs.append(obj)
    out.append("build bootloader/build/BOOTX64.EFI: lld_uefi " + " ".join(uefi_objs))
    out.append("build bootloader/build/mbr.bin: nasm bootloader/arch/x86_64/bios/mbr.S")
    out.append("build bootloader/build/stage1.bin: nasm bootloader/arch/x86_64/bios/stage1.S")
    out.append("build bootloader/build/stage2_16.bin: nasm bootloader/arch/x86_64/bios/stage2.S")

    bios_sources = [
        ("bootloader/arch/x86_64/bios/stage2_64_entry.S", "stage2_64_entry.o"),
        ("bootloader/arch/x86_64/bios/stage2_64.c", "stage2_64.o"),
        ("bootloader/arch/x86_64/bios/bios_cfg.c", "bios_cfg.o"),
        ("bootloader/lib/string.c", "lib/string.o"),
        ("bootloader/lib/log.c", "lib/log.o"),
        ("bootloader/lib/bootinfo.c", "lib/bootinfo.o"),
        ("bootloader/lib/div64.c", "lib/div64.o"),
    ]
    bios_objs = []
    for src, name in bios_sources:
        obj = "bootloader/build/obj/bios/" + name
        Path(ROOT / obj).parent.mkdir(parents=True, exist_ok=True)
        rule = "cc_plain" if src.endswith(".S") else "cc_bios"
        out.append(f"build {obj}: {rule} {src}")
        bios_objs.append(obj)
    out.append("build bootloader/build/stage2_64.elf: ld_bios " +
               " ".join(bios_objs) + " bootloader/arch/x86_64/bios/stage2_64.ld")
    out.append("  ldscript = bootloader/arch/x86_64/bios/stage2_64.ld")
    out.append("  objs = " + " ".join(bios_objs))
    out.append("build bootloader/build/stage2_64.bin: objcopy bootloader/build/stage2_64.elf")
    out.append("build bootloader/build/stage2.bin: mkstage2 "
               "bootloader/build/stage2_16.bin bootloader/build/stage2_64.bin")
    out.append("build bootloader_all: phony bootloader/build/BOOTX64.EFI "
               "bootloader/build/mbr.bin bootloader/build/stage1.bin "
               "bootloader/build/stage2.bin")
    out.append("")

    image_deps = ["build/freax.elf",
                  "bootloader/build/BOOTX64.EFI",
                  "bootloader/build/mbr.bin",
                  "bootloader/build/stage1.bin",
                  "bootloader/build/stage2.bin",
                  "build/modules/hellomod.unsigned.ko",
                  "build/modules/holdmod.unsigned.ko",
                  "build/module_signing_key.pem"]
    for pattern in ("usr/*.c", "usr/*.S", "usr/*.ld", "usr/lib/*.c", "usr/lib/*.h",
                    "usr/ldso/*.c", "usr/ldso/*.S", "usr/ldso-wip/*.c",
                    "usr/ldso-wip/*.S", "usr/dlib/*.c",
                    "usr/mods/*.c", "sdk/examples/*.c"):
        image_deps.extend(rel(p) for p in sorted(ROOT.glob(pattern)))
    for tool in ("tools/mkimage.py", "tools/mkcpio.py", "tools/mkuserblob.py",
                 "tools/mkdyn.py", "tools/sign_module.py", "tools/fxrepo.py",
                 "include/freax/version.h"):
        image_deps.append(tool)
    out.append("build freax.img: image " + " ".join(image_deps))
    out.append("build image: phony freax.img")
    out.append("build kernel: phony build/freax.elf")
    out.append("build bootloader: phony bootloader/build/BOOTX64.EFI "
               "bootloader/build/mbr.bin bootloader/build/stage1.bin "
               "bootloader/build/stage2.bin")
    out.append("build all: phony freax.img")
    out.append("build check: check")
    out.append("build test: test | freax.img check")
    out.append("build test-apps: test_apps | freax.img")
    out.append("build clean: clean")
    out.append("build build.ninja: regen tools/fxgen.py")
    out.append("")
    out.append("default all")
    (ROOT / "build.ninja").write_text("\n".join(out) + "\n")
    print("wrote build.ninja")


if __name__ == "__main__":
    main()
