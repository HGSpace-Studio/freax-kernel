# M7 冲刺报告（内核子集）

日期：2026-11-21
结论：M7-SPRINT PASS，生成 `tasks/M7-SPRINT-DONE`；M7-DONE 未生成。

## 门禁

```text
M7-SPRINT build: PASS
M7-SPRINT check: PASS
M7-SPRINT disk: PASS
M7-SPRINT m7_sprint: PASS
M7-SPRINT: PASS
```

- 证据：`artifacts/M7/runs/20261122T014808Z-463613`，
  `artifacts/m7-sprint/20261121T155012Z-329621`。
- 快照：`023-m7`，`gate_sha256=f87f3e...4ccb8`。

## 已完成子集

### ext4 fsck

- 原生 `/bin/fxfsck` 读取 ext4 镜像，校验超级块、块大小、inode/block
  计数、组描述符位图，检测 journal inode。
- 8 MiB ext4 夹具带 journal；guest 输出：
  `fxfsck: clean blocks=8192 inodes=2048 free_blocks=6538 free_inodes=2032 journal=yes groups=1`。
- 非 ext 文件返回 `invalid size` 和非零状态。
- 这是 fsck/journal 检查子集，不是完整 JBD2 replay，也不是可修复的
  生产 fsck。

### IPv6 loopback 基础

- 内核 `net/core/ipv6.c` 构造 40 字节 IPv6 头 + ICMPv6 Echo，
  校验版本、目的 `::1`、payload 长度和伪首部校验和。
- 原生 `/bin/ipv6test` 通过 `FX_ipv6_test` 调用，guest 串口输出
  `ipv6: loopback=PASS`，退出码 0。
- 这是 loopback 报文自测子集，不含 NDP、IPv6 路由、socket AF_INET6。

## 边界

- 三选二完成 ext4 fsck/journal 检查与 IPv6 loopback 基础。
- AHCI/NVMe 未做。
- 不把 M7-SPRINT-DONE 当作 M7-DONE；完整 M7 仍需日志重放、
  IPv6 协议栈和 AHCI/NVMe 设备驱动。
