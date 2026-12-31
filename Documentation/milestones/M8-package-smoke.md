# M8.1 50 包逐包 smoke

日期：2026-11-22
结论：M8.1 PASS，`tests/level_M8_packages.sh` exit 0，生成
`tasks/M8.1-DONE`。

## 覆盖

- 25 个真实应用：cat/chmod/cp/echo/fastfetch/fxbench/fxedit/fxgrep/
  fxhex/fxlogo/fxmon/fxpkg/fxtar/fxtree/greet/head/hello/ls/mkdir/mv/rm/
  sdkhello/stat/tcc/wc。
- 7 个原生工具：as/ld/ar/nm/objdump/strip/fxfsck。
- 7 个基础工具：true/false/pwd/id/basename/dirname/seq。
- 10 个动态库：libbase/libfxmath/libgreet/libtls/libver/libver_a/
  libverreq/libpie_a/librelro/libnested（smoke 为 guest stat）。
- 1 个内核模块：hellomod（guest insmod）。

## 每包流程

`fxpkg2 --repo /repo-m8-real install <pkg>`，随后固定命令运行并检查
退出码/输出；证据 `artifacts/m8-packages/20261122T024813Z-496797`。

## 边界

- 动态库 smoke 是 guest 安装 + stat，不是 dlopen 执行。
- 升级/回滚、断电恢复、recovery 在 M8.2；未生成 M8-DONE。
