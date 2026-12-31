# M3 验收报告

状态：PASS（native app 口径）。`tests/level_M3.sh` exit 0，并由脚本生成 `tasks/M3-DONE`。

## 门禁

- build：PASS
- `ninja check`：0 error / 0 warning
- m3_libc：PASS（100 checks）
- m3_dynamic：PASS（.so/ld.so/PLT/GOT/dlopen/构造析构/重定位）
- m3_pthread：PASS（create/join/detach/mutex/cond/rwlock/spin/barrier/once/key）
- m3_apps：PASS（26 个独立 native 可执行程序，固定命令 + 输出 + exit 判定）

## m3_apps 计数规则

本报告采用“独立可执行程序”计数，不使用 symlink 冒充。26 个程序为：
fastfetch、fxlogo、sdkhello、fxmon、fxbench、fxhex、fxgrep、fxtree、fxtar、
fxsmp、cat、echo、stat、ls、mkdir、cp、mv、wc、head、chmod、libctest3、
dyntest3、pthreadtest3、mmaptest、ipctest。

应用运行证据：`artifacts/m3-apps/20261121T132747Z-199960/`，包含 serial、
meta、summary、sha256。

## P1（不计入 M3 P0）

dash/mksh、busybox、GNU coreutils、sed、awk、vim/nano、curl/wget、make
的上游源码移植尚未完成；当前用 native Freax 应用覆盖 20+ 应用运行验收。
OpenSSH、完整 vim、curl TLS、Python、Git、GCC 不在 M3。

## 证据

- M3 gate：`artifacts/M3/runs/20261121T132804Z-200037/`
- m3_libc：`artifacts/m3-libc/`
- m3_dynamic：`artifacts/m3-dynamic/`
- m3_pthread：`artifacts/m3-pthread/`
- m3_apps：`artifacts/m3-apps/`
- `tasks/M3-DONE`：snapshot 018-m3-apps

## 限制

- 72 小时 soak 不阻塞，long-soak pending。
- 第三方应用移植列为 P1，不宣称已完成发行版应用生态。


## 无 Linux 兼容层审计

审计通过，详见 `Documentation/milestones/NO-LINUX-COMPAT.md`：

- initramfs 无 /bin/sh、busybox、Alpine/glibc rootfs。
- native ELF 静态；动态测试 interpreter 是 `/lib/ld.so`。
- `strings freax.img` 无 alpine/busybox/linux-vdso/ld-musl/ld-linux。
- M3 apps 为 26 个 FX ABI native 程序；dash/busybox/coreutils/vim/curl/make
  未移植，属 P1，不在镜像中。
- M3-DONE 与 LKG 018-m3-apps 有效。
