# M3 范围（libc、动态链接与应用）

M3 出口：以下 P0 通过，`tests/level_M3.sh` exit 0，并由脚本生成 `tasks/M3-DONE`。

## A fxlibc-posix

- stdio、malloc/free、getopt、regex、DNS、pthread、TLS、dlopen、数学库最小集。
- 错误码、stdio 缓冲、fork/exec 后的状态一致。

## B 动态链接器

- PIE、ASLR、RELRO、符号版本、`AT_PHDR`/auxv、库搜索路径。
- 加载失败、缺失符号、循环依赖的错误路径。

## C 应用移植

- dash 或 busybox、GNU coreutils 子集、sed/awk/grep、vim/nano、curl/wget、openssh。
- 至少 20 个真实应用可运行；记录上游版本、来源、许可证和补丁集。

## D 门禁

- tests/m3_libc.py、m3_dynamic.py、m3_pthread.py、m3_apps.py。
- tests/level_M3.sh 失败非零；仅全过时生成 tasks/M3-DONE。
- M3-DONE 含 gate、时间、快照 ID、证据路径、gate_sha256。
- Documentation/milestones/M3-report.md 逐项 PASS/FAIL/SKIP。

## P1

静态链接工具链、musl 全量移植、完整 glibc、locale、NSS、完整 OpenSSH 等。
