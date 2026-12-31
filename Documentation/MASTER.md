# Freax 项目总纲（MASTER）

> 这是 Freax 的唯一入口文档。任何 Agent、任何新成员，先读这里，再读链接文档。
> 当前阶段：**0.3 系列 5.x 核心**；当前版本：**0.3.23**；0.1.x 保留历史。

| 项 | 内容 |
|---|---|
| 项目 | Freax（Free + Freak + X） |
| 定位 | 100% 自研内核/引导/FX ABI 的类 Unix 系统，不是 Linux 发行版 |
| 当前阶段 | 0.3.23 发布（574 包仓库） |
| 当前等级 | L1（可移植性）向 L2（桌面/运行时）过渡 |
| 版本终点 | 0.4.1 LTS（约 5 至 5.5 个月，上限不是下限） |
| 版本控制 | 无 Git；快照 + 补丁 + 发布目录 |
| 当前状态 | 见 `PROJECT-STATUS.md` |
| 开发标准 | 见 `Documentation/development-standard.md` |
| 版本计划 | 见 `Documentation/release-plan-0.1.8-0.4.1.md` |
| 长期路线 | 见 `Documentation/roadmap-to-distro.md` |
| 新 Agent 入组 | 见 `Documentation/agent-onboarding.md` |
| 决策记录 | 见 `Documentation/decisions.md` |

---

## 0. 怎么使用这份文档

1. 先读本文件，再读 `PROJECT-STATUS.md`、`Documentation/development-standard.md`、`Documentation/release-plan-0.1.8-0.4.1.md`。
2. 以 `PROJECT-STATUS.md` 和 `tasks/LAST-KNOWN-GOOD` 为当前事实；旧报告只当历史。
3. 不问我“下一步做什么”；你自己按文档排优先级、拆任务、开子智能体。
4. 每完成一项，更新 `PROJECT-STATUS.md` + 证据 + 快照；结束前写 HANDOFF。
5. 文档冲突时优先级：**本文件 > development-standard > release-plan > roadmap**。要改规则，先写 `decisions.md`。

---

## 1. 项目身份

### 1.1 名字

**Freax = Free（免费）+ Freak（怪人/极客）+ X（Unix 的暗指）。**

- 副标：`FREE · FREAK · UNIX`
- 中文：免费 · 极客 · Unix 精神
- 命名：**Freax**（大写 F）是用户态、项目与系统名；**freax**（小写 f）专指内核。产物名如 `freax-kernel-v…` 保持小写。
- Unix 是商标；Freax 不是 UNIX，也不隶属 UNIX。
- 旧副标 `FIX THE MACHINE` 已全仓库清零，不再使用。

### 1.2 是什么

- 100% 自研内核、引导器、FX ABI、fxlibc、包管理器、安装器、自研桌面 FDP/FR/FXTK。
- 类 Unix 的宏内核；用户态/内核态分离；自有系统调用号与 ABI。
- 第三方源码可以移植，但必须编译到 FX ABI、链接 fxlibc，不引入 Linux ABI。
- X11 只做协议兼容：自研 FX11 X11 服务端，让 X11 应用运行；不把 Xorg/GNOME/KDE/Wayland 当桌面。
- 目标：源码可移植基本 Linux 工具（dash/bash、busybox、coreutils、grep/sed/awk、curl、vim、make、CPython、Java 等），不是二进制兼容。

### 1.3 不是什么

- 不是 Linux 发行版；不采用 Linux syscall 号；不做 Linux ABI shim。
- 不是“套壳桌面”：不用 GNOME/KDE/XFCE/Wayland 合成器/Xorg 桌面/GTK/Qt 作为默认桌面。
- 不是“QEMU 专用系统”：核心路径不依赖 virtio/QEMU API。
- 不是“版本号驱动”：版本号是门禁结果，不是进度装饰。

---

## 2. 当前状态（只认证据）

当前事实以 `PROJECT-STATUS.md` 为准，摘要：

- 0.3.23；version.h 已更新；0.2 系列收口。
- FX ABI：**ABI 1.13**，235/235 真实实现与 dispatch（2026-12-02）；ABI 1.2/1.3 的 216 个编号与结构保持不变，新增调用只升 minor；改编号/结构/语义必须升 minor 并重跑全套门禁。
- ABI 1.2 冻结记录保留：202/202；ABI 1.3 追加 14 个，ABI 1.4 再追加 8 个。
- 0.1.8 未闭环：CPython 3.12.7、HTTPS 生产 CA bundle、SMAP/KASLR、IPv6、200 真 app、LAN 有线桥接验收（`netup` 已 PASS，桥接 SKIP）、新镜像 strict。
- 0.1.9：RELEASE；ABI 1.4、strict A/B、c_boot 4/4、363 包（61 第三方）、1h soak PASS；HCL/24h/IPv6 按用户要求豁免；CPython 后置。
- 阶段边界：0.1.9 是 0.1 系列最后一个版本；之后进入 0.2.1 新阶段，0.2.0 作为内部地基/预研，不单独对外。
- 真机：只有 boot=PASS；卡顿/写入/网络/挂关滚未确认；HCL 不成立 3/3；真机启动率是 KPI，不是门禁。
- 自研桌面/Minecraft：未开始；0.3.3 硬要求。
- 0.2.3–0.2.6：ABI 1.8、379 包仓库、ABI v8 文档、strict A/B（镜像 8dfa0f96）、c_boot 4/4、1h soak PASS。
- 0.2.7：16 核（静态 per-CPU 区，修复 APIC12 GPF）、rlimit NPROC/AS/NOFILE 与 fork 继承、ABI 1.9；c_boot 4/4、smp16 PASS。
- OSS：`corypm/freax/` 远端 383 个对象（sequence=11，379 包）；remote install gzip/base64/date PASS；只写 `freax/`，`cory/` 只读。

---

## 3. 不可协商的规则

### 3.1 代码

1. 新增/修改代码**不写注释**；契约/不变量/锁序写文档或测试名；旧注释不删。
2. 不写空壳、不假成功、不吞错误、不 no-op、不硬编码；不凑 ABI 编号。
3. 依赖未完成就标 P1 依赖，不假实现。
4. 内核 freestanding、不链接 libc、不用内核浮点；uaccess 必须检查。
5. ABI 使用 FX 编号；不采用 Linux syscall 号；不提供 Linux ABI shim。
6. 不写 TODO/FIXME；问题写 `SOFT-BLOCKS.md` 或 issue 文件。

### 3.2 测试

1. 每次改动：build/check + 最小测试 + 全量回归 + 证据。
2. 严格 VM Profile A/B；50 冷 + 50 暖；100 boots；4KB×1000；e2fsck；24h/72h soak。
3. 无原始串口日志的 PASS 不算；SKIP 必须绑定 issue 与期限。
4. 不降阈值、不删测试、不手写 DONE、不宿主冒充 guest。
5. 真机启动率是 KPI，不列入版本门禁；没有样本写“未统计”。

### 3.3 工程

1. 无 Git；快照 + 补丁 + SESSION-LOG。
2. 新工作树/快照只在 `Freax/other/agents`、`Freax/other/snapshots`、`Freax/other/patches`。
3. 不新建 `/home/happygray110/Code/` 外部目录；不建 `Freax/Code/...` 嵌套路径。
4. 子智能体按 `development-standard.md`：独立任务、文件不重叠、只交 patch、Lead 合并。
5. OSS 只写 `freax/`；`cory/` 只读；key 从 `oss.env` 读，不打印。

---

## 4. 阶段、等级与版本号

### 4.1 阶段（Stage）

| 阶段 | 含义 | 出口 |
|---|---|---|
| DEV | 开发中，镜像不可发布 | 功能/ABI 基本闭环 |
| RC | 候选，门禁基本通过，有已知问题 | 全门禁 + 长稳 |
| STABLE | 稳定可发布 | 发布检查表全过 |
| LTS | 长期维护 | 2 年维护线 |

当前：**0.3.23**。500+ 包生态。

### 4.2 等级（Level）

| 等级 | 能力 | 对应版本 |
|---|---|---|
| L0 | 能启动、能跑 shell | 0.1.x 早期 |
| L1 | ABI 可移植性 | 0.1.8 / 0.1.9 |
| L2 | 自研桌面/X11/Java 地基 | 0.2.1（0.2.0 内部预研） |
| L3 | 4.x 文件系统/安全 | 0.2.2–0.2.6 |
| L4 | 5.x 内核核心 | 0.3.0 至 0.3.2 |
| L5 | 桌面/工具链/生态 | 0.3.3 至 0.3.23 |
| L6 | 5.x-level LTS | 0.4.0 / 0.4.1 |

**规则**：到达一个全新等级（L0→L1→L2…）或完成该等级门禁，才更新版本号；不按小任务频繁 bump。

### 4.3 版本 bump 规则

1. 只有对应门禁全过、证据齐全，才改 `version.h`、bootloader tag、安装器、ISO 名、README/状态。
2. 0.1.7-rc 与 0.1.8-dev 分离；不混用。
3. 0.1.8 不到 CPython、生产 HTTPS CA、LAN 有线桥接、SMAP/KASLR、IPv6、200 真 app，且新镜像 strict A/B 未 50+50，不写 0.1.8 stable。
4. 0.3.3 不到自研桌面 + Minecraft 五版本，不写 0.3.3 stable。
5. 0.4.1 不到发布检查表，不写 LTS。
6. 任何 bump 必须同步：`PROJECT-STATUS.md`、`releases/INDEX.md`、`RELEASE.md`、`DIARY.md`、`GATE.md`、`SHA256SUMS`。

### 4.4 快进

- 5 个月是上限，不是下限；板块完成立即进入下一板块。
- 提前完成也要门禁全过、证据齐全；不跳门禁、不抢版本号。
- 被外部条件阻塞（真机/凭据/硬件）就切下一个独立板块，不空转。

---

## 5. 工作流与所有权

| 流 | 范围 | 主要产物 |
|---|---|---|
| A 启动/安装/恢复 | UEFI/BIOS、ISO/USB、installer、recovery | 可安装镜像、恢复环境 |
| B 存储 | AHCI/NVMe/USB storage、分区、fsck | 块层、驱动、持久化 |
| C USB/输入 | xHCI、HID、热插拔 | 键鼠、USB storage |
| D 网络 | IPv4/IPv6、TCP/UDP、UNIX、TLS/HTTPS、e1000e/r8169 | 网络栈、证书 |
| E 安全/ABI | FX ABI、SMEP/SMAP/KASLR/seccomp/LSM/audit | 200 调用、ABI 测试 |
| F 进程/内存 | cgroup/namespace/rlimit/OOM/SMP/RCU | 5.x 核心 |
| G FS/VFS | ext4/JBD2、overlayfs、VFS 语义 | 4.x FS |
| H 用户态/工具链 | fxlibc、pthread、TLS、CPython、GCC/G++/Java | SDK、应用 |
| I 生态/发布 | 包、仓库、OSS、SBOM、LTS | 500 包、发布物 |
| J 观测/质量 | ftrace/perf/sysrq/coredump、fuzz、HCL | 可靠性证据 |

所有权规则：

- 一个文件同一时间只有一个 owner。
- 跨流改动先报 Lead；不允许两个 agent 同时改同一文件。
- 任务板写清 owner、状态、证据、阻塞；没有 owner 的任务不许开工。

---

## 6. 开发流程

```text
读状态 -> 选任务 -> 写计划/所有权 -> 实现 -> 最小测试 -> 全量回归
-> 自审/交叉审 -> 合并 -> 更新 PROJECT-STATUS/证据 -> 快照 -> HANDOFF
```

### 6.1 自审与交叉审

- 自审：检查空壳、错误路径、资源释放、并发、越界、无注释。
- 交叉审：另一个 agent/Lead 看 patch，不只看测试结果。
- agent 不能自己宣布 PASS；Lead 复验门禁。

### 6.2 合并

1. 接收 patch + 证据。
2. 独立副本应用，跑最小测试。
3. 全量回归。
4. 通过合并；失败回退并记录。
5. 更新状态/快照/HANDOFF。

### 6.3 停止前

- 写 `tasks/AUTONOMOUS-HANDOFF.md`：当前分支/快照、完成项、未完成项、失败现场、下一条命令。
- 更新 `PROJECT-STATUS.md`；没有更新视为未交接。

---

## 7. 核验与发布

- 统一门禁见 `development-standard.md`（G0-G9、严格 VM、50+50、100 boots、4KB、e2fsck、24/72h、无 QEMU API）。
- 发布物放 `releases/<version>/`：`image/`、`RELEASE.md`、`DIARY.md`、`GATE.md`、`SHA256SUMS`、`artifacts/`。
- 质量优先：稳定 > 功能数量；证据 > 口头保证。
- 真机 KPI：40%→99% 是目标；不入门禁；不能伪造。

---

## 8. 团队与交接

### 8.1 角色

| 角色 | 职责 |
|---|---|
| Lead/架构 | 规则、ABI、评审、合并、门禁、版本 |
| 内核 | 进程/内存/调度/SMP/安全 |
| 驱动/硬件 | 存储/USB/网络/显示/ACPI |
| FS/VFS | ext2/ext4/JBD2/overlayfs/VFS |
| 网络 | IPv4/IPv6/TCP/UDP/TLS |
| 用户态/工具链 | fxlibc/pthread/CPython/GCC/Java |
| 发行/生态 | 包/仓库/安装器/OSS/LTS |
| QA/安全 | 测试/模糊/审计/HCL |

Agent 可以一人多角色，但**合并与门禁必须单点**。

### 8.2 交接

- 任何 agent/人接手，先读：`MASTER.md` → `PROJECT-STATUS.md` → `AUTONOMOUS-HANDOFF.md` → `LAST-KNOWN-GOOD` → `development-standard.md`。
- 不信任旧报告；以状态板和 DONE/证据为准。
- 交接必须包含：当前阶段/等级、版本、最后快照、未完成项、阻塞、下一条命令。

### 8.3 新成员入组

见 `Documentation/agent-onboarding.md`；按里面的环境、规则、首日清单执行。

---

## 9. 自主运行规则

1. 不问我“下一步”；自己读状态、排优先级、拆任务。
2. 反馈只在里程碑、硬阻塞或我主动问时发生；其余时间写文件。
3. 软阻塞写 `SOFT-BLOCKS.md` 并切任务；无真机写 `REAL-HW-BLOCK.md`。
4. 只有 HARD-BLOCK、STOP-LOOP、ALL-DONE 停；ALL-DONE 只在 POST-0.4.1 计划完成后写。
5. 不空转：连续两轮没有新快照/新证据/新 gate，视为空转，必须换任务或写阻塞。
6. 不跑偏：任何新需求先落到文档/状态板，再开工；不允许口头需求直接改代码。

---

## 10. 当前优先级（参考，不是固定顺序）

- ABI：1.8（230/230，v2-v7 编号不变）；TLS 1.2/LAN 已交付；CPython 3.12.7 仍是 0.1.8 主线遗留。
- 0.1.8：CPython 3.12.7、HTTPS 生产 CA bundle、SMAP/KASLR、IPv6、200 真 app、LAN 有线桥接复验。
- 0.2.x：自研 FDP/FR/FXTK、FX11 X11 兼容、Java 地基。
- 0.3.3：自研桌面 + Minecraft 26.2/26.3/1.8.8/1.2/1.11。
- 0.4.1：LTS、500 包、100 应用、自研桌面。

顺序由你按状态和依赖决定；不要为了排期跳过门禁。

---

## 11. 文档地图

| 文档 | 用途 |
|---|---|
| `PROJECT-STATUS.md` | 当前状态、完成标记、阻塞、交接 |
| `Documentation/development-standard.md` | 不写注释、测试门禁、子智能体规范、快进规则 |
| `Documentation/release-plan-0.1.8-0.4.1.md` | 18 个版本的更新与核验 |
| `Documentation/roadmap-to-distro.md` | 长期能力路线/发行版准备 |
| `Documentation/agent-onboarding.md` | 新 Agent/新成员入组 |
| `Documentation/network-lan.md` | 0.1.8 局域网连接目标与 `netup` 指令 |
| `Documentation/decisions.md` | 决策记录 |
| `releases/README.md`、`releases/INDEX.md` | 镜像目录与版本索引 |
| `releases/TEMPLATE/RELEASE.md`、`DIARY.md` | 发布记录/日记模板 |
| `tasks/ABI-V2-GAP.md` | ABI 缺口 |
| `tasks/TASK-BOARD.md` | 当前任务与 owner |
| `tasks/HANDOFF-TEMPLATE.md` | 交接模板 |
| `tasks/LAST-KNOWN-GOOD` | 最后可用点 |
| `tasks/AUTONOMOUS-HANDOFF.md` | 断点续跑 |

---

## 12. 总检查表

- [ ] 默认镜像不依赖 virtio/QEMU API
- [ ] 0.1.8 LAN：`netup` 获得真实 IP/网关/DNS，失败不写假地址
- [ ] 严格 VM Profile A/B 全过
- [x] ABI 1.2 冻结：202/202（2026-11-29）
- [x] ABI 1.3：216/216，v2 编号未变（2026-11-29）
- [x] ABI 1.4：224/224，v3 编号未变（2026-11-30）
- [x] ABI 1.5：225/225，v4 编号未变（2026-11-30）
- [x] ABI 1.7：228/228，v5/v6 编号未变（2026-11-30）
- [x] ABI 1.8：230/230，fchmodat2/sched_setaffinity（2026-12-01）
- [ ] 无空壳、无注释、无 TODO
- [ ] 测试证据完整
- [ ] 版本/阶段/等级一致
- [ ] PROJECT-STATUS 已更新
- [ ] HANDOFF 可续跑
- [ ] releases/<version>/ 完整

---

**一句话：按文档自主开发，按证据标记完成；板块完成就开下一个，五个月是上限不是下限。**
