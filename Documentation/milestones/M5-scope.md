# M5 范围（TCC 与 stage1 自举）

M5 出口：`tests/level_M5.sh` exit 0，并由脚本生成 `tasks/M5-DONE`。

## P0

- TinyCC 源码进入受控第三方目录，记录版本、来源、许可证、补丁集。
- TCC 主机交叉构建为 `x86_64-fx` 原生 ELF，链接 fxlibc，不依赖 Linux
  解释器、Linux rootfs 或 Linux 兼容层。
- 在 Freax guest 内运行 `tcc -v`、`tcc -c`、`tcc -o`，编译并运行
  第一个 FX ABI 程序。
- stage1 bootstrap：在 Freax 内用 TCC 重建至少一个用户态程序，并用
  fxpkg2 打包。
- TCC 多对象构建：两个源文件分别编译、链接并运行。

## 门禁

- `tests/m5_tcc.py`：guest 内 TCC 版本、编译 hello、运行产物。
- `tests/m5_bootstrap.py`：stage1 重建与哈希对比。
- `tests/m5_build.py`：TCC 多对象构建与运行。
- `tests/level_M5.sh` 仅全过时生成 `tasks/M5-DONE`。

## 边界

- TCC 0.9.27 源码取自 Savannah，记录于 `third_party/tcc-0.9.27`。
- `tcc -run` JIT 在当前用户内存权限下不稳定；门禁使用 compile/link/run。
- GNU make/ninja 移植列为 P1，不阻塞 M5 TCC 出口。
