# Freax 发行版总路线图

> 从自研内核到自举发行版：目标、境界、开发需求、开发要求与验收测试

| 项 | 内容 |
|---|---|
| 文档版本 | 1.1（执行稿） |
| 日期 | 2026-11-22 |
| 适用基线 | Freax 0.1.4（内核/引导器 0.1.4；FX ABI 1.1） |
| 目标版本 | Freax 1.0 LTS（可自举、可发行、可维护） |
| 参照系 | Linux 3.18（2014-12）能力基线，不是二进制兼容目标 |
| 文档性质 | 规划 + 执行状态；不包含代码变更 |

---

## 0. 一页结论

截至 2026-11-22，Freax 0.1.4 已越过境界一，处于**境界二到境界三之间**：内核、POSIX 用户态、TCC 自举、包管理与 50 包发行版层都已落地；M8.1/M8.3 PASS，M8.2 完整门禁在跑；M7 全量（ASLR/JBD2/AHCI/NVMe/USB HID）刚开始。

终点不是“再写更多内核功能”，而是**境界四“能发行”**：在 Freax 内完成

```text
源码 -> 编辑 -> 构建 -> 测试 -> 打包 -> 签名 -> 仓库 -> 安装 -> 升级 -> 回滚
```

并发布一个外部用户能独立安装、能持续维护的 Freax 1.0。

路线顺序是：**POSIX 核心 → libc 与应用 → TCC 自举 → 包管理与发行版 → 内核广度与安全 → 1.0 硬化**。前四段的大部分已落地；现在补 M7 内核广度与 M8.2 恢复门禁。最难、最容易低估的仍是**工具链自举**和**发行版可靠性**，不是“再写一个功能”。

粗略投入：3 至 5 人核心团队加 Agent 辅助，达到境界四约 **30 至 42 个月、120 至 200 累计人月**；达到境界五约 **39 至 66 个月、300 人月以上**。单人开发按 2 至 3 倍估算。

### 0.5 版本控制：快照模式（GitLab 暂停）

> 当前模式：GitLab 暂不启用，本节的无 Git 快照模式为准；快照用于本地回滚、离线证据和跨机对比。

无 Git 时期的应急方案使用**仓库外的快照目录**，避免被 `scripts/make_check.py` 的 `os.walk(".")` 扫进静态门禁：

```text
/home/happygray110/Code/Freax/          # 源码树
/home/happygray110/Code/freax-snapshots/ # 快照与补丁，不进入源码树
```

| 机制 | 做法 |
|---|---|
| 基线快照 | 开工前把源码树复制到 `freax-snapshots/000-baseline/`，排除 `build/`、`artifacts/`、`freax.img`、`other/`、`.git/` |
| 任务快照 | 每个任务完成后生成 `freax-snapshots/NNN-<task>/`，并记录文件哈希 |
| 补丁 | 用 `diff -ruN` 生成 `freax-snapshots/patches/NNN-<task>.patch`，便于审阅和移植 |
| 会话日志 | 追加写入 `tasks/SESSION-LOG.md`：任务、改动文件、测试、证据、回滚方式 |
| 最后可用点 | 维护 `tasks/LAST-KNOWN-GOOD` 文件，指向最近一次全量门禁通过的快照 |
| 回滚 | 从最近可用快照复制具体文件回来，禁止用 `rm -rf` 整树覆盖 |

快照目录不纳入任何版本控制；每次里程碑结束后用 `tar` 打包归档，并记录 SHA256。等 Git 服务恢复后，再把快照序列导入 Git，不反向依赖。

基线快照命令（`rsync` 不可用时用 `tar` 版本）：

```bash
SRC=/home/happygray110/Code/Freax
SNAP=/home/happygray110/Code/freax-snapshots
mkdir -p "$SNAP/000-baseline" "$SNAP/patches"
rsync -a --exclude build --exclude artifacts --exclude freax.img \
      --exclude other --exclude .git "$SRC/" "$SNAP/000-baseline/"
find "$SNAP/000-baseline" -type f -print0 | sort -z | xargs -0 sha256sum \
      > "$SNAP/000-baseline.sha256"

# tar 回退版本
tar -C "$SRC" --exclude=./build --exclude=./artifacts --exclude=./freax.img \
    --exclude=./other --exclude=./.git -cf - . | tar -C "$SNAP/000-baseline" -xf -
```

任务补丁：

```bash
diff -ruN "$SNAP/000-baseline" "$SNAP/001-<task>" \
     > "$SNAP/patches/001-<task>.patch"
```

### 0.6 稳定性门禁的当前执行口径

72 小时 soak **不再作为阶段阻塞项**。后台有就跑，没有也不等；阶段完成以功能门禁、回归和证据包为准。

| 项 | 当前口径 |
|---|---|
| 阶段稳定性 | 10 分钟 4 核 smoke（内存/FS/网络/调度压力）+ 100 次启动 |
| 72 小时 soak | 后台观察，不阻塞；失败要记录，但不阻止下一阶段 |
| LAST-KNOWN-GOOD | 阶段门禁通过即可更新，备注写 `long-soak pending` |
| 完整长跑 | 留到 1.0 发布前执行 72 小时与 7 天两档 |

报告必须如实写 `long-soak pending`，不得因为取消阻塞就宣称长稳已通过。

### 0.7 GitLab 模式（暂停，暂不启用）

> 当前不启用 GitLab。保留此节供以后切换；不要执行 git 或 push。

| 项 | 规则 |
|---|---|
| 项目 | `hgspace/freax`（私有） |
| 主分支 | `main`，受保护；只在阶段门禁通过后合并 |
| 工作分支 | `auto/<phase>`，例如 `auto/m2` |
| 提交粒度 | 一个已验证子项一个提交；消息用英文，含阶段与测试结果 |
| 标签 | `m0-green`、`m1-done`、`m2-done` 等，指向门禁全绿的提交 |
| 不提交 | `build/`、`artifacts/`、`freax.img`、`freax-snapshots/`、原始日志、密钥 |
| 证据 | 小体积 `summary.json` + `sha256` 可入库；原始串口日志留在 `artifacts/` 或 GitLab Release |
| 迁移 | 当前树作为 baseline 提交到 `auto/m2`；用标签补标 M0/M1，不伪造历史 |
| 认证失败 | 写 `BLOCKED.md`，继续用快照推进，不因远端问题停工 |
| 禁止 | force-push、改写公共历史、把 token/私钥写进仓库、直接向 `main` 推未验收代码 |

迁移顺序：

1. 验证身份与项目可见性；项目为空时先建 baseline，非空时先 fetch，禁止强推。
2. `main` 推入当前树 baseline，打 `v0.1.2-baseline`；再在 `auto/m2` 上提交 M2 WIP。
3. 后续每个子项提交后 push `auto/m2`；M2 门禁全绿后打 `m2-done`，开 MR 合并到 `main`。
4. 合并后把 `LAST-KNOWN-GOOD` 更新为 `m2-done` 对应的 commit，并保留 `long-soak pending` 备注。

### 0.8 无 Linux 兼容层（2026-11-21 决定）

Freax 不包含 Linux 兼容层：不允许 Linux 系统调用翻译、Linux ABI 仿真、glibc-on-Linux 兼容层、Linux rootfs/chroot，也不允许直接运行 Linux 二进制。

| 项 | 口径 |
|---|---|
| 允许 | 第三方源码移植到 FX ABI/fxlibc 后运行：dash、busybox、GNU coreutils、vim、curl、GCC、Python 等 |
| 允许 | 宿主使用第三方工具构建 Freax；它们不进入镜像 |
| 禁止 | guest 内出现 Linux syscall shim、Linux ABI 兼容层、Linux rootfs/chroot |
| 禁止 | 用 Linux 二进制冒充 Freax 原生应用 |
| 内核 | 仍然 100% 自研，不引入 Linux 内核代码 |
| 审计 | 检查 guest 是否加载 Linux 兼容模块、是否存在 Linux syscall 翻译路径、镜像是否混入 Linux rootfs |

对当前阶段的影响：

- M3 的移植应用仍然有效：只要它们链接 fxlibc、调用 FX ABI，而不是走 Linux 兼容层。
- M5/M6 继续用 TCC/GCC/Python 移植，不做自研编译器。
- 每个里程碑增加“无 Linux 兼容层”审计，不要求“0 第三方用户态”。
- M4 的包可以是第三方源码移植包，但必须是为 FX ABI 构建，不能是 Linux 二进制。

### 0.9 GCC/G++ 定位（2026-11-22 决策）

M6.2 Canadian cross 连续 3 个修复回合失败，GCC/G++ 不再作为 1.0 发布门禁：

| 项 | 决策 |
|---|---|
| 1.0 默认 C 编译器 | TCC（已原生落地，guest 内 compile/link/run） |
| GCC/G++ | P1 长期自举项，单独 workstream，不阻塞 M7/M8/1.0 |
| M6.2 | 保留 P1；不引入来源不明预构建；若用预构建，必须仓库内可复现构建 + SBOM + provenance |
| Python/Java | 宿主 cross 构建到 FX ABI，无 Linux 兼容层；Python 和 Java 都作为 1.1 目标，不阻塞 1.0 |
| 1.0 发布门禁 | M7-DONE + M8-DONE + TCC 默认 |
| 1.0 包数量 | 50 个真实 FX ABI 包；200 个留 1.1，签名夹具不算 |
| M6.4 Python | P1，作为 1.1；configure 已通，结构体/宏差异留 1.1 收口 |
| M6.5 JVM | P1，作为 1.1 的 Java Edition，不阻塞 1.0 |
| M6-DONE | 保留为“GCC/G++ 全量”的长期目标，但不是 1.0 条件 |

---

## 1. 定位与边界

### 1.1 我们做的是什么

Freax 是一个**类 Linux 的 x86_64 宏内核**，主打**内核血统 100% 自研**，并围绕它建立**自有 ABI、自有 libc、自有包管理和自有发行版**。

- 架构思想借鉴 Linux：进程与地址空间、VFS、驱动模型、POSIX 语义、/proc 与 /sys。
- 代码不派生自 Linux、BSD、xv6 或任何第三方内核。
- 系统调用使用自有 FX 编号，不采用 Linux 系统调用号。
- Linux 应用采用**源码移植**模式，不承诺二进制兼容。
- 虚拟化优先，真实硬件按受控清单逐步扩展。

一句话：**做“自研内核 + 自有生态”的类 Linux 系统，不做“Linux 兼容发行版”。**

### 1.2 不做什么

- 不做 Linux 二进制兼容作为主线目标。可选兼容层只作为测试与移植辅助，不进入 1.0 承诺。
- 不追求全硬件覆盖。1.0 只承诺虚拟化平台与受控的真实硬件清单。
- 不在 1.0 前支持非 x86 架构；HAL 预留接口，但不上第二架构。
- 不把“能启动”“能编译”“门禁局部通过”当成“能发行”。
- 不用第三方内核代码、闭源二进制或伪装的自研代码充数。

### 1.3 “100% 自研”的口径

“100% 自研”指**内核与系统基础不派生自 Linux**，不是拒绝所有第三方软件。Freax 可以移植第三方源码，但必须编译到 FX ABI/fxlibc 上运行，**不能带 Linux 兼容层**。

| 范围 | 口径 |
|---|---|
| 必须自研 | 内核、引导器、FX ABI、fxlibc、包管理器、安装器、构建系统、系统工具链的胶水层 |
| 允许移植 | GCC、binutils、Python、OpenSSH、curl、vim、GNU coreutils、busybox、dash 等，移植到 FX ABI |
| 移植要求 | 记录上游版本、来源 URL、许可证、补丁集、构建配方；纳入 SBOM |
| 禁止 | Linux 系统调用翻译、Linux ABI 仿真、Linux rootfs/chroot、直接运行 Linux 二进制 |
| 明令禁止 | 复制 Linux/BSD/xv6 内核代码；把 GPL 内核代码混入自研内核；用二进制 blob 冒充自研 |
| 证明方式 | SBOM、来源清单、许可证扫描、代码相似度抽检、发布 provenance |

### 1.4 “Linux 3.x 级”的口径

本文把“Linux 3”理解为 **Linux 3.x 级能力**，以 3.18 为参照。若你指的是某个具体 3.x 小版本，附录 A 的清单可以按同一框架裁剪。

需要区分三个层次，避免自欺：

| 级别 | 含义 | 境界四目标 | 境界五目标 |
|---|---|---|---|
| P0 | 发行版必需：没有它就无法安装、日常使用、维护 | 100% 通过 | 100% 通过 |
| P1 | 主流可用：常见硬件、常见应用、常见运维场景 | ≥ 80% | 100% |
| P2 | 完整对标：全驱动、全文件系统、全架构、桌面栈 | 记录差距 | 按 HCL 记录，不承诺全量 |

衡量标准不是“有没有同名系统调用”，而是**独立测试套件是否通过、真实应用是否可编译运行、故障注入是否可恢复**。

### 1.5 “能自己开发发行版”的完成定义

必须同时满足以下七条，缺一不算：

1. **自举**：在 Freax 内用 Freax 工具链重建内核、用户态和安装镜像，三段式构建哈希一致。
2. **开发**：在 Freax 内完成源码获取（快照或源码包）、编辑、编译、测试、调试、打包。
3. **发行**：生成签名 ISO/IMG、仓库元数据、SBOM、发布说明，且构建可复现。
4. **安装**：在真实硬件或虚拟机中从 ISO 安装到磁盘，多用户启动。
5. **升级与回滚**：N 到 N+1 升级成功，升级中断电可恢复，可回滚到 N。
6. **维护**：有 LTS 维护线、安全响应流程、包维护者流程、回归 CI。
7. **生态**：至少 200 个 FX ABI 包、50 个 FX ABI 应用、5 个硬件型号，外部用户能按文档独立完成安装。

---

## 2. 五重境界

> 以下是规划基线；实际完成状态以第二部分 §10 为准，避免把历史表格当成当前进度。

### 2.1 境界一：能跑（历史基线）

| 项 | 内容 |
|---|---|
| 目标 | 稳定启动、可观测、可回归，形成可信基线 |
| 当前证据 | 2026-11-20 全量测试绿：5/5 启动、ktest 73/73、L2 至 L9 全过、native-apps PASS、4 核 smp-user PASS |
| 当前问题 | 最新全绿建立在 58 个未纳入版本控制的改动上；L10 的 1.2 唤醒延迟有 140µs 超过 100µs 的记录；L13 产物目录为空；当前树没有 72 小时长稳；3600 秒 soak 原始日志未归档 |
| 必须补齐 | 建立源码快照基线与哈希清单；建立 CI；冻结 FX ABI v1；补 72 小时长稳；收口 L10/L13；提供外部复现指南；三台真实硬件启动 |
| 出口判据 | 连续 30 天 CI 绿；72 小时 soak 无 panic、无泄漏、无停核；快照索引与产物哈希齐全；第二个人能从干净宿主机复现；L10/L13 报告逐项 PASS/FAIL |
| 测试 | 现有门禁 + 三台真机 + 72 小时 soak + 100 次断电重启 |
| 预计 | 1 至 2 个月 |

### 2.2 境界二：能装

| 项 | 内容 |
|---|---|
| 目标 | 能安装到磁盘，能作为命令行系统日常使用 |
| 必须补齐 | POSIX 进程/线程/信号/内存/IPC/终端；fxlibc-posix；shell 与 coreutils；包管理 v2；安装器；多用户 |
| 出口判据 | 从 ISO 安装到真实磁盘；50 个 FX ABI 包可安装/卸载；20 个 FX ABI 应用可运行；多用户登录；重启后状态保持；单包升级成功；连续 7 天使用无 panic |
| 测试 | POSIX 子集套件、pjdfstest、fsx、packetdrill、原生 shell 测试、原生 HTTP 客户端测试、终端登录、断电重启 |
| 预计 | 9 至 15 个月 |

### 2.3 境界三：能自举

| 项 | 内容 |
|---|---|
| 目标 | 在 Freax 内开发 Freax，不依赖 Linux 宿主 |
| 必须补齐 | TCC 移植；binutils 与 GCC 移植；make/ninja/cmake；Python；三段式 bootstrap |
| 出口判据 | 在 Freax 内从快照或源码包获取源码，执行 `ninja`、`ninja test` 全绿；内核、用户态、镜像均由 Freax 自身工具链生成；stage2 与 stage3 哈希一致；无网络、无宿主挂载时可重跑 |
| 测试 | 三段式构建哈希；GCC testsuite 子集；Python test 子集；200 次随机重启；工具链自编译 |
| 预计 | 累计 18 至 27 个月 |

### 2.4 境界四：能发行

| 项 | 内容 |
|---|---|
| 目标 | 发布可安装、可升级、可维护的 Freax 1.0 |
| 必须补齐 | 发行版工程；文件系统与网络广度；真实硬件驱动；安全基线；SMP 扩展；发布流程 |
| 出口判据 | 发布 Freax 1.0 CLI/Server ISO；5 个硬件型号安装成功；200 个 FX ABI 包；稳定性按 §0.6；v1.0 到 v1.1 升级并回滚；外部用户按文档独立安装；镜像签名、可复现、附 SBOM；CVE 响应流程可用 |
| 测试 | 全测试矩阵 + 安装/升级/断电 + 安全测试 + 性能基线 + 复现构建 |
| 预计 | 累计 27 至 42 个月 |

### 2.5 境界五：能自养

| 项 | 内容 |
|---|---|
| 目标 | 生态自循环，不靠核心团队单点维护 |
| 必须补齐 | 外部维护者流程；包仓库与构建农场；移植指南；服务器版与桌面版；LTS；安全响应 SLA |
| 出口判据 | 10 名外部贡献者；外部维护者能独立合并包；500 个包；50 个应用；6 个月 LTS 维护；CVE 7 天内出补丁；每年 2 次稳定发布 |
| 测试 | 包维护者沙箱、仓库回滚、发布演练、外部安装统计、长期回归 |
| 预计 | 累计 39 至 66 个月 |

---

## 3. 与 Linux 3.18 的差距

下表的“现状”按 2026-11-20 代码树核对；“目标”指境界四必须达到的水平。

| 子系统 | Linux 3.18 基线 | Freax 现状 | 境界四目标 | 优先级 |
|---|---|---|---|---|
| 系统调用与 POSIX | 约 320 个 x86_64 调用，语义稳定 | 72 个自研编号、54 个分派，POSIX 覆盖不全 | 约 200 至 230 个调用，P0 语义通过独立套件 | P0 |
| 进程与线程 | fork/exec/clone 线程、进程组、会话 | fork/exec/COW 可用，无线程 | clone 线程、TLS、进程组、会话、waitid | P0 |
| futex | 完整 futex、PI、robust list | 无 | 完整等待/唤醒，PI 可选 | P0 |
| 信号 | 实时信号、信号帧、备用栈 | 基础 SIGKILL/SIGSEGV/SIGCHLD，无用户 handler | rt_sigaction/procmask/suspend、sigaltstack、signalfd | P0 |
| 内存 | 文件映射、共享映射、回收、OOM、交换 | 匿名 mmap、COW、缺页、页缓存雏形 | 文件 mmap、MAP_SHARED、msync、mremap、回收、OOM | P0 |
| VFS | dentry/inode 缓存、原子 rename、xattr、ACL | 路径解析、挂载表、基本 inode | 完整缓存、原子 rename、symlink/hardlink、xattr/ACL、inotify | P0 |
| 文件系统 | ext4 日志、XFS、Btrfs、NFS 等 | ext2 读写、ext4 只读、FAT32/ISO9660 只读 | ext4 读写+日志、squashfs、overlayfs、fsck、崩溃一致性 | P0 |
| 块层 | 多队列、IO 调度、NVMe、AHCI | ATA PIO、virtio-blk | AHCI、NVMe、IO 调度、故障注入 | P0 |
| 网络 | IPv4/IPv6、netfilter、netlink、UNIX socket | IPv4 最小集、TCP 停止等待、DHCP/DNS/HTTP、epoll | IPv6、UNIX socket、netlink、最小 netfilter、拥塞控制 | P0 |
| IPC | 管道、FIFO、POSIX/SysV、eventfd/timerfd/signalfd | 管道、基础 socket | POSIX shm/sem/mq、eventfd/timerfd/signalfd、UNIX socket | P0 |
| 安全 | capabilities、seccomp-bpf、LSM、ASLR/KASLR、SMEP/SMAP | uid/gid、审计、1 个 capability、syscall 白名单、模块签名 | 20+ capability、seccomp-bpf、LSM hook、ASLR/KASLR、SMEP/SMAP | P0 |
| 调度与 SMP | CFS+RT、负载均衡、CPU 亲和、cgroup | vruntime 简易公平、per-CPU、4 至 8 核、跨核唤醒有已知风险 | 负载均衡、亲和、RT、cgroup v1 子集、64 核 | P0 |
| 模块 | 依赖、引用计数、签名、W^X、卸载安全 | ET_REL 加载、P-384 签名、受限卸载 | 依赖管理、引用计数、W^X、通用卸载 | P1 |
| 追踪调试 | ftrace、perf、kprobes、sysrq、coredump | printk、irqsoff、lockdep、trace 环 | ftrace 子集、perf 计数、sysrq、coredump | P1 |
| 电源与 ACPI | S3/S5、cpufreq、热管理 | S5 关机、reset | S3/S5、电池、温度、cpufreq 可选 | P1 |
| 驱动与硬件 | 数千驱动 | 个位数真实设备驱动 | AHCI/NVMe、USB HID/存储、e1000e/r8169、virtio 全系、ACPI | P0/P1 |
| 用户态与工具链 | glibc/musl、GCC、Python、Java | 400 行 fxlibc，无自举工具链 | fxlibc-posix、TCC、GCC、G++、Python、JVM（全部移植到 FX ABI，无 Linux 兼容层） | P0 |
| 发行版工程 | 各发行版自行实现 | 无 | 包格式、仓库、安装器、升级、回滚、签名、SBOM | P0 |

---

## 4. 里程碑与排期

以下月份为“从 2026-12 起算”的日历月，阶段可重叠。出口门禁不可跳过。

| 里程碑 | 时间 | 工作流 | 交付物 | 出口门禁 |
|---|---|---|---|---|
| M0 基线冻结 | 0 至 2 月 | 工程 | 源码快照基线；CI；ABI v1 冻结；复现指南 | 30 天 CI 绿；第二人复现；72h soak |
| M1 POSIX 进程 | 2 至 7 月 | 内核 | clone 线程、TLS、futex、进程组/会话、waitid | POSIX 进程套件通过；pthread 测试通过 |
| M2 内存与 IPC | 4 至 10 月 | 内核 | 文件 mmap、共享映射、msync、UNIX socket、eventfd/timerfd/signalfd、POSIX shm/sem | fsx、mmap 测试、IPC 套件通过 |
| M3 libc 与应用 | 6 至 12 月 | 用户态 | fxlibc-posix、dash、busybox、coreutils、vim、curl（全部移植到 FX ABI） | 20 个 FX ABI 应用可运行；无 Linux 兼容层 |
| M4 包管理与安装器 | 9 至 15 月 | 发行 | fxpkg v2、FX ABI 包仓库、依赖求解、安装器、镜像生成 | 真机安装；50 个 FX ABI 包；单包升级 |
| M5 TCC 自举 | 12 至 20 月 | 工具链 | TCC、make、ninja、stage1 bootstrap | 在 Freax 内重建用户态 |
| M6 GCC/G++/Python/Java | 16 至 26 月 | 工具链 | binutils、GCC、G++、libstdc++ 子集、Python、JVM（JamVM/Zero）；全部移植到 FX ABI | M6.1 至 M6.5 子门禁全过；M6-DONE |
| M7 内核广度 | 20 至 30 月 | 内核 | ext4 日志、squashfs、overlayfs、IPv6、AHCI/NVMe、USB HID、安全基线 | 附录 A 的 P0 项 100% |
| M8 发行版工程 | 26 至 34 月 | 发行 | 构建农场、签名、仓库、升级/回滚、恢复环境、SBOM | 端到端发布演练 |
| M9 Freax 1.0 | 34 至 42 月 | 全线 | 1.0 ISO、5 机型、200 包、文档、LTS 维护线 | 1.0 发布检查表全过 |

**关键路径**：POSIX 线程与 futex → fxlibc-posix → TCC → GCC → 自举构建 → 包管理与安装器 → 发行版工程 → 1.0。

**并行轨道**：安全基线、驱动与硬件、测试基础设施从 M1 起持续投入，不等到 M7 才开始。

### 4.1 里程碑完成后的自主规划

每个 `M*-DONE` 出现后不等待人类确认，按以下流程继续：

1. 复验门禁：必须由对应脚本生成；重跑一次确认 exit 0，否则回修。
2. 更新 LKG、SESSION-LOG 与 HANDOFF。
3. 写下一阶段的 scope、gate、report 骨架，冻结 P0/P1；立即开工。
4. 与路线图冲突时写 plan-review，不得静默降级；P0 只能加强，削弱 P0 必须 `HARD-BLOCK.md`。
5. `M9-DONE` 后写 `POST-1.0-PLAN.md`：1.1/2.0 的三个方向、成本、风险、推荐；选一个与现有原则一致且可验证的方向，创建 `NEXT-PHASE` 与 gate，继续。
6. 只有以下情况停：`STOP-LOOP`、`HARD-BLOCK.md`（许可证、商业模式、换架构、桌面发行版、硬件采购、对外发布）、或 POST-1.0 计划完成后的 `ALL-DONE`。
7. 禁止：降阈值、删 P0、引入 Linux 兼容层、使用来源不明二进制、删除快照、改写历史。

### 4.2 1.0 子门禁

1.0 不再用一个笼统的 M7-DONE/M8-DONE 吞掉所有工作，拆成可独立验收的子门禁：

| 子门禁 | 内容 | DONE 条件 |
|---|---|---|
| M8.1 包基线 | 50 个真实 FX ABI 包；逐包 guest 安装 + 固定命令运行 | 每包输出/退出码匹配；测试夹具不算 |
| M8.2 恢复与回滚 | 包 DB 原子写/fsync、断电注入、升级/回滚、recovery 环境 | 断电后可恢复；可回滚；救援可用 |
| M8.3 可复现镜像 | 两次构建同哈希、签名仓库、SBOM | 哈希一致；审计通过 |
| M7.1 ASLR | 用户空间 mmap/stack/PIE 随机化 | 多次运行地址变化；熵源说明 |
| M7.2 JBD2 | ext4 日志回放与崩溃恢复 | 1.1；1.0 用 ext2 + fsck recovery |
| M7.3 AHCI/NVMe | 真实块设备驱动 | QEMU + 至少一台真机读写与 rootfs 启动 |
| M7.4 USB HID | xHCI + HID 键盘/鼠标 | QEMU + 至少一台真机 USB 键盘 |
| M7.5 显示自适应 | 固件分辨率识别、字体缩放、TUI 布局 | 多分辨率 + 至少两台真机；不死写 1024x768 |
| M7.6 实体机准备 | HCL、诊断、安装、recovery、burn-in | 至少 3 台真机；串口/截图证据；无真机则 HARD-BLOCK |
| M7.7 空壳审计 | stub、空实现、假成功、固定值、只 grep 的测试 | 关键路径 0 未记录空壳；修复有回归 |

M7-DONE = M7.1 + M7.3 + M7.4 + M7.5 + M7.6 + M7.7；M7.2 JBD2 放 1.1。M8-DONE = M8.1 至 M8.3 全过；1.0 = M7-DONE + M8-DONE + TCC。IPv6 实际收发是 P1，不阻塞 1.0。

---

## 5. 开发需求

### 5.1 内核能力需求

**进程与线程**

- clone 语义：进程/线程、共享地址空间、共享文件表、TLS。
- 线程库支撑：futex 等待/唤醒、robust list、clear_child_tid、线程退出清理。
- 进程组、会话、控制终端、waitid、僵尸回收、孤儿回收。
- coredump 与调试接口。

**信号**

- rt_sigaction、rt_sigprocmask、rt_sigreturn、sigaltstack、signalfd。
- 信号帧正确恢复寄存器与 FPU 状态。
- SIGCHLD、SIGINT、SIGSEGV、SIGPIPE 的真实投递与默认动作。

**内存**

- 文件映射、MAP_SHARED/MAP_PRIVATE、msync、mremap、madvise、mincore。
- 页缓存回写、回收、OOM killer；交换作为可选。
- ASLR 用户空间随机化。
- KASAN 等价物、slab 调试、页毒化、泄漏检测。

**VFS 与文件系统**

- dentry/inode 缓存、原子 rename、symlink/hardlink、xattr、ACL。
- inotify/fanotify、fsync/fdatasync、配额。
- ext4 读写与日志、崩溃一致性、fsck 兼容。
- squashfs（Live 介质）、overlayfs（只读根与回滚）、tmpfs、procfs、sysfs、devtmpfs。

**网络**

- IPv6、UNIX domain socket、netlink、最小 netfilter（过滤与 NAT）。
- TCP 完整状态机、重传、拥塞控制（Reno/NewReno 起步）、SACK 可选。
- 路由、VLAN、socket 选项、epoll/poll/select。
- 网络故障注入与抓包接口。

**IPC**

- 管道、FIFO、POSIX 共享内存/信号量/消息队列、eventfd、timerfd、signalfd。
- UNIX socket 的流式与数据报语义。

**调度与 SMP**

- 公平调度 + 实时类、nice、CPU 亲和、负载均衡。
- cgroup v1 子集：cpu、memory、pids、io（后期）。
- 64 核启动、IPI、TLB shootdown、per-CPU、RCU、lockdep。
- CPU 热插拔作为 P2。

**安全**

- 20 个以上 capability，默认最小权限。
- seccomp-bpf（KILL/ERRNO/TRACE/ALLOW），syscall 白名单只是过渡。
- LSM hook、审计、keyring、用户命名空间可选。
- ASLR、KASLR、SMEP、SMAP、W^X、栈保护、模块签名、包签名。
- 安全默认值：无 root 空密码、无默认远程登录、无未签名模块。

**驱动与硬件**

- 块：AHCI、NVMe、virtio-blk。
- 网络：virtio-net、e1000e、r8169。
- 输入：PS/2、USB HID。
- 存储：USB 大容量存储。
- 显示：framebuffer、simpledrm、virtio-gpu（基础模式）。
- 总线与电源：PCIe、ACPI、RTC、HPET、串口。
- 音频、Wi-Fi、GPU 加速列为 P2。

**模块与追踪**

- 模块依赖、引用计数、W^X、签名、卸载安全。
- ftrace 子集、perf 计数、sysrq、coredump、GDB stub。

### 5.2 ABI 需求

- 冻结 FX ABI v2：编号、结构布局、错误码、时间类型、对齐规则。
- 语义版本：主版本不兼容变更必须走弃用周期。
- 每个调用具备成功、失败、越界、并发、权限五类测试。
- ABI diff 工具：结构体大小、偏移、编号变更必须显式确认。
- 可选兼容层：不进入默认镜像，1.0 不承诺；只作为外部实验。

### 5.3 用户态与工具链需求

- fxlibc-posix：stdio、malloc/free、locale 最小集、getopt、regex、DNS、pthread、TLS、dlopen、数学库。
- 动态链接器：PIE、RELRO、符号版本。
- 基础应用：dash 或 mksh、busybox、GNU coreutils 子集、sed/awk/grep、vim/nano、curl/wget；全部移植到 FX ABI。
- 开发工具：TCC、binutils、GCC、G++、libstdc++ 子集、make、ninja、cmake、Python、JVM（JamVM/Zero）；全部移植到 FX ABI；Git 可选。
- 移植工具包：头文件、pkg-config、交叉工具链、构建配方、移植指南；禁止 Linux 兼容层。

### 5.4 发行版工程需求

- 包格式：清单、依赖、版本、脚本、触发器、签名、校验和；只接受 FX ABI 包，Linux 二进制一律拒绝。
- 仓库：索引、镜像、稳定/测试双通道、回滚；默认仓库只收 FX ABI 包，禁止 Linux rootfs。
- 依赖求解：版本约束、冲突检测、事务式安装/卸载。
- 安装器：GPT/MBR、ext4 根分区、引导器安装、用户创建、网络配置。
- 升级：N 到 N+1、断电恢复、A/B 或快照回滚。
- 恢复环境：救援 shell、fsck、重装引导器。
- 构建：源码包、二进制包、构建农场、可复现构建、SBOM、provenance。
- 发布：签名密钥、发布说明、CVE 基线、镜像与仓库同步。

### 5.5 安全工程需求

- 威胁模型：本地用户、恶意应用、恶意模块、网络攻击、供应链。
- 多用户认证、原生远程登录、防火墙、审计、沙箱。
- 签名链：包签名、模块签名、发布签名；密钥轮换与吊销作为 P1。
- 安全开发生命周期：设计评审、代码评审、静态分析、模糊测试、外部审计。
- 漏洞响应：私密报告、修复、披露、补丁包、CVE 记录。

### 5.6 硬件支持策略

| 层级 | 范围 | 承诺 |
|---|---|---|
| Tier A | QEMU/KVM、virtio 全系 | 1.0 必须全绿 |
| Tier B | 2015 至 2020 年主流 x86_64 笔记本/台式机 | 3 至 5 个型号，安装与日常使用 |
| Tier C | 服务器 | 1 个型号，长时间 soak |
| Tier D | 新硬件、Wi-Fi、GPU 加速、音频 | 记录差距，不承诺 |

发布硬件兼容清单（HCL），每个型号记录启动、磁盘、网络、输入、显示、电源状态。

---

## 6. 开发要求

### 6.1 代码与流程要求

- 内核使用 freestanding C，不链接 libc，不使用内核浮点。
- 编译零警告，`-Werror` 作为默认门禁。
- 关键不变量使用 `_Static_assert` 固定：结构布局、栈大小、ABI 偏移。
- 锁序、分配失败路径、原子上下文、uaccess 边界必须有文档或契约注释。
- 每个 PR 必须有：目的、影响面、测试证据、回滚方式。
- 双人评审；核心子系统至少一名非作者评审。
- 不直接改动基线快照；发布线与 LTS 维护线分离（用快照序列或发布目录管理）。
- 设计变更先写 RFC，ABI 变更先写兼容性影响。
- 每个版本有 changelog、已知问题、升级说明。

### 6.2 质量门禁

| 编号 | 门禁 | 判据 |
|---|---|---|
| Q0 | 构建 | 零警告、零错误，三台机器构建成功 |
| Q1 | 静态分析 | clang analyzer、cppcheck、Semgrep 无高危 |
| Q2 | 锁与并发 | lockdep 在全矩阵无告警 |
| Q3 | 内存安全 | KASAN/UBSAN 等价物在矩阵内干净 |
| Q4 | 模糊测试 | 每个解析器 24 小时无崩溃 |
| Q5 | 长稳 | 72 小时 soak 无 panic、无泄漏、无停核 |
| Q6 | 覆盖率 | 关键路径 ≥ 80%，整体 ≥ 60% |
| Q7 | 性能 | 相对基线回退不超过 10% |
| Q8 | 可复现 | 三台机器构建产物哈希一致 |
| Q9 | 安全基线 | ASLR/KASLR、SMEP/SMAP、W^X、签名全部启用 |
| Q10 | ABI | 无未声明变更，diff 审查通过 |
| Q11 | 文档 | 安装、升级、移植、ABI 文档同步更新 |
| Q12 | 供应链 | SBOM、来源、许可证、补丁集完整 |

### 6.3 性能预算

以下为 1.0 目标，测试环境为 KVM + virtio，记录时必须带环境信息：

- 启动到 shell：5 秒以内。
- 空系统调用往返：1 微秒量级。
- 上下文切换：5 微秒量级。
- virtio 网络 TCP 吞吐：不低于同环境 Linux 的 70%。
- ext4 顺序读写：不低于同环境 Linux 的 70%。
- 内核构建时间：相对基线回退不超过 10%。

性能不是第一优先，但**回退必须可见**。

### 6.4 文档要求

- 每个子系统一份设计文档，包含不变量、锁序、失败路径。
- 每个门禁一份可复现实验说明。
- 一份移植指南，覆盖从 Linux 应用源码到 Freax 包的流程。
- 一份 ABI 参考，自动从 uapi 头生成。
- 一份发布检查表，发布前逐项签字。

### 6.5 许可证与供应链

当前“自持版权，允许商用与修改”的表述不适合建立生态。必须在 M0 前做出决定：

- 选择 OSI 认可许可证，或明确双许可与商业条款。
- 明确内核、libc、工具、应用的许可证边界。
- 每个发布物附 SBOM 与来源声明。
- 第三方代码必须保留上游许可证与版权声明。

---

## 7. 测试体系

### 7.1 测试金字塔

| 层级 | 内容 | 频率 |
|---|---|---|
| 单元 | 内核 ktest、libc 单元、包管理器求解器 | 每次任务 |
| 集成 | QEMU 启动、驱动、文件系统、网络 | 每日 |
| 系统 | 安装、升级、回滚、多用户、SSH | 每夜 |
| 一致性 | POSIX 套件、文件系统套件、网络套件 | 每周 |
| 模糊 | 系统调用、ELF、ext4 镜像、TCP 包、包格式 | 持续 |
| 长稳 | 72 小时、7 天、30 天 | 每里程碑 |
| 现场 | 真实硬件、外部用户安装 | 每版本 |

### 7.2 测试矩阵

| 维度 | 取值 |
|---|---|
| 固件 | BIOS、UEFI |
| 加速器 | TCG、KVM |
| CPU | 1、4、8、16、64 vCPU |
| 内存 | 512M、2G、8G、32G |
| 磁盘 | IDE、AHCI、NVMe、virtio-blk |
| 网络 | 无网、virtio-net、e1000e、r8169 |
| 文件系统 | ext2、ext4、FAT32、ISO9660、squashfs、overlayfs |
| 安全 | 关闭/开启 ASLR、SMEP/SMAP、seccomp、签名 |
| 故障 | 分配失败、IO 错误、设备拔出、断电、时钟跳变 |

### 7.3 独立基准与差分测试

自测容易把自己的 bug 当成正确语义。必须引入外部 oracle：

- POSIX：Open POSIX Test Suite 子集、pjdfstest、fsx；外部套件只在宿主侧作对照，不进入 Freax 默认镜像。
- 网络：packetdrill、iperf3、原生 HTTP 客户端测试、TAHI IPv6 子集。
- 文件系统：e2fsck、debugfs、xfstests 子集、崩溃一致性测试。
- 应用：dash/busybox/coreutils 自带测试、Python test 子集、GCC testsuite 子集、OpenSSH regress；全部在 FX ABI 上运行。
- 差分：同一段 POSIX 测试程序在 Linux 宿主与 Freax 上运行，比较可观察语义；不比较系统调用号。
- 安全：签名篡改、权限提升、越界、竞态、资源耗尽。
- 性能：同一 QEMU 环境与同版本 Linux 对比，记录比值。
- 镜像审计：检查默认镜像里没有 Linux rootfs、Linux 二进制、Linux 兼容层；FX ABI 移植包允许。

### 7.4 各境界验收清单

**境界一**

- [ ] 当前树建立基线快照与哈希清单
- [ ] CI 连续 30 天绿
- [ ] 72 小时 soak 通过
- [ ] L10 与 L13 报告齐全，失败项有结论
- [ ] 第二人从干净宿主机复现
- [ ] 三台真实硬件启动

**境界二**

- [ ] 从 ISO 安装到真实磁盘
- [ ] 多用户登录与权限隔离
- [ ] 50 个 FX ABI 包安装/卸载
- [ ] 20 个 FX ABI 应用运行
- [ ] 单包升级
- [ ] 7 天使用无 panic
- [ ] 断电重启 100 次

**境界三**

- [ ] 在 Freax 内重建内核与用户态
- [ ] 三段式构建哈希一致
- [ ] 无宿主挂载、无网络时可重跑
- [ ] GCC testsuite 子集通过
- [ ] Python test 子集通过
- [ ] 无 Linux 兼容层审计通过
- [ ] 能从快照或源码包获取源码并重建

**境界四**

- [ ] 1.0 ISO 发布并签名
- [ ] 5 个硬件型号安装成功
- [ ] 200 个 FX ABI 包、50 个 FX ABI 应用
- [ ] 7 天 soak
- [ ] 升级与回滚
- [ ] 断电升级恢复
- [ ] SBOM 与可复现构建
- [ ] 外部用户独立安装
- [ ] CVE 流程演练

**境界五**

- [ ] 10 名外部贡献者
- [ ] 外部维护者独立合并包
- [ ] 500 个包
- [ ] 6 个月 LTS
- [ ] CVE 7 天内补丁
- [ ] 每年 2 次稳定发布
- [ ] 桌面版或服务器版至少一个成型

### 7.5 证据规范

每次门禁必须产出不可篡改的证据包：

```text
artifacts/<gate>/<run-id>/
  meta.json        环境、命令、版本、快照 ID（无 Git）、时间
  serial.log       原始串口输出
  exitcode         进程退出码
  summary.json     逐项 PASS/FAIL/SKIP
  sha256.txt       产物哈希
```

规则：

- 没有原始日志的 PASS 不算 PASS。
- SKIP 必须有对应 issue 编号与期限。
- 重试必须产生新的 run-id，不能覆盖旧证据。
- 抖动视为失败，先定位再重跑。
- 门禁阈值不得为了让版本通过而下调。
- 发布产物的哈希、签名、SBOM 一并归档。

### 7.6 测试工具清单

| 工具 | 用途 | 备注 |
|---|---|---|
| QEMU/KVM | 虚拟化矩阵 | 主力环境 |
| ktest | 内核单元 | 现有体系扩展 |
| Open POSIX Test Suite | POSIX 语义 | 需移植到 fxlibc |
| LTP 子集 | 系统调用语义 | 通过兼容层或移植，不作为 ABI 承诺 |
| pjdfstest | 文件系统语义 | 移植 |
| fsx | 文件系统压力 | 移植 |
| packetdrill | TCP 状态机 | 移植 |
| TAHI | IPv6 一致性 | P1 |
| syzkaller 风格模糊器 | 系统调用模糊 | 自研或改造 |
| libFuzzer/AFL++ | 解析器模糊 | ELF/ext4/包格式 |
| fio | 块层性能 | 基准 |
| netperf/iperf3 | 网络性能 | 基准 |
| hackbench | 调度压力 | 基准 |
| e2fsck/debugfs | 文件系统校验 | 宿主机与 guest |
| GDB | 内核调试 | 现有 |
| 串口/截图 | 证据 | 现有 |

---

## 8. 资源、风险与决策点

### 8.1 团队配置

| 角色 | 人数 | 职责 |
|---|---|---|
| 架构/技术负责人 | 1 | ABI、架构、评审、路线 |
| 内核工程师 | 2 至 3 | 进程、内存、FS、网络、驱动、安全 |
| 用户态/工具链 | 1 至 2 | libc、TCC、GCC、应用移植 |
| 发行版/发布 | 1 | 包管理、安装器、仓库、发布 |
| QA/安全 | 0.5 至 1 | 测试体系、模糊、审计 |

Agent 可用于编码、测试生成、文档和回归分析，但不能替代架构评审与安全判断。

### 8.2 投入估算

| 境界 | 日历月 | 累计人月 | 主要不确定性 |
|---|---|---|---|
| 一 | 1 至 2 | 3 至 6 | L10/L13 收口 |
| 二 | 9 至 15 | 40 至 70 | POSIX 与 libc 工作量 |
| 三 | 18 至 27 | 80 至 120 | GCC 自举 |
| 四 | 27 至 42 | 120 至 200 | 驱动与发行版工程 |
| 五 | 39 至 66 | 300 以上 | 生态与外部维护者 |

### 8.3 风险表

| 风险 | 概率 | 影响 | 缓解 |
|---|---|---|---|
| GCC 自举超期 | 高 | 高 | TCC 先行；GCC 交叉到原生分步；TinyCC 保留为默认 cc |
| 驱动范围失控 | 高 | 高 | HCL；虚拟化优先；只承诺 Tier B |
| 安全债累积 | 高 | 高 | 安全门禁前移；外部审计；持续模糊 |
| 测试自证 | 中 | 高 | 独立套件、差分测试、外部复现 |
| ABI 反复 | 中 | 中 | v2 冻结；弃用周期；diff 门禁 |
| 单点维护 | 高 | 高 | 文档、CI、双人评审、外部贡献者 |
| 桌面范围膨胀 | 中 | 中 | 1.0 只做 CLI/Server，桌面单独版本 |
| 许可证不清 | 中 | 中 | M0 前决定；SBOM |
| 硬件兼容长尾 | 高 | 中 | 明确 HCL，不承诺全量 |

### 8.4 需要拍板的决策点

1. **许可证**：继续自持版权，还是采用 OSI 许可证或双许可。生态建设需要明确答案。
2. **Linux 兼容层**：是否作为可选支线，仅用于测试与移植辅助。建议做，但不进 1.0 承诺。
3. **发行模式**：滚动更新还是固定版本。建议稳定/测试双通道，LTS 两年。
4. **桌面**：1.0 是否包含图形桌面。建议只做 CLI/Server，桌面放 2.0。
5. **架构**：1.0 前是否支持 x86 以外。建议不做，HAL 预留。
6. **硬件承诺**：1.0 的 HCL 具体型号。

---

## 9. 未来 30 / 90 / 180 天

### 9.1 30 天

- 对当前 58 个未纳入版本控制的改动做整体基线快照，记录文件清单与哈希。
- 建 CI：构建、启动、ktest、L2 至 L9、10 分钟 smoke + 100 次启动。
- 收口 L10 与 L13：失败项给结论，空产物补齐。
- 冻结 FX ABI v1，发布 ABI 参考。
- 写外部复现指南，找第二个人从零复现一次。

### 9.2 90 天

- 实现 clone 线程、TLS、futex、rt 信号、文件 mmap、UNIX socket。
- fxlibc 增加 malloc/free、stdio、pthread、dlopen。
- 移植 dash 与 busybox，跑通 20 个基础命令；全部链接 fxlibc、走 FX ABI。
- 设计 fxpkg v2 与包格式 RFC。
- 安装器原型：QEMU 中从 ISO 装到磁盘。

### 9.3 180 天

- TCC 移植完成，在 Freax 内编译并运行第一个 FX ABI 程序。
- stage1 bootstrap：在 Freax 内重建用户态。
- 50 个 FX ABI 包、3 个真实硬件型号。
- 第一位外部测试者完成安装。
- 7 天 soak 与升级/回滚原型。

---

## 附录 A：Linux 3.18 能力清单（发行版必需子集）

状态按 2026-11-20 代码树核对：“已具备”“部分”“缺失”。

| 能力 | 级别 | Linux 3.18 基线 | Freax 现状 | 境界四目标 |
|---|---|---|---|---|
| 进程 fork/exec/wait | P0 | 完整 | 已具备 | 语义完整、waitid |
| 线程 clone/TLS | P0 | 完整 | 缺失 | 完整 pthread |
| futex | P0 | 完整 | 缺失 | 等待/唤醒，PI 可选 |
| 信号帧与备用栈 | P0 | 完整 | 部分 | rt 信号、sigaltstack |
| 文件 mmap/共享映射 | P0 | 完整 | 部分（仅匿名） | 文件映射、MAP_SHARED |
| 页缓存回写与回收 | P0 | 完整 | 部分 | 回写、回收、OOM |
| VFS dentry/inode 缓存 | P0 | 完整 | 部分 | 完整缓存 |
| ext4 读写与日志 | P0 | 完整 | 部分（ext2 读写） | ext4 日志与崩溃一致性 |
| squashfs/overlayfs | P0 | 完整 | 缺失 | Live 与回滚 |
| fsync 与配额 | P1 | 完整 | 部分 | 完整 |
| UNIX domain socket | P0 | 完整 | 缺失 | 流式与数据报 |
| IPv4 | P0 | 完整 | 部分 | 路由、分片、选项 |
| IPv6 | P1 | 完整 | 缺失 | 基础双栈 |
| TCP 拥塞控制 | P0 | 完整 | 部分（停止等待） | Reno/NewReno |
| netfilter | P1 | 完整 | 缺失 | 过滤与 NAT 子集 |
| netlink | P1 | 完整 | 缺失 | 基础 |
| epoll/poll/select | P0 | 完整 | 部分 | 完整语义 |
| PTY/termios | P0 | 完整 | 部分 | SSH/tmux 可用 |
| 动态链接与 PIE | P0 | 完整 | 部分 | ASLR、RELRO、符号版本 |
| pthread libc | P0 | 完整 | 缺失 | 完整 |
| 多用户认证 | P0 | 完整 | 部分（uid/gid） | 登录、SSH |
| capabilities | P0 | 数十个 | 1 个 | 20 个以上 |
| seccomp-bpf | P0 | 完整 | 缺失 | KILL/ERRNO/TRACE/ALLOW |
| LSM hook | P1 | 完整 | 缺失 | 最小策略 |
| ASLR/KASLR | P0 | 完整 | 缺失 | 用户与内核随机化 |
| SMEP/SMAP | P0 | 完整 | 缺失（仅检测） | 启用 |
| 模块签名与 W^X | P0 | 完整 | 部分（签名已有） | 依赖、引用、W^X、卸载 |
| cgroup v1 子集 | P1 | 完整 | 部分（内存/CPU） | cpu/mem/pids |
| namespace | P1 | 完整 | 部分（pid/mnt） | 用户/网络可选 |
| SMP 负载均衡 | P0 | 完整 | 部分 | 亲和、均衡、64 核 |
| AHCI/NVMe | P0 | 完整 | 部分（ATA PIO） | 完整 |
| USB HID/存储 | P0 | 完整 | 缺失 | 基础 |
| ACPI 电源 | P1 | 完整 | 部分（S5） | S3/S5、电池 |
| 网络驱动 | P1 | 数千 | 部分（virtio） | e1000e/r8169 |
| ftrace/perf/sysrq | P1 | 完整 | 部分 | 基础可用 |
| 包管理与安装器 | P0 | 发行版实现 | 缺失 | 完整 |
| 升级与回滚 | P0 | 发行版实现 | 缺失 | 完整 |
| 可复现构建与 SBOM | P0 | 发行版实现 | 缺失 | 完整 |
| 硬件兼容清单 | P0 | 发行版维护 | 缺失 | 5 型号 |

---

## 附录 B：目标系统调用分组

数量是规划目标，不是虚荣指标；语义正确优先于数量。

| 分组 | 目标数量 | 代表调用 |
|---|---|---|
| 进程与线程 | 45 | clone、execve、exit、wait4、getpid、set_tid_address、futex、sched_*、prctl |
| 文件与目录 | 60 | openat、statx、readlinkat、renameat2、unlinkat、mkdirat、getdents64、fsync、fchmodat、fchownat、utimensat、linkat、symlinkat、inotify_* |
| 内存 | 20 | mmap、munmap、mprotect、mremap、msync、madvise、brk、mincore、mlock、memfd_create |
| IPC | 25 | pipe2、socketpair、shm_*、sem_*、mq_*、eventfd2、timerfd_*、signalfd4、epoll_* |
| 网络 | 35 | socket、bind、connect、listen、accept4、sendmsg、recvmsg、shutdown、getsockopt、setsockopt |
| 时间 | 15 | clock_gettime、clock_nanosleep、nanosleep、gettimeofday、timer_create |
| 安全 | 12 | capget/capset、seccomp、keyctl、audit、prctl |
| 系统 | 30 | uname、sysinfo、reboot、mount、umount2、statfs、syslog、ptrace（可选） |

---

## 附录 C：发行版发布检查表

- [ ] 源码冻结，版本号与快照索引一致
- [ ] ABI diff 审查通过
- [ ] 从干净环境构建成功
- [ ] 三台机器构建哈希一致
- [ ] 全测试矩阵通过
- [ ] 24 小时连续运行 + 100 次启动；72 小时长跑可选，不作为阻塞
- [ ] 安全扫描与模糊测试通过
- [ ] SBOM、许可证、来源清单齐全
- [ ] 安装器在 5 个型号验证
- [ ] 升级与回滚验证
- [ ] 断电升级恢复验证
- [ ] 镜像与包仓库签名
- [ ] 发布说明、已知问题、升级说明
- [ ] CVE 基线扫描
- [ ] 恢复镜像可用
- [ ] 镜像同步到镜像站
- [ ] 发布后监控与回滚预案

---

## 附录 D：术语

| 术语 | 含义 |
|---|---|
| FX ABI | Freax 自有系统调用与二进制契约 |
| fxlibc | Freax 自有 C 库 |
| fxpkg | Freax 包管理器 |
| 自举 | 用 Freax 自身工具链构建 Freax |
| 境界 | 本文定义的五级能力阶梯 |
| P0/P1/P2 | 发行版必需/主流可用/完整对标 |
| HCL | 硬件兼容清单 |
| SBOM | 软件物料清单 |
| 可复现构建 | 不同机器、路径、时间构建出相同哈希 |
| 差分测试 | 同一程序在 Freax 与 Linux 上比较可观察语义 |

---

# 第二部分：执行状态与 1.0 / 1.1 / 2.0 路线（2026-11-22）

## 10. 实际状态快照

### 10.1 版本与基线

| 项 | 当前值 |
|---|---|
| Freax 发行版 | 0.1.4 |
| 内核 | 0.1.4（`freax-kernel-v0.1.4`） |
| 引导器 | 0.1.4（`freax-bootloader-v0.1.4`） |
| FX ABI | UAPI 1.1 |
| 默认 C 编译器 | TCC 0.9.27（原生 FX ABI） |
| 版本控制 | 无 Git；快照 + 补丁 + SESSION-LOG |
| LKG | 020-m5 |
| 稳定性口径 | 10 分钟 smoke + 100 次启动；72 小时不阻塞 |

### 10.2 DONE 状态

| 阶段 | 状态 | 证据 / 备注 |
|---|---|---|
| M0 至 M5 | PASS | 启动、调度、内存、VFS、网络、TCC 自举 |
| M6.1 | PASS（限 TCC 前端） | `as`/`ld` 调用 guest TCC；`ar`/`nm`/`objdump`/`strip` 原生；不等同 GNU binutils |
| M6.2 | P1 / 1.1 | Canadian cross 3 回合失败；无 guest-native GCC |
| M6.4 | P1 / 1.1 | configure 已通；`wchar`/`struct stat` 等差异留 1.1 |
| M6.5 | P1 / 1.1 | Java Edition，1.1 |
| M7.1 至 M7.4 | 未开始 | 只有 M7-SPRINT 子集：ext4 journal 检测、IPv6 loopback 自测 |
| M8.1 | PASS | 50 个真实包，逐包 guest 安装 + 固定命令 |
| M8.2 | 门禁中 | 50 install + 50 upgrade + 50 rollback + recovery env 单独通过；完整 gate 未出 |
| M8.3 | PASS | 两次 ISO 同哈希、签名仓库、SBOM |
| M8-DONE | 未生成 | 需 M8.1 + M8.2 + M8.3 全过 |
| 1.0 | 未发布 | 需 M7-DONE + M8-DONE + TCC + 50 真实包 |

### 10.3 当前阻塞

| 编号 | 阻塞 | 影响 | 处理 |
|---|---|---|---|
| H-004 | OSS 旧 AccessKey 泄露；当前 Key 无 RAM 权限，不能轮换 | 不继续上传；公开仓库可信度下降 | 用户在控制台禁用旧 Key、建 `freax-publisher`、只授权 `corypm/freax/*` |
| M8.2 | 完整 gate 未完成 | M8-DONE 卡住 | 等 gate；失败保留现场修复；不伪造 |
| M7 | 全量 P0 未开始 | 1.0 卡住 | M7.1 ASLR → M7.2 JBD2 → M7.3 AHCI/NVMe → M7.4 USB HID |
| Cory 格式 | 没有样本 | 不能保证同格式 | 只读抓样本，写 `cory-format.md`；不猜 |
| TLS | 未实现 | 远端仓库只有 HTTP + RSA | 1.1 上 TLS/HTTPS |
| 许可证 | 未拍板 | 影响发布与生态 | 1.0 前决定 |
| KPTI/SMEP/SMAP | 未启用 | 安全硬化缺口 | 1.1 |

### 10.4 关键证据

- M8.1：`artifacts/M8/runs/20261122T025052Z-499236`。
- M8.3：`artifacts/M8/runs/20261122T025109Z-499290`。
- 50+50 断电：`artifacts/m8-recovery/50up-50rb.log`。
- OSS 仓库：`corypm/freax/`，58 个对象，`public-read`；guest 安装已验证。
- 回归：L2 至 L9 全 PASS；`m3_apps` 26 个应用 PASS。
- 测试矩阵：`tests/m8_recovery.py`、`tests/m8_recovery_rollback.py`、`tests/m8_recovery_env.py`。

---

## 11. 1.0 发布计划（M9）

### 11.1 1.0 定义

Freax 1.0 是 **CLI / Server 版**，x86_64，单一内核，默认 TCC，不含 Linux 兼容层：

```text
M7-DONE + M8-DONE + TCC 默认 + 50 个真实 FX ABI 包
```

1.0 不包含 Python、GCC/G++、Java、桌面、TLS、200 包、全驱动覆盖。这些是 1.1 或 2.0。

### 11.2 1.0 子门禁

| 子门禁 | 内容 | 状态 |
|---|---|---|
| M8.1 | 50 个真实包逐包 guest 安装 + 固定命令 | PASS |
| M8.2 | 断电/回滚/recovery | PASS（M8-DONE 已生成，LKG=022-m8） |
| M8.3 | 可复现镜像 + 签名 + SBOM | PASS |
| M7.1 | ASLR | PASS（M7.1-DONE） |
| M7.2 | JBD2 回放与崩溃恢复 | 1.1；需 plan-review |
| M7.3 | AHCI/NVMe | QEMU-DONE（AHCI + NVMe）；真机待补 |
| M7.4 | USB HID | xHCI 阻塞；1.1 候选 |
| M7.5 | 显示自适应 | QEMU PASS；真机待补 |
| M7.6 | 实体机准备 | Tier A fallback；2018+ 待 USB HID + 真机 |
| M7.7 | 空壳/缺陷审计 | PASS（M7.7-DONE） |

M7-DONE = M7.1 + M7.3 + M7.4 + M7.5 + M7.6 + M7.7；M7.2 JBD2 放 1.1。2018+ HCL 要求 M7.3 NVMe 与 M7.4 USB HID 为 P0。

M8.2 判定口径：断电后允许 `fsck -fy` 修复，修复后再 `e2fsck -fn` 必须干净；不要求“crash 后立即 `-fn` 干净”。后者等价于要求 ext2 有日志，属于 M7.2，不是 M8.2。任何 fsck 检查不得删除。

M7-DONE = M7.1 + M7.3 + M7.4 + M7.5 + M7.6 + M7.7；M7.2 JBD2 放 1.1。

### 11.3 M9 发布阶段

| 阶段 | 时间 | 出口 |
|---|---|---|
| M9.0 特性冻结 | M7/M8 全绿后 1 至 2 周 | 只修 bug；ABI 1.1 冻结；不再加 P0 |
| M9.1 RC 验证 | 2 至 3 周 | 全矩阵、5 个 HCL、24 小时连续运行 + 100 次启动、安装/升级/回滚/recovery |
| M9.2 文档 | 与 RC 并行 | 安装、升级、恢复、包维护、移植、ABI、已知问题 |
| M9.3 发布 | 1 周 | v1.0 ISO/IMG、签名仓库、checksums、SBOM、release notes |
| M9.4 发布后 | 30 天内 | 1.0.1 热修流程、CVE 流程、LTS 维护线 |

### 11.4 1.0 硬件兼容清单

| 层级 | 范围 | 承诺 |
|---|---|---|
| Tier A | QEMU/KVM，BIOS + UEFI，virtio-blk/net，AHCI，NVMe，1 至 8 vCPU，512M 至 8G | 必须全绿 |
| Tier B | 2 至 3 台真实 x86_64：一台 AHCI/SATA 笔记本，一台 NVMe 台式机，一台服务器 | 安装、启动、网络、存储、输入、显示 |
| Tier C | 其他机型 | 记录差距，不承诺 |

**诚实条款**：如果 M7.4 USB HID 未完成，1.0 HCL 必须写“仅支持 PS/2 或虚拟输入”，不能声称支持现代笔记本 USB 键盘；USB HID 放 1.1。

### 11.5 1.0 包基线

- 50 个真实 FX ABI 包：当前为 32 个 app、7 个工具、10 个动态库、1 个内核模块。
- “应用数量”单独统计，不能把 10 个 `.so` 和 1 个 `.ko` 混成 11 个应用。
- 每包必须有：源码路径、manifest、许可证、RSA 签名、SBOM、guest 运行测试。
- 测试夹具、重复 applet、空壳包不计入。
- 200 包留 1.1。

### 11.6 1.0 发布检查表（补充）

- [ ] M7-DONE / M8-DONE 均由 gate 生成
- [ ] 50 个真实包逐包 guest smoke
- [ ] 安装、升级、回滚、断电恢复
- [ ] recovery 镜像可启动并修复
- [ ] 24 小时连续运行 + 100 次启动（72 小时可选）
- [ ] 三台机器构建哈希一致
- [ ] 镜像、仓库、SBOM、checksums、签名齐全
- [ ] OSS 旧 Key 已轮换；新 Key 只能写 `freax/`
- [ ] 远端 index 有 sequence；客户端拒绝回放
- [ ] 无 Linux 兼容层、rootfs、二进制
- [ ] HCL 与实际驱动能力一致
- [ ] 许可证与第三方来源清单完成

### 11.7 1.0 明确不做

- GCC/G++、Python、Java、TLS、桌面、200 包、全驱动、多架构、KPTI/SMEP/SMAP 硬化。
- Linux 二进制兼容、Linux rootfs/chroot、Linux syscall shim。

### 11.8 当前执行队列（2026-11-22）

**长测协议**：长 gate 后台跑，agent 继续并行开发；不杀、不重建长测镜像；每 5 分钟检查 exit code；等待期间用独立快照/独立 image copy 做其他项。只有 DONE、HARD-BLOCK、STOP-LOOP、ALL-DONE 才停。

| 时段 | 目标 | 出口 |
|---|---|---|
| 0 至 2h | M8.2 完整 gate → M8 全量 | M8.2-DONE → M8-DONE，更新 LKG |
| 2 至 4h | sequence 回放/重启 + HTTP 回退/缓存 | 重放拒绝、断网回退、缓存测试 |
| 4 至 6h | M7.1 ASLR | M7.1-DONE |
| 6 至 8h | M7.2 JBD2 起步 | 设计/最小回放；不伪造 DONE |
| 下一段 | M7.3 AHCI/NVMe → M7.4 USB HID → 1.0 | M7-DONE → 1.0 发布检查 |
| 1.1 | Python/GCC/G++/Java/TLS/200 包 | 1.1-DONE |

不汇报：进度只写 `tasks/OVERNIGHT-LOG.md`、`tasks/SESSION-LOG.md`、`tasks/AUTONOMOUS-HANDOFF.md`、`tasks/PERSISTENT-REPORT.md`；软阻塞写 `SOFT-BLOCKS.md` 并切任务。

### 11.9 局域网与网络驱动

| 场景 | 1.0 | 1.1 |
|---|---|---|
| QEMU user-mode | 只能 NAT 到宿主/互联网，不能直接访问 LAN 其他设备 | 保留 |
| QEMU tap/bridge + virtio-net | 真正 LAN；宿主机 bridge/tap 由用户配置，agent 不自动改 | 保留 |
| 真机 e1000e/r8169 | 不承诺；无驱动 | P0：PCIe 网卡驱动 |
| USB NIC / Wi-Fi | 不承诺 | P2 |

guest 侧 1.0 必须补齐：

- `fxnet` / `ifconfig`：显示 MAC、IP、mask、gateway、DNS、link 状态。
- DHCP：renew/release，租约失败回退静态配置。
- 静态配置：set ip/mask/gw/dns，写 `/etc/network.conf` 并 fsync，重启保持。
- 路由：默认网关、同网段直连。
- 连通性：ping、TCP、UDP、HTTP 到 LAN 主机。
- 链路：down/up、ARP 缓存、断网重连。

验收：guest 获得 DHCP 或静态 IP；`ping` 局域网主机；TCP/HTTP 访问 LAN 服务；DNS 可用；重启配置保持；link down/up 可恢复。

**安全边界**：agent 不得修改宿主机 bridge/tap/firewall/路由；需要 root 的 host 命令只写给用户执行。

### 11.10 空壳与缺陷审计（M7.7）

“空壳”不是只有空函数，还包括：返回成功但没动作、吞错误、硬编码分辨率/地址、测试只 grep PASS、包只装不跑、驱动没碰硬件就返回成功。

审计范围：

- syscall 分派、VFS/ext2、mm/sched、boot/bootloader、net、drivers、security。
- fxpkg/fxrepo/installer/recovery、50 个包。
- tests：断言是否真的检查行为；是否只检查字符串。

方法：

1. 静态扫描：`TODO/FIXME/stub/placeholder/not implemented/ENOSYS/return 0`、空函数体、`(void)` 抑制、硬编码 `1024x768`/固定地址。
2. 人工抽查关键路径：分配失败、错误返回、权限检查、越界、断电顺序。
3. 运行验证：每个“成功”路径至少一个 guest 证据；不能只靠编译。
4. 分类：P0 修复（启动/存储/显示/输入/包/恢复/安全），P1 记录 issue。
5. 每个修复加回归；不许删测试、不许降阈值。

证据：`tasks/STUB-AUDIT.md`，逐项列文件:行、类别、严重度、处理、回归。M7.7-DONE 由 gate 生成；关键路径存在未记录空壳即失败。

### 11.11 QEMU 证据与真机证据分离

| 证据类型 | 含义 | 谁能做 |
|---|---|---|
| `M7.x-QEMU-DONE` | 代码 + QEMU 设备测试通过 | agent 可独立完成 |
| `M7.x-HW-DONE` | 真机启动/安装/输入/显示/存储证据 | 用户提供机器与串口/截图 |

- `M7-DONE` 和 1.0 HCL 需要 QEMU 与真机两类证据。
- 缺真机时写 `REAL-HW-BLOCK.md`，继续 QEMU/代码；不要整轮停工。
- `HARD-BLOCK.md` 只保留真正无法继续的事（账号、采购、人类决策）。
- 真机证据至少包含：串口日志或屏幕截图、`fxhw` 输出、安装日志、机型/固件/HCL 行。
- 没有真机证据时，不得声称“实体机可用”；HCL 必须如实写“仅 QEMU”。

### 11.12 启动介质

| 介质 | 1.0 | 说明 |
|---|---|---|
| UEFI ISO / Ventoy | 支持 | 当前 `mkiso.py` 只做 UEFI El Torito |
| BIOS raw USB | 支持 | 用 `freax.img` dd 到 U 盘，BIOS 从 MBR 启动 |
| 单 ISO 双启动（UEFI+BIOS） | 1.1 | 需要 BIOS El Torito + ISO9660 读取，当前未实现 |

- 不得把 UEFI-only ISO 说成 BIOS 可启动。
- Ventoy 的 Legacy 模式不能救一个没有 BIOS El Torito 的 ISO。
- U 盘不稳定时先换盘/重复哈希校验，不要把写入失败当成 Freax 镜像问题。

### 11.13 10 小时开发队列（2026-11-23）

前提：M7.3/M7.4/M7.5 的 QEMU 部分可能很快完成；完成后自动进入下一段，不要停。

| 时段 | 目标 | 出口 |
|---|---|---|
| T+0 至 0.5h | 同步 CURRENT-PHASE、1.0-CRITERIA、AUTO-LOOP；确认 DONE 与 LKG | 队列一致，无旧会话覆盖 |
| T+0.5 至 3h | M7.3 NVMe、M7.4 xHCI/HID、M7.5 多分辨率、M7.7 新代码审计 | 各自 QEMU-DONE；不伪造 HW-DONE |
| T+3 至 5h | 1.0 RC（QEMU-only）：全矩阵、可复现、hardening ISO、docs、release notes；后台启动 24h 长跑 | 1.0-RC-QEMU 证据；最终 1.0 等真机 |
| T+5 至 7h | 1.1/Linux 4.x 起步：LINUX4-GAP、TLS/HTTPS、Python 重试、e1000e/r8169、ext4 rw 设计 | 至少一个子门禁或设计评审 |
| T+7 至 9h | 1.1 实现与测试；若驱动阻塞，扩 200 包/安全基线 | 子门禁证据 |
| T+9 至 10h | 全量回归、快照、10H-REPORT、下一队列 | HANDOFF 可续跑 |

自动规划规则：

1. 当前项提前完成：从队列取下一项，不等待。
2. 当前项阻塞：写 SOFT-BLOCKS/REAL-HW-BLOCK，切下一项，不空转。
3. 全部 1.0 QEMU 项完成：进入 1.0 RC，不写 ALL-DONE。
4. 全部 1.1 项完成：进入 2.0 规划，不写 ALL-DONE。
5. ALL-DONE 只在 POST-1.0 计划完成后写。
6. 真机 HCL 由用户补；没有证据不写 HW-DONE。

### 11.14 2018+ 实体机 HCL 与严格验收

2026-11-24 决策：1.0 HCL 目标改为 **2018 年以上 x86_64**；NVMe 与 USB HID 回到 1.0 P0。AHCI/PS2 的 QEMU RC 只作 fallback，不作为 2018+ 交付。

| 层级 | 年代 | 典型硬件 | 1.0 状态 |
|---|---|---|---|
| Tier A | 2015 至 2017 | BIOS/UEFI、SATA/AHCI、PS/2 或 USB、VGA/GOP、Intel/Realtek LAN | 兼容，但非 1.0 主目标 |
| Tier B | 2018 至 2020 | UEFI、NVMe、USB HID、GOP、Intel/Realtek LAN | 1.0 主目标；NVMe + USB HID P0 |
| Tier C | 2021+ | UEFI、NVMe、USB HID、2.5G 网卡 | 1.0 主目标；Wi-Fi/GPU/音频不在 1.0 |

- 32 位机器不支持；2018+ 指 x86_64。
- NVMe 与 USB HID 不绿，1.0 只能写 Tier A fallback，不能声称“2018+ 支持”。
- 2018+ 的许多笔记本没有有线网口；Wi-Fi 不在 1.0，HCL 必须写“离线可用”或用 USB 以太网（1.1）。

每台 HCL 机器的严格验收：

1. 冷启动 50 次 + 热重启 50 次。
2. ISO/U 盘安装、重启、升级、回滚、断电恢复；`e2fsck` 干净。
3. 显示原生分辨率、无花屏；键盘/鼠标/键重复；LAN DHCP/静态/ping/TCP/HTTP；S5/reset 50 次。
4. 8 小时 burn-in：CPU/内存/磁盘/网络压力；无 panic、无泄漏、无 FS 损坏。
5. 证据：串口日志或屏幕截图、`fxhw` 输出、HCL 行；QEMU 不能替代 HW-DONE。
6. 失败保留现场；HCL 只能写 PASS/FAIL，不能写“理论上支持”。

### 11.15 单 ISO 双启动（UEFI + BIOS）

1.0 输出物优先一个 **hybrid ISO**：UEFI El Torito + BIOS El Torito / hybrid MBR。

- 当前 `mkiso.py` 只做 UEFI El Torito；BIOS 侧需要补 El Torito 或继续用 raw USB。
- 若单 ISO 双启动未完成，交付两件：UEFI ISO + BIOS raw USB；HCL 写清，不得把 UEFI-only ISO 说成 BIOS 可启动。
- 验证：QEMU BIOS（SeaBIOS）与 UEFI（OVMF）各启动一次；真机各一台。
- Ventoy 只能救有 BIOS El Torito 的 ISO；UEFI-only ISO 不要指望 Legacy 模式。

### 11.16 OSS 软件生态发布

目标：把 Freax 原生软件做成可持续的包生态，发布到 OSS `freax/`。

- 先在本地生成 200/500 个真实包：source、manifest、license、signature、SBOM、guest smoke。
- 发布顺序：生成 index → 签名 → 上传 packages → 最后上传 index + signature；签名后不得再重建 index。
- 发布流水线：本地构建 → SHA256 → 签名 → 上传 → 远端 SHA/验签；只写 `freax/`。
- 2026-11-24 用户授权使用现有 OSS 凭据；凭据从 `~/.config/freax/oss.env` 读取，不写明文、不进日志。
- `cory/` 只读；Cory 格式先拿样本，不猜。
- 发布失败只回滚 `freax/` 下对象，不碰 bucket ACL/lifecycle。
- 远端验签失败先比对 index/signature 的 SHA 和本地公钥验签，再查 HTTP 取回字节。

### 11.17 版本映射与目标（2026-11-24）

| 版本 | 目标 | 关键门禁 |
|---|---|---|
| 0.1.4 | 当前 | QEMU RC + Tier A fallback |
| 0.1.5 | 稳定可装 | UEFI+BIOS 介质、50 包、安装/升级/回滚/recovery、Tier A/B |
| 0.1.6 | Linux 4.x 级能力 | Python/GCC/Java/TLS、ext4/JBD2、USB HID、e1000e/r8169、200 包、安全硬化 |
| 0.2.1 | Linux 5.x 级能力 | 驱动/桌面/多架构/500 包/LTS；按 LINUX5-GAP |

- 版本号只在对应门禁全过后更新 `version.h`；不提前改版本号。
- 1.0 是产品里程碑，与 0.1.5 对齐；对外发布以实际门禁和 HCL 为准。
- 4.x/5.x 是能力清单，不宣称逐项等价。

---

## 12. 1.1 计划

### 12.1 目标

1.0 之后约 6 个月，补齐工具链与生态，成为“可日常开发”的 Freax：

```text
1.1 = 1.0 + Python + GCC/G++ + Java JVM + TLS/HTTPS + 200 真实包
```

### 12.2 范围

| 项 | 内容 | 优先级 |
|---|---|---|
| Python | CPython 最小集：`python3 -c`、脚本、sys/os/io/math/json/re/pathlib/threading；ssl/sqlite P2 | P0 |
| GCC/G++ | binutils、GCC C、G++ + libstdc++ 子集；三段式自举 | P0 |
| Java | JamVM/OpenJDK Zero：预编译 HelloWorld、基础类库；javac/HotSpot P2 | P1 |
| TLS | HTTPS 仓库、证书校验；无 Linux 兼容层 | P0 |
| 远端仓库 | OSS 在线更新、sequence/replay、缓存、断网回退、镜像 | P0 |
| 包数量 | 200 个真实 FX ABI 包；50 个应用 | P0 |
| 驱动 | USB HID（若 1.0 顺延）、IPv6 实际收发、更多网卡/存储 | P1 |
| 安全 | SMEP/SMAP、KASLR、seccomp、capability 扩展、审计 | P1 |
| ABI | FX ABI 2 冻结与弃用策略 | P1 |
| 桌面 | 预览版；稳定桌面放 2.0 | P2 |

### 12.3 1.1 出口

- Python/GCC/G++/Java 均在 guest 内真实编译/运行，不是宿主输出。
- HTTPS 仓库可用；TLS 证书校验通过；HTTP 回退可配置。
- 200 个真实包，50 个应用；每包 guest smoke。
- 1.0 → 1.1 升级、回滚、断电恢复。
- 5 个 HCL 机型；24 小时连续运行 + 100 次启动。
- 无 Linux 兼容层、rootfs、二进制。

### 12.4 1.1 明确不做

- 稳定桌面、完整驱动覆盖、多架构、生产级容器、Linux 二进制兼容。
- 这些留 2.0 或更后。

---

## 13. 2.0 与长期生态

### 13.1 桌面

- 自研合成器、窗口系统、工具包；不套 Linux 兼容层。
- 先做预览，再做日常可用；不以“能跑某个 Linux 桌面”为目标。
- 输入法、字体、图形驱动、音频按 HCL 逐步补。

### 13.2 应用生态

- 500 个真实包、100 个应用、10 名外部维护者。
- 移植指南与 SDK；第三方包必须走 FX ABI。
- 包维护者沙箱、仓库回滚、发布演练。
- Cory 兼容格式在拿到样本后再定；同格式不等于同二进制。

### 13.3 硬件与架构

- 第二架构（ARM64 或其他）评估；HAL 预留。
- GPU 基础模式、音频、Wi-Fi、电源管理、热管理。
- HCL 从 10 个型号起步，按真实维护能力扩张。

### 13.4 安全与认证

- KPTI/SMEP/SMAP/KASLR、seccomp、capability、LSM、审计。
- 可复现构建、SBOM、供应链签名、CVE 流程。
- 外部安全审计；不把自研 CSPRNG 称为认证密码模块。

### 13.5 发行与社区

- 在线更新服务、镜像站、稳定/测试双通道。
- LTS 2 年；每 6 个月一个稳定版。
- 许可证、贡献指南、行为准则、发布治理。

### 13.6 2.0 出口

- 500 包、100 应用、桌面可用、2 个架构、10 个 HCL。
- 2 年 LTS、CVE 7 天内补丁、外部维护者独立发版。
- 可复现构建、SBOM、签名链完整。

### 13.7 Linux 5.6 对标（2.0，不是 1.0）

Linux 5.6 级是 2.0 的能力清单，不是 1.0 的完成标准，也不宣称逐项等价。

| 领域 | 5.6 级目标 | 当前 |
|---|---|---|
| 驱动 | NVMe、USB 3/xHCI、e1000e/r8169、Wi-Fi、GPU 基础、音频、USB4/Thunderbolt 评估 | NVMe/UHID 部分，其余 1.1/2.0 |
| 文件系统 | ext4 + JBD2、overlayfs、squashfs、fsync/rename 完整语义 | ext2 + fsck；ext4/JBD2 1.1 |
| 安全 | ASLR/KASLR、SMEP/SMAP、seccomp-bpf、capability、LSM、审计 | ASLR 部分；其余 1.1/2.0 |
| 资源与隔离 | cgroup v2 子集、namespace、rlimit、PSI | 部分 |
| 追踪性能 | ftrace 子集、perf、sysrq、coredump | 部分 |
| 网络 | IPv4/IPv6、UNIX socket、netfilter、netlink、TLS | IPv4 子集；其余 1.1/2.0 |
| 工具链 | GCC/G++、Python、Java、TLS | TCC；其余 1.1 |
| 生态 | 500 包、100 应用、桌面、外部维护者 | 50 包；2.0 |

- 写 `Documentation/milestones/LINUX5.6-GAP.md`，按能力逐项跟踪。
- 1.0 不为 5.6 拖死；每完成一个 1.1/2.0 子门禁再更新差距。
- 不把“有同名系统调用”当成“5.6 等价”。

---

## 14. 1.0 测试矩阵与证据标准

### 14.1 矩阵

| 维度 | 取值 |
|---|---|
| 固件 | BIOS、UEFI |
| 加速器 | TCG、KVM |
| CPU | 1、4、8 vCPU |
| 内存 | 512M、2G、8G |
| 存储 | ATA/AHCI、NVMe、virtio-blk |
| 网络 | 无网、virtio-net、e1000e、r8169 |
| 文件系统 | ext2、ext4（只读/后续读写）、ramfs、ISO9660 |
| 输入 | PS/2、USB HID（若支持） |
| 显示 | framebuffer、simpledrm |
| 安全 | ASLR 开/关、签名开/关、W^X |
| 镜像 | 安装盘、recovery、升级盘 |

### 14.1.1 严格 QEMU 真机仿真配置

验收不得再用 `-m 2G -smp 2 -vga std` 这种最小配置。至少两套 profile：

| Profile | 配置 |
|---|---|
| A 现代机 | `-machine q35`、OVMF、KVM、`-cpu host`（无 KVM 记 accel=tcg）、4 至 8 vCPU、4 至 8G、NVMe + AHCI、`qemu-xhci + usb-kbd + usb-mouse`、e1000e、2560x1440/3840x2160、ACPI |
| B 兼容机 | `-machine q35` 或 i440fx、SeaBIOS、2 至 4 vCPU、2 至 4G、AHCI、PS/2、VGA、e1000、1024x768/1920x1080 |

- 每套：100 次启动、50 冷 + 50 热、全部功能（安装/显示/键鼠/存储/网络/电源/recovery/包）。
- 持久与断电测试用独立 image copy，不用 `-snapshot`；普通启动可用 `-snapshot`。
- `meta.json` 记录完整 QEMU 命令行、accel、CPU、内存、设备、固件、分辨率。
- 24h soak 至少一套 A profile；不得用最小配置充当“稳定”。
- QEMU 再像真机也不是 HW-DONE；3 台真机 HCL 仍然需要。

### 14.2 故障注入

- 安装、升级、回滚中途 kill QEMU；独立 image copy，`cache=directsync`。
- 块 I/O 错误、设备拔出、OOM、时钟跳变、串口反压。
- 每次断电后：recovery/fsck 修复，再 `e2fsck -fn` 干净；包 DB 一致。
- 失败现场保留 image、serial、debugfs stat；不许只打印不失败。

### 14.3 安全测试

- ASLR：100 次运行地址变化；熵源说明。
- 签名：包、镜像、模块篡改拒绝；index 回放拒绝。
- 权限：非 root 不能写系统路径、不能加载未签名模块。
- 无 Linux 兼容层审计：镜像、syscall 路径、模块。
- 审计日志、capability、seccomp 基线（1.0 最小集）。

### 14.4 性能预算

| 指标 | 目标 |
|---|---|
| 启动到 shell | 5 秒以内 |
| 系统调用往返 | 1 微秒量级 |
| 上下文切换 | 5 微秒量级 |
| virtio TCP 吞吐 | 同环境 Linux 的 70% 以上 |
| ext2 顺序读写 | 同环境 Linux 的 70% 以上 |
| 构建时间回退 | 不超过 10% |

### 14.5 可复现与供应链

- 三台机器构建哈希一致；源码、工具链版本、环境记录。
- 镜像、仓库、包、SBOM、checksums、签名齐全。
- 发布物附 provenance；第三方来源、许可证、补丁集可追溯。
- OSS 只写 `freax/`；`cory/` 只读。

### 14.6 验收证据

```text
artifacts/<gate>/<run-id>/
  meta.json        环境、命令、版本、快照 ID、时间
  serial.log       原始串口
  exitcode         进程退出码
  summary.json     逐项 PASS/FAIL/SKIP
  sha256.txt       产物哈希
```

- 无原始日志的 PASS 不算 PASS。
- SKIP 必须绑定 issue 与期限。
- 重试生成新 run-id，不覆盖现场。
- 阈值不得为过版本而下调。

---

## 15. 风险、阻塞与决策记录

### 15.1 当前硬阻塞

| 编号 | 内容 | 处理 |
|---|---|---|
| H-004 | OSS 旧 Key 泄露且无 RAM 权限 | 用户控制台轮换；新 Key 只写 `freax/`；轮换前不上传 |
| M8.2 | 完整 gate 未完成 | 等 gate；失败修复；不伪造 |
| M7 | P0 未开始 | M7.1 至 M7.4 顺序推进 |
| Cory 格式 | 无样本 | 只读抓样本；先 Freax 原生格式 |

### 15.2 风险表

| 风险 | 概率 | 影响 | 缓解 |
|---|---|---|---|
| M7.4 USB HID 超期 | 高 | 高 | 若超期，1.0 HCL 只承诺 PS/2/虚拟；USB HID 1.1 |
| JBD2 回放复杂 | 高 | 高 | 先最小回放；ext2 继续作为 1.0 安装盘 |
| 50 包质量参差 | 中 | 中 | 逐包 smoke；库/模块与应用分开计数；剔除夹具 |
| OSS Key 泄露 | 已发生 | 高 | 立即轮换；审计 `cory/`；新 Key 最小权限 |
| HTTP 无 TLS | 中 | 中 | 1.0 只公开签名包；1.1 上 TLS |
| Cory 格式未知 | 中 | 中 | 先样本后适配；不猜 |
| 许可证未定 | 中 | 中 | 1.0 前拍板 |
| 单点维护 | 高 | 高 | 文档、快照、双人评审、外部贡献 |
| 无 Git | 中 | 中 | 快照/补丁/SESSION-LOG；恢复 Git 后导入 |
| KPTI/SMEP/SMAP 缺口 | 中 | 高 | 1.1 安全硬化；1.0 如实标注 |

### 15.3 决策记录

| 日期 | 决策 |
|---|---|
| 2026-11-21 | 默认镜像无 Linux 兼容层；第三方源码可移植到 FX ABI |
| 2026-11-21 | 无 Git 期间用快照 + 补丁 + SESSION-LOG；GitLab 暂停 |
| 2026-11-22 | 1.0 = M7-DONE + M8-DONE + TCC + 50 真实包；Python/GCC/G++/Java 1.1 |
| 2026-11-22 | 1.0 包基线 50 个真实包；200 包 1.1；签名夹具不算 |
| 2026-11-22 | 稳定性 10 分钟 smoke + 100 次启动；72 小时不阻塞 |
| 2026-11-22 | OSS 只写 `corypm/freax/`；`cory/` 只读；H-004 期间停写 |
| 2026-11-22 | Cory 同格式必须先拿样本；同格式不等于同 ABI |
| 2026-11-24 | 1.0 HCL 目标 2018+ x86_64；NVMe 与 USB HID 回到 P0；AHCI/PS2 RC 只作 fallback |

### 15.4 变更日志

| 日期 | 变更 |
|---|---|
| 2026-11-22 | 新增第二部分：实际状态、1.0 发布计划、1.1/2.0 路线、测试矩阵、风险与决策 |
| 2026-11-22 | 记录 M8.1/M8.3 PASS、M8.2 门禁中、M7 未开始、OSS 托管与 H-004 |

---

## 附录 E：1.0 发布一页纸

```text
Freax 1.0
内核：0.1.4 → 1.0（M7/M8 全绿）
架构：x86_64 宏内核，ring 0/ring 3 分离
ABI：FX ABI 1.1（自有 syscall）
默认 C：TCC 0.9.27
包：50 个真实 FX ABI 包（32 app + 7 工具 + 10 库 + 1 模块）
仓库：本地 /repo + corypm/freax HTTP 镜像（RSA 签名）
安装：ISO/IMG + 安装器 + ext2 root
恢复：recovery 镜像 + fsck + fxpkg2 recover + 重装引导器
升级：1.0 → 1.0.x，回滚，断电恢复
稳定：24 小时连续运行 + 100 次启动；72 小时可选
不含：Python/GCC/G++/Java/TLS/桌面/200 包/全驱动/多架构
```

## 附录 F：1.1 一页纸

```text
Freax 1.1
在 1.0 基础上：
Python CPython 最小集
GCC/G++ + libstdc++ 子集
Java JVM（JamVM/Zero）
HTTPS/TLS 远端仓库
200 个真实包、50 个应用
USB HID/更多驱动/IPv6 实际收发
SMEP/SMAP/KASLR/seccomp 硬化
FX ABI 2 冻结
```

