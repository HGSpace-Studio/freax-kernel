# M7 全量差距

日期：2026-11-21
当前：M7-SPRINT PASS；M7-DONE 未生成。

## 已完成子集

- `fxfsck`：ext4 超级块/组描述符/位图检查，检测 journal inode。
- `ipv6test` + `net/core/ipv6.c`：IPv6/ICMPv6 loopback 报文与校验和。

## P0 缺口

1. ext4 日志回放与崩溃恢复
   - 需要 JBD2 journal 解析、事务重放、orphan 清理、崩溃注入测试。
   - 当前 `fxfsck` 只检测 journal，不重放。
2. IPv6 实际收发
   - 需要 NDP、地址配置、IPv6 路由、UDP/TCP over IPv6、AF_INET6 socket。
   - 当前只有 loopback 报文自测，没有设备收发。
3. AHCI/NVMe
   - 当前只有 ATA PIO 和 virtio-blk；无 AHCI/NVMe 驱动。
   - AHCI 需要 SMP 后 MMIO 映射/TLB shootdown 路径。
4. USB HID
   - 无 USB 控制器/枚举/HID 报告解析。
5. capability/seccomp/ASLR 基线
   - capability/seccomp/restrict 已有；ASLR 需要验证/实现 mmap/stack 随机化。

## 复现

```bash
FREAX_SNAPSHOT_ID=023-m7 bash tests/level_M7_sprint.sh
python3 tests/m7_sprint.py
```

M7 全量门禁尚不生成 M7-DONE；不得把 sprint 结果写成全量。
