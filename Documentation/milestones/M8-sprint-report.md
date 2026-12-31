# M8 冲刺报告（发行版 MVP）

日期：2026-11-21
结论：M8-SPRINT PASS，生成 `tasks/M8-SPRINT-DONE`；M8-DONE 未生成。

## 门禁

```text
M8-SPRINT build: PASS
M8-SPRINT check: PASS
M8-SPRINT m8_sprint: PASS
M8-SPRINT: PASS
```

- 证据：`artifacts/M8/runs/20261122T014659Z-461958`，
  `artifacts/m8-sprint/20261121T153818Z-318478`。
- 快照：`022-m8`，`gate_sha256=97911c...8f179`。

## 范围

- `fxpkg2` v2：依赖安装、事务、卸载、升级、签名校验。
- 本地仓库 `/repo-m8`：10 个已签名 FX ABI 包（base、greet 1.0/1.1、
  app、p5-p10），`channel=m8`。
- 安装器：`build/freax-install.img`，MBR + FAT 引导 + ext4 根；
  `init=/mnt/bin/sh` 从 ext4 装载 shell。
- 镜像：`build/freax.iso`，UEFI El Torito，可启动。
- guest 证据：
  - 安装盘：读取 `/mnt/etc/freax-release`；
  - `fxpkg2 --root /mnt --repo /repo-m8 install app`、`install p10`；
  - `/mnt/share/m8-p10.txt` = `p10 1.0.0`；
  - ISO：`repo-info` 显示 `packages=10`，安装 app 并读取文件。
- 宿主检查：10 个包签名校验、无 `ld-linux`/`ld-musl`。

## 边界

- 这是发行版 MVP 子集，不是完整 M8-DONE；200 包、完整仓库/升级策略
  未完成。
- 安装器仍是 MBR，不是 GPT；ext4 根挂载 `/mnt`。
- 不把 M8-SPRINT-DONE 当作 M8-DONE。


## 扩展验证（50 包）

- 新增 `/repo-m8-full`：50 个已签名 FX ABI 包，`FX_MAX_REPO` 提升到 64。
- guest 证据：`artifacts/m8-expanded/20261122T003655Z-374585`。
- `repo-info` 显示 `packages=50`；安装 app、p46，升级 greet 1.1，卸载 greet
  均通过。
- 这是向 M8 全量扩展的下一档，仍不生成 M8-DONE；断电恢复、recovery、
  完整升级/回滚策略尚未完成。
