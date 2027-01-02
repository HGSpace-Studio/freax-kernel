# M0 门禁报告（历史记录：v0.1.4）

> 历史快照。以下结果和版本只描述 2026-11-20 的本地门禁，不是当前代码的验证结果。

历史记录日期：2026-11-20。基线快照：`000-baseline`。原记录称当时的快照流程不使用 Git；该流程不是当前仓库工作流的建议。

## 1. 已完成

| 门禁 | 证据 | 结果 |
|---|---|---|
| 基线快照 | `freax-snapshots/000-baseline` 409 文件 + SHA256 清单 | PASS |
| 干净构建 | `ninja` 从空 `build/` 重建 | PASS |
| 静态检查 | `ninja check` | 0 error / 0 warning |
| 本地 CI | `artifacts/m0-ci/20261120T114142Z-m0/` | 16/16 PASS |
| ABI v1 冻结 | `Documentation/abi/fx-abi-v1.json` | PASS |
| CSPRNG | RFC 8439 + DRBG + BIOS/UEFI 正反例 | PASS |
| L2-L9 | 本地 CI 各步 | PASS |
| native-apps | 本地 CI | PASS |
| smp-user 4 核 | 本地 CI | PASS |
| L12 | `artifacts/L12/runs/20261120T114808Z-78437/` | PASS |
| L13 | `artifacts/L13/runs/20261120T115215Z-84934/` | PASS |
| 4 核 3600 秒 soak | `samples=2395`，无 panic | PASS |
| L1 非 soak | `worst_us=13`，7 PASS / 1 SKIP | PASS |
| L3-L9 | 15/15、18/18、12/12、5/5、10/10、12/12、37/37 | PASS |
| tty | 10/10 | PASS |

## 2. L10/L13

L10 的历史问题是 TCG 下 1.2 唤醒延迟出现 140 us。本轮非 soak 复测在 KVM 下
`worst_us=13`、`avg_us=0`；随后 L13 内再次复测 `worst_us=1`、`avg_us=0`。
阈值仍为 100 us，未下调。L10 的 4 核 3600 秒 soak 由 L13 触发，结果见
`artifacts/L13/runs/`。

L13 已于 2026-11-20 通过：

```text
L13 L10: PASS
L13 L11: PASS
L13 L12: PASS
L13 policy: PASS
L13 pidns_lifecycle: PASS
L13 random_host: PASS
L13 random_qemu: PASS
L13: PASS scoped L10-L13 gates
```

证据：`artifacts/L13/runs/20261120T115215Z-84934/`。L10 的 4 核 3600 秒
soak：`samples=2395`、`ticks=[3591340,3591368,3591355,3591353]`、无 panic。
L13 运行树 `37e5c484e13cc6571b5c3c42151fa6cb85b26b2530606bdef1798310b907dc20`。

L13 之后只改了测试路径：`ninja test-apps` 和直接运行 native/smp/lowlevel
时显式提供 RDRAND，避免在无 RDRAND 的 QEMU CPU 模型下误判为失败。
内核 ELF 哈希仍为 `17cef0e...`，未重新构建内核。

## 3. 72 小时 soak

脚本与 runbook 已就绪：

```bash
DURATION=259200 CORES=4 bash tests/soak/72h.sh
```

72 小时窗口已在后台启动：`artifacts/soak-72h/20261120T131928Z-119495/`（KVM，4 vCPU，259200 秒）。在完成前：

- `tasks/LAST-KNOWN-GOOD` 标记为 `LOCAL-GATES-PASS; 72H-PENDING`，
  不标记为 M0 全部完成。
- M0 报告“工程项通过，长稳运行中”。

## 4. 剩余差距

- 跨机器逐字节可复现构建未证明。
- 72 小时 soak 运行中，尚未完成。
- 许可证待人类决定，见 `BLOCKED.md`。
- ABI v2（clone/TLS/futex/信号帧）仅完成 RFC。
- Linux 3.18 完整语义仍有差距；CSPRNG 是自研 ChaCha20 DRBG，
  不宣称经过认证。

## 5. 版本

内核与引导器版本均为 0.1.4。
