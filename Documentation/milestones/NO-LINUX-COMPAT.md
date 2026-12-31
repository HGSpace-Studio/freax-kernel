# 无 Linux 兼容层审计

日期：2026-11-21。对象：`freax.img`、`build/initramfs.cpio`、M3 门禁应用。

## 允许

- 自有 FX ABI 系统调用、fxlibc、FX 引导器、FX 包格式、FX 工具。
- 第三方 FOSS 以源码移植到 FX ABI（GCC/Python/应用），记录版本、来源、
  许可证、补丁集。
- 自有动态链接器 `/lib/ld.so` 与自有 `.so`。

## 禁止

- Linux 系统调用号或 Linux syscall shim。
- Linux rootfs、Alpine/glibc/musl chroot、`ld-musl`/`ld-linux` 解释器。
- 未移植的 Linux ELF 二进制、Linux 兼容内核模块、伪装成自研的第三方内核代码。

## 审计命令

```bash
cpio -it < build/initramfs.cpio | sort
file build/bin-*.elf build/dyn/*
strings -a freax.img | grep -Ei 'alpine|busybox|/bin/sh|linux-vdso|ld-musl|ld-linux'
grep -rniE 'syscall.*shim|linux abi|ld-musl|ld-linux|chroot' \
  include arch kernel fs net ipc usr tools --exclude-dir=generated
```

## 结果

- initramfs 共 80+ 条目，仅 `/bin`、`/lib`、`/pkg`、`/etc`、`/data` 的
  Freax 原生文件；没有 `/bin/sh`、busybox、Alpine/glibc rootfs。
- `build/bin-*.elf` 全部是静态 x86_64 ELF；动态测试的 interpreter 是
  `/lib/ld.so`，不是 `ld-musl`/`ld-linux`。
- `strings freax.img` 未发现 alpine/busybox/linux-vdso/ld-musl/ld-linux。
- 内核源码无 Linux syscall shim；`fs/ext2` 的 `feature_compat` 是 ext2
  文件系统字段，不是 Linux 兼容层。
- M3 的 26 个应用是 FX ABI native 应用，串口证据在
  `artifacts/m3-apps/20261121T132747Z-199960/`。
- dash/busybox/coreutils/vim/curl/make 未移植，属 P1；它们不在镜像中，
  不是 Linux 兼容层混入。

## 判定

审计通过。M3-DONE 与 LKG `018-m3-apps` 有效；M3 的应用口径是
26 个独立 native FX 应用，第三方源码移植列为 P1。
