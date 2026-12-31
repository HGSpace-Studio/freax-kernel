# FX ABI v2 freeze review

> 2026-11-29 后续：ABI 1.3 已在 v2 之上只追加 14 个调用，v2 的 202 个编号/结构不变。
> 当前调用表见 `fx-abi-calls-v3.json`，本文件保留为 ABI 1.2 冻结的历史证据。

更新：2026-11-29。结论：已冻结。FX ABI v2 / ABI 1.2，202 calls，202 dispatch；镜像 172feaa2 全门禁 PASS。

## 机器可查项

| 项目 | 结果 | 证据 |
|---|---|---|
| 调用数 | 202 | `Documentation/abi/fx-abi-calls-v2.json` |
| dispatch | 202/202 | `python3 tools/abi_calls.py --check Documentation/abi/fx-abi-calls-v2.json`；矩阵独立解析 `case` 与 `FREAX_SYS_*` 别名，0 mismatch |
| 调用矩阵 | 202 行 | `Documentation/abi/fx-abi-v2-matrix.md` |
| v1→v2 diff | 常量 +152 ~1，结构 +9，`freax_stat` +7 | `Documentation/abi/fx-abi-v2-diff.md` |
| 结构快照 | ABI 1.2 | `Documentation/abi/fx-abi-v2.json` |

## 本轮镜像证据

镜像 `172feaa2d55383c98ef5c77b43772889617d6dccac6813a3e7dd7623feb7ad11`：

| 门禁 | 结果 |
|---|---|
| c_boot | 4/4 PASS |
| L2/L3/L4/L5 | 15/15、15/15、18/18、12/12 PASS |
| L6/L7/L8/L9 | 5/5、10/10、12/12、37/37 PASS |
| boot_matrix | 6/6 PASS |
| posixabi1..13 | 13/13 PASS |
| ext2_links | PASS，e2fsck=0 |
| tcp_listen | PASS accept/recv/send，hostfwd 45679 |
| strict B | PASS，25 cold + 25 warm，`B-20261129T043948Z-238105`，哈希 172feaa2 |
| strict A | PASS，50 cold + 50 warm，`A-20261129T044136Z-238926`，哈希 172feaa2；persist 读写 PASS |

## 本轮新增证据

- 定时器 bug：`sched_tick` 只在 current 上检查 alarm/itimer，idle 直接返回，导致 pause 中 alarm 不触发；改为遍历 all_tasks 投递 SIGALRM。
- posixabi13：renameat、pause、epoll create/add/wait/del/EEXIST/ENOENT、listen 成功、accept/listen EBADF，PASS。
- `tests/tcp_listen.py`：hostfwd 45679，guest accept/recv/send，PASS。

## 冻结基线

| 产物 | sha256 |
|---|---|
| `Documentation/abi/fx-abi-calls-v2.json` | `86f7f948885d6882e77104c96045f58b5b685c9cbfac9e8f6f2dc376ed7ca7bc` |
| `Documentation/abi/fx-abi-v2.json` | `9ddb3e75bd35c4b3946395c03a6bbdad6b9a7216e4ffec3049e2f9e2206bc44f` |
| `include/uapi/freax/syscall.h` | `f314f2e039abd5dc594300e91b78810da4a79f20449b2014af525533c45998f5` |

## 冻结语义（接受）

- ramfs hardlink 返回 ENOTSUP；ext2 hardlink 真实计数。
- link 到符号链接返回 EPERM（不创建 symlink 硬链接）。
- mlock 家族仅设置 VMA VM_LOCKED，无回收子系统。
- sigqueue/sigtimedwait/rt_sigqueueinfo 仅标量 payload（`status`）。
- seccomp 为 syscall allowlist 包装，不是 BPF。
- exit_group 仅退出单线程组。
- finit_module 受模块策略/能力限制，用户 shell 访问可能返回 EPERM/EINVAL。

## 变更规则

冻结后不得再改编号、结构布局或上述语义；如需变更，升 ABI minor，重跑
`abi_calls --check`、矩阵、diff、posixabi、tcp_listen、ext2_links、strict A/B。
