# M6 报告（原生工具链）

日期：2026-11-21
结论：M6.1 PASS；M6.2 按 roadmap §0.9 降 P1，不阻塞 1.0；M6.4 Python 进 1.0，M6.5 Java 进 1.1；M6-DONE 未生成。

## M6.1 binutils

状态：PASS。`tests/level_M6_1.sh` exit 0，脚本生成 `tasks/M6.1-DONE`。

```text
M6.1 build: PASS
M6.1 check: PASS
M6.1 m6_1: PASS
M6.1: PASS
```

- 工具：`as`、`ld`、`ar`、`nm`、`objdump`、`strip`，位于 `/bin`。
- 来源：`as`/`ld` 为 Freax 原生前端，`execv("/bin/tcc")` 调用 guest 内
  TCC 的汇编器/链接器；`ar`/`nm`/`objdump`/`strip` 为 Freax 原生 C 实现。
  不是 GNU binutils 源码移植，报告中如实标注。
- 目标字符串：`x86_64-freax`。
- guest 证据：
  - `as -o /tmp/m6.o /data/m6-test.s`
  - `ld -o /tmp/m6 /data/tcc-start.o /tmp/m6.o`
  - `/tmp/m6` 返回 42
  - `strip -o /tmp/m6.str /tmp/m6` 后仍返回 42
  - `ar rcs`/`ar t`、`nm`、`objdump -f/-h` PASS
- 宿主检查：六个工具均无 PT_INTERP，二进制无 `ld-linux`/`ld-musl`。

## M6.2 GCC C

状态：P1（roadmap §0.9）。保留长期 workstream，不作为 1.0 门禁。

- 现有 `x86_64-elf-gcc` 是宿主 Linux 二进制，放入 guest 会依赖 Linux
  解释器，违反 FX ABI 约束。
- guest 内尚无 GCC 构建环境：没有 make/ninja、没有 POSIX shell/autotools，
  GCC 源码本身是 C++，TCC 不能编译 GCC。
- 要做真正的 guest-native GCC，需要先完成 Canadian cross：用宿主交叉
  GCC 构建 Freax 目标的 GCC 编译器、libstdc++ 与 crt，并补齐 GCC 运行时
  依赖；这不是本轮可用 TCC 多对象构建替代的工作。
- 不生成 `tasks/M6.2-DONE`；`tests/level_M6_2.sh` 当前因缺少
  `tests/m6_2.py` 失败。

## M6.3 G++

状态：P1（roadmap §0.9），依赖 M6.2 与 libstdc++，不阻塞 1.0。

## M6.4 Python

状态：1.0 P0（roadmap §0.9）。用宿主 cross/CPython 最小集到 FX ABI，
不依赖 Linux 兼容层。

## M6.5 Java

状态：1.1 P1（roadmap §0.9），不阻塞 1.0。

## 产物与边界

- M6.1 证据：`artifacts/M6/runs/20261122T003841Z-376370`，
  `artifacts/m6-1/20261121T152539Z-309966`。
- 快照：`021-m6`（WIP，不是 LKG）。
- LKG 按用户要求在 M6-DONE 前保持 `020-m5`。
- 未引入 Linux 兼容层、Linux rootfs、Linux 二进制或 Linux syscall shim。
- 需要人工决策：是否允许引入预构建的 x86_64-freax GCC，或接受
  GCC/libstdc++ 的 Canadian cross 长周期移植。
