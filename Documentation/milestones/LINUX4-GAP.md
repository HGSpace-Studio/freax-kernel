# Linux 4.x gap

日期：2026-11-24

1.0 按 Linux 3.x 级能力验收；以下是 1.1/2.0 的 4.x 级差距。

| 领域 | Freax 现状 | 4.x 目标 | 优先级 |
|---|---|---|---|
| 文件系统 | ext2 rw + fsck/recovery | ext4 rw + JBD2 replay | P0/1.1 |
| TLS | HTTP 仓库，无 TLS | TLS1.2/1.3、X.509、远端 HTTPS | P0/1.1 |
| 语言运行时 | TCC 默认；CPython 最小集未过 | CPython、GCC/G++、Java | P0/1.1 |
| USB | 只有 PS/2 | xHCI + HID 键鼠 | P0/1.1 |
| IPv6 | 仅有收发骨架 | 邻居发现、SLAAC、TCP6 | P1/1.1 |
| 安全 | KASLR/ASLR 子集、无 SMEP/SMAP/seccomp | SMEP/SMAP、capability、seccomp、audit | P1/1.1 |
| 包生态 | 50 包 | 200 包、签名仓库/远端 | P1/1.1 |
| 桌面 | framebuffer console TUI | 窗口系统、输入法、显卡 | P2/2.0 |
| 存储 | ATA PIO、AHCI QEMU、NVMe QEMU + 大文件 stress | NVMe 真机、热插拔、TRIM | P0/1.1 |
| 电源 | ACPI S5/reset | suspend/resume、thermal | P2 |

## 0.1.6-rc 实际状态（2026-11-25）

- NVMe QEMU：pattern/mount/exec/persist + 4 MiB 文件 + e2fsck PASS；真机未验。
- ext2：修复 double/triple indirect 与 i_blocks 统计；不是 ext4/JBD2。
- USB：xHCI + boot keyboard 在 QEMU 可输入到 fsh；鼠标、真机、热插拔未完成。
- 网络：virtio-net + DHCP；e1000e/r8169 未实现。
- 包：50 个真实 FX ABI 包（39 native app + 10 lib + 1 module）；200 仓库是 197 data + 3 native，明确不冒充 200 应用。
- ISO：UEFI 功能完整；BIOS El Torito 只到 kernel idle，缺 initramfs/用户态，不声称 hybrid。
- 语言/TLS/安全：GCC/G++/Python/Java、TLS、SMEP/SMAP/seccomp 仍未完成。

不因 4.x 目标拖延 0.1.6-rc；差距按本表逐项推进，不伪造 DONE。
