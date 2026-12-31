# M5 报告（TCC 与 stage1 自举）

日期：2026-11-21
结论：M5 TCC 门禁通过，`tests/level_M5.sh` exit 0，脚本生成 `tasks/M5-DONE`。

## 门禁

```text
M5 build: PASS
M5 check: PASS
M5 m5_tcc: PASS
M5 m5_bootstrap: PASS
M5 m5_build: PASS
M5: PASS
```

- 全量门禁：`artifacts/M5/runs/20261121T151356Z-292236`
- `m5_tcc`：`tcc -v` 显示 `0.9.27 (x86_64-fx)`；编译、链接、运行
  freestanding 程序返回 42；编译使用 fxlibc 的程序并输出
  `tcc native printf`。
- `m5_bootstrap`：在 guest 内用 TCC 编译 stage1 源、链接、运行返回 7。
- `m5_build`：两个源文件分别生成对象，分别链接 freestanding 与
  fxlibc 程序并运行。

## TCC 移植

- 源码：TinyCC 0.9.27，来自 Savannah，位于
  `third_party/tcc-0.9.27`，许可证 LGPL-2.1；SBOM：`third_party/tcc-sbom.json`。
- 端口层：`compat/tcc-port`。
  - `config.h`：`TCC_TARGET_X86_64`、`CONFIG_TCC_STATIC`、
    `CONFIG_TCCBOOT`、FX 三元组。
  - libc 兼容头：`stdio/stdlib/string/errno/fcntl/math/setjmp/time/
    unistd/sys/time/sys/mman/sys/stat/dlfcn/signal`。
  - `runtime.c`：lseek/isatty/ftruncate/gettimeofday/localtime/strtod/
    strtoll/sscanf/getopt/mkstemp 等。
  - `setjmp.S`：SysV x86_64 寄存器保存/恢复，修复 TCC 错误路径的
    invalid opcode。
  - `tcc_user.c`：`user_main` 入口包装。
- 构建：`tools/build_tcc.py` 用交叉 GCC + fxlibc 生成
  `build/bin-tcc.elf`，无 PT_INTERP，无 `ld-linux`/`ld-musl`。
- TCC 输出写入改为 `fopen`，避免缺失 `fdopen`；目标标签改为
  `x86_64-fx`。
- `mkimage.py` 嵌入：`/bin/tcc`、`/data/tcc-start.o`、
  `/data/fxlibc.o`、`/data/tcc-hello.c`、`/data/tcc-stage1.c`、
  `/data/tcc-print.c`、`/usr/include/fxlibc.h`、TCC 自带头文件。
- 内核：新增 `FX_seek`/`fs_lseek`，支持 TCC 对目标文件和归档的
  定位读写。

## 产物哈希

```text
6f680c29f1a6d9e2a56178d173b64e3f88d22236cce79f84fa387898efb42a6b  build/bin-tcc.elf
00a7db3ad9cfd0145ebfde9f27d4dfc2c4ed5aea1ea52afc9f589698a7d6348c  third_party/tcc-0.9.27/tcc.c
```

## 边界

- `tcc -run` JIT 在当前用户内存权限下挂起；门禁用 compile/link/run。
- GNU make/ninja 未移植，列为 P1；M5 使用 TCC 多对象构建作为门禁。
- TCC 源码与端口层进入源码快照 `020-m5`；`build/` 产物不入快照。
