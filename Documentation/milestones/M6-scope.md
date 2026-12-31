# M6 范围（原生工具链）

M6 出口：M6.1 至 M6.5 全部 PASS，`tests/level_M6.sh` exit 0，脚本生成
`tasks/M6-DONE`。任一子门禁失败只生成 `BLOCKED.md` 记录，不生成 M6-DONE。

## M6.1 binutils

- 工具：`as`、`ld`、`ar`、`nm`、`objdump`、`strip`。
- 目标：`x86_64-freax`，FX ABI ELF。
- guest 内汇编、链接、运行；无 PT_INTERP、无 `ld-linux`/`ld-musl`。
- 门禁：`tests/level_M6_1.sh`，PASS 生成 `tasks/M6.1-DONE`。

## M6.2 GCC C

- `x86_64-freax` GCC、libgcc、crt0/crti/crtn。
- C99 子集，guest 内编译、链接、运行；GCC testsuite 子集。
- 门禁：`tests/level_M6_2.sh`，PASS 生成 `tasks/M6.2-DONE`。

## M6.3 G++

- g++ + libstdc++ 子集：string、vector、map、iostream。
- 异常/RTTI 可 P1，报告中单列。
- guest 内编译并运行。
- 门禁：`tests/level_M6_3.sh`，PASS 生成 `tasks/M6.3-DONE`。

## M6.4 Python

- CPython 3.x；sys/os/io/math/json/re/pathlib/threading 子集。
- ssl/sqlite 不做；guest 内跑脚本与测试子集。
- 门禁：`tests/level_M6_4.sh`，PASS 生成 `tasks/M6.4-DONE`。

## M6.5 Java

- 先做 JVM 运行时：JamVM 或 OpenJDK Zero，跑预编译 class。
- javac 与 HotSpot 为 P2，不阻塞 M6.5。
- guest 内跑 HelloWorld 与基础类库。
- 门禁：`tests/level_M6_5.sh`，PASS 生成 `tasks/M6.5-DONE`。

## 构建与约束

- 宿主交叉工具允许使用；产物必须 FX ABI、链接 fxlibc、使用 Freax ld.so。
- 禁止 Linux 兼容层、Linux rootfs、Linux 二进制、Linux syscall shim。
- 每个产物检查 `readelf -l/-d` 与 strings。
- make/ninja 仍为 P1，不阻塞 M6；使用宿主构建、TCC 多对象构建推进。
- 4 核 60 秒 + 100 次启动；10 分钟 smoke；不等 72 小时。
- 无 Git，快照继续；M6-DONE 前 LKG 保持 020-m5。
