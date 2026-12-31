# Freax 版本发布路线图 0.1.8 → 0.4.1

> 5 个月版本计划：每一版的技术跨越、更新内容、核验方式、发布物与开发日记

| 项 | 内容 |
|---|---|
| 文档版本 | 1.0 |
| 日期 | 2026-11-28 |
| 适用基线 | 0.1.8-dev（主树）/ 0.1.7-rc（独立 RC 树） |
| 计划周期 | 约 5 至 5.5 个月（2026-12 至 2027-05） |
| 终点版本 | 0.4.1 LTS |
| 版本控制 | 无 Git；快照 + 补丁 + 发布目录 |
| 参考文档 | `Documentation/MASTER.md`、`PROJECT-STATUS.md`、`Documentation/development-standard.md`、`Documentation/agent-onboarding.md`、`Documentation/roadmap-to-distro.md`、`tasks/ABI-V2-GAP.md`、`tasks/LAST-KNOWN-GOOD` |
| 当前阶段 | RC；L1 向 L2 过渡；0.1.8-dev / 0.1.7-rc；无 stable |

---

## 0. 文档定位

这不是“想做什么”的愿望清单，而是**版本合同**：每个版本写清楚“更新什么、怎么证明、发布什么、失败怎么办”。

计划跨度大、每版都有明显技术跨越，但必须遵守一条底线：

> **版本号是门禁的结果，不是开发进度的装饰。**

版本可以因为门禁未过而顺延；不允许为了赶日期降阈值、删测试、手写 DONE、把 QEMU 结果冒充真机。

### 0.1 三条前提

1. **非常强、非常稳定**：每个版本都要有回归、压力、长稳、故障注入、负例测试；不允许“主路径能跑”就算完成。
2. **QEMU 启动必须严格，符合 100% 实体机标准**：不使用最小配置；使用 q35/OVMF/KVM、NVMe、AHCI、xHCI、e1000e、4K 显示等真机仿真配置；QEMU 只是测试工具，不是运行前提。
3. **不依赖 QEMU API，一键实体机启动**：镜像不得依赖 virtio/QEMU 专属接口；提供一键写 USB/ISO 工具；实体机启动率从 40% 提升到 99% 作为发布 KPI，但**真机启动不列入版本核对项**，版本门禁以严格 QEMU 矩阵 + 代码/ABI/测试证据为准。

### 0.2 非目标

- 不使用 GNOME/KDE/XFCE/Wayland 合成器/Xorg 作为 Freax 桌面；X11 只做协议兼容。
- 不在本计划内承诺“所有硬件都支持”；只承诺 HCL 与驱动覆盖。
- 不承诺 Linux 二进制兼容；ABI 目标是源码移植基本工具。
- 不承诺 5 个月内完成 Linux 5.x 全量对标；0.4.1 是“5.x 级能力清单”的 LTS 基线。
- 不把“能编译”“能启动”“QEMU 能跑”当成“稳定”。

---

## 1. 三条铁律的落地方式

### 1.1 稳定优先：每版必须过的稳定性门禁

| 门禁 | 内容 | 判据 |
|---|---|---|
| S1 回归 | L2-L9、ABI、native apps、smp-user、c_boot | 全 PASS，无 SKIP 未记录 |
| S2 严格 VM | Profile A/B，各 50 冷 + 50 暖 | 100/100 启动，TTY noise=0 |
| S3 输入 | 4KB 长命令 ×1000 | 0 drop、0 overrun、hash 一致 |
| S4 持久化 | 安装/写盘/重启/再读 | e2fsck 干净，内容一致 |
| S5 断电 | 安装/升级/回滚中 kill QEMU | 恢复后 DB/文件一致，e2fsck 可修 |
| S6 长稳 | 8h burn-in + 24h soak；0.3.6 起 72h | 无 panic、无泄漏、无 FS 损坏 |
| S7 性能 | 启动、syscall、上下文切换、TCP/FS | 回退不超过 10% |
| S8 缺陷 | stub audit、fuzz、static、KASAN/lockdep | 0 个未记录空壳；0 个高危 |

任何一项失败，版本不发布。失败现场必须保留：image、串口、exitcode、sha256、复现命令。

### 1.2 QEMU 严格 = 实体机标准

禁止再用 `-m 2G -smp 2 -vga std` 这种最小配置当验收。固定两套 Profile：

**Profile A（现代机）**

```text
-machine q35
-bios OVMF.4m.fd
-accel kvm -cpu host（无 KVM 记 accel=tcg，不作为通过依据）
4 至 8 vCPU；4 至 8G
NVMe + AHCI
qemu-xhci + usb-kbd + usb-mouse
e1000e
2560x1440 或 3840x2160
ACPI
```

**Profile B（兼容机）**

```text
-machine q35 或 i440fx
SeaBIOS
2 至 4 vCPU；2 至 4G
AHCI
PS/2
e1000
1024x768 或 1920x1080
```

每版必须跑：

- 6 个 boot matrix：UEFI host / qemu64 / EPYC / Haswell；BIOS qemu64 / Nehalem。
- 50 冷 + 50 暖，100 次启动。
- 4KB 长命令 1000 次。
- 安装/升级/回滚/断电恢复。
- e2fsck、persistence、TTY noise=0。
- 24h soak（0.3.6 起 72h）。

### 1.3 不依赖 QEMU API，一键真机启动

**代码审计**

- 内核/引导不得依赖 `fw_cfg`、`vmport`、`qemu` 专用端口、`virtio` 才能启动。
- virtio 驱动可以保留为可选设备，但默认镜像与核心路径不得要求它。
- 不允许 hypervisor 检测改变核心行为；ACPI/PCI/标准设备是唯一路径。
- 审计命令：`grep -R "qemu\|fw_cfg\|vmport\|virtio"`，结果写进发布报告；virtio 仅允许出现在可选驱动目录。

**一键真机启动**

- 提供 `tools/mkusb.py` 或 `scripts/mkusb.sh`：选择 ISO/raw 镜像、校验 SHA256、写入 U 盘、二次校验。
- UEFI：ISO/Ventoy；BIOS：raw USB 或 hybrid ISO。
- 工具不调用任何 QEMU API；只做镜像写入与校验。
- 写入失败/掉盘/哈希不一致必须报错，不允许“看起来写完了”。

**真机启动率 KPI**

- 目标：从 40% 提升到 99%（按用户实际机器样本统计）。
- **不列入版本核对项**；只写进发布说明和季度报告。
- 统计口径：同一镜像、至少 10 台不同机器、记录机型/固件/失败阶段；不挑机器、不删失败样本。
- 没有真实样本时写“未统计”，不许编造 99%。

### 1.4 图形栈：自研桌面与渲染，X11 只做协议兼容

**原则**

- 不使用 GNOME、KDE、XFCE、Wayland 合成器或 Xorg 作为 Freax 桌面；不把 Linux 桌面当交付。
- 自研 **FDP**（Freax Display Protocol）、**FR**（Freax Render，2D/3D）、**FXTK**（Freax Toolkit）、桌面 shell 与合成器。
- X11 是协议，不是桌面：自研 **FX11** X11 协议服务端子集，让 X11 客户端源码移植后运行；需要 SHM、SCM_RIGHTS、事件、字体、剪贴板。
- 不移植 Xorg 作为桌面；X11 只做兼容网关。GTK/Qt 不作为默认工具包。
- 渲染路径：软件 2D 合成器/光栅先行，GPU/DRM 后置；不以 Mesa/OSMesa 作为桌面渲染器。

**阶段**

- 0.2.0：FDP/FX11 协议骨架；自研 FR 2D 矩形/字体 proof；不引入 Xvfb/Xorg 桌面。
- 0.2.1：自研 FR 2D 合成器；真实 X11 客户端；OpenAL 最小播放；GLX/GPU 后置。
- 0.3.3：FXTK + 自研桌面 shell/合成器；FX11 作为 X11 兼容网关；跑通 Minecraft 26.2/26.3/1.8.8/1.2/1.11。
- 0.4.0：自研桌面可用；X11 应用可跑；GPU 可选。

---

## 2. 统一核验体系（每版通用）

| 编号 | 门禁 | 内容 | 证据 |
|---|---|---|---|
| G0 | 构建 | clean build、`ninja check` 0/0、版本一致 | build.log、hash |
| G1 | 严格 VM | Profile A/B、6/6 boot matrix、50+50、100 boots | serial、meta.json |
| G2 | ABI | 216/216（ABI 1.3；v2 编号未变）、posixabi、abi_calls --check | run-id、summary |
| G3 | 功能 | 本版新增功能成功/失败/权限/越界/并发 | 测试日志 |
| G4 | 压力 | 8h burn-in、24h soak、断电注入、e2fsck | soak log |
| G5 | 安全 | SMEP/SMAP、KASLR、seccomp、capability、LSM、fuzz | 安全报告 |
| G6 | 可复现/供应链 | 两次构建同哈希、SBOM、签名、checksums | 哈希清单 |
| G7 | 无 QEMU 依赖 | 无 fw_cfg/vmport/qemu 专用路径；virtio 可选 | 审计报告 |
| G8 | 发布物 | ISO/IMG、RELEASE.md、DIARY.md、SHA256SUMS | releases/<ver>/ |
| G9 | 真机 KPI | 启动率样本、失败阶段 | 季度报告（非门禁） |

**证据格式**

```text
releases/<version>/
  image/               ISO/IMG（最终镜像）
  RELEASE.md           更新记录
  DIARY.md             开发日记
  SHA256SUMS           所有产物哈希
  artifacts/           串口、截图、测试摘要（小体积）
  GATE.md              本版门禁逐项 PASS/FAIL/SKIP
```

---

## 3. 版本总表（约 5 至 5.5 个月）

| 版本 | 目标日期 | 技术跨越 | 一句话 |
|---|---|---|---|
| 0.1.8 | 2026-12-05 | ABI 1.2 冻结（202）+ TLS/HTTPS + CPython + 真实 LAN | 从“能跑”到“能移植/能联网” |
| 0.1.9 | 2026-12-19 | 真机外设/网络 + 200 真 app | 外设与网络闭环 |
| 0.2.0 | 2027-01-02 | 自研显示协议 + X11 协议地基 + Java（内部地基） | 图形与运行时地基 |
| 0.2.1 | 2027-01-16 | 自研 2D 渲染 + X11 客户端 + OpenAL | 0.2 阶段首个对外版本 |
| 0.2.2 | 2027-01-30 | ext4/JBD2 + overlayfs | 4.x 文件系统 |
| 0.2.3 | 2027-02-06 | SMAP/KASLR/seccomp/LSM | 4.x 安全基线 |
| 0.3.0 | 2027-02-20 | cgroup/namespace/16 核 | 5.x 内核核心 |
| 0.3.1 | 2027-02-27 | USB storage/热插拔/多队列 | 驱动生态 |
| 0.3.2 | 2027-03-06 | IPv6/netfilter/TLS1.3 | 5.x 网络 |
| 0.3.3 | 2027-03-13 | 自研桌面 + Minecraft 五版本 | 第一个自研桌面 |
| 0.3.4 | 2027-03-20 | GCC/G++/Python/Java | 自举工具链 |
| 0.3.5 | 2027-03-27 | 500 包/仓库/维护者 | 包生态 |
| 0.3.6 | 2027-04-03 | ftrace/perf/72h soak | 可靠性与观测 |
| 0.3.7 | 2027-04-10 | 第二架构评估 | 多架构 |
| 0.3.8 | 2027-04-17 | 性能工程 | 性能基线 |
| 0.3.9 | 2027-04-24 | 安全认证准备 | 可复现/供应链 |
| 0.4.0 | 2027-04-30 | 自研桌面可用 + 5.x-level RC | 桌面/双架构/10 HCL |
| 0.4.1 | 2027-05-15 | LTS | 2 年 LTS 基线 |

> 日期是节奏目标，不是免死金牌。门禁未过就顺延；不允许降标准换日期。
>
> **反过来也成立：板块/版本提前完成，立刻进入下一板块，不要为了对齐 5 个月故意拖时间。5 个月是上限，不是最低工期。** 统一开发标准见 `Documentation/development-standard.md`。

---

## 4. 版本详细计划

### 4.1 0.1.8 — ABI 1.2 冻结 + 可信网络

**技术跨越**：从“系统调用子集”跨到“能源码移植基本工具”的 ABI；从“HTTP 包仓库”跨到“TLS/HTTPS 可信仓库”；从“QEMU user NAT 能 ping”跨到“真实 LAN 能拿 IP/DNS”。

- **ABI**：170 → 202/202 真实实现，**ABI 1.2 于 2026-11-29 冻结**（symlink/link/readlink、memfd、mlock、sigqueue、seccomp、exit_group、finit_module 等已交付）；每个成功/失败/权限/越界/并发/重启；冻结后改编号/结构/语义必须升 minor 并重跑全套门禁。
- **内核/VFS**：symlink/link/readlink 已交付（ramfs/ext2、路径跟随深度 8、ext2 快符号链接、硬链接、link→symlink EPERM）；冻结后不改语义。
- **网络**：TLS record/handshake/X.509/证书校验；HTTPS OSS 安装；TLS 1.2 起步，1.3 可后置。阶段限制：HTTPS 已支持主机名+SNI+用户态 DNS（`/etc/freax/resolv.conf` 或 DHCP DNS）；CA 仍测试根，生产 CA bundle 是 0.1.8 收口项，未完成不得宣称生产 HTTPS。
- **局域网**：新增用户指令 `netup`（别名 `lan`）：有线链路 up 后跑 DHCP，打印 IP/掩码/网关/DNS/租期；`netinfo` 显示 DHCP DNS；真实 LAN 或宿主有线桥接下取得 LAN 地址并解析域名。规范见 `Documentation/network-lan.md`；不新增 ABI 1.2 调用，用 `/proc/net/{lease,dhcp}`。QEMU user NAT 只算烟测，不算 LAN 门禁。
- **用户态**：CPython 3.12.7 最小集（先拉源码，按 `compat/pyport` 补丁 cross build，`python3 -c` + 3 个真实脚本）；50 个真实 FX ABI 应用；fxlibc POSIX 补齐。
- **安全**：SMAP 启动；seccomp 基础；stub audit 0 未记录。
- **门禁**：ABI 202/202（1.2）；HTTPS repo 以主机名+DNS+SNI 安装（生产 CA 另列）；Python `-c` + 3 脚本；`netup` 在真实 LAN/有线桥接取得 IP/DNS 并解析域名（无环境记 SKIP 绑 issue）；**发布镜像** strict A 50+50 + strict B 50+50；24h soak；无 QEMU 专用依赖。
- **发布物**：`releases/0.1.8/`；ISO/IMG、RELEASE.md、DIARY.md、SHA256SUMS。
- **风险/退路**：TLS 与 CPython 可能拖期；宿主只有 Wi-Fi 时无法桥接，LAN 门禁记 SKIP 并绑 issue/期限，不能拿 NAT 冒充；ABI 1.2 已冻结，只做语义修正；0.1.8 可拆 0.1.8-rc / 0.1.8。

**开发日记（发布时替换真实记录）**：  
“今天把 ABI 从 170 推到 200，最难的并不是写 dispatch，而是每个失败路径都要有理由。TLS 第一次握手成功时，串口里只有一行 `handshake ok`，但那一行比任何版本号都重。”

### 4.2 0.1.9 — 真机外设与网络闭环

**技术跨越**：从“QEMU 外设”跨到“真机常见外设”；从“IPv4 可用”跨到“IPv6 实际收发”。

- **存储**：AHCI/NVMe 错误路径、USB mass storage、热插拔、e2fsck。
- **网络**：IPv6 NDP/ICMPv6/TCP6/UDP6、DHCPv6/静态；e1000e/r8169 真机驱动；LAN DHCP/静态/ping/HTTP。
- **输入/显示**：xHCI 键鼠热插拔；GOP/VBE 原生分辨率。
- **ABI**：1.2 冻结检查（202/202）；语义 diff；文档。
- **应用**：200 个真实 FX ABI 包，其中至少 50 个独立应用；dev/source 包单独统计。
- **门禁**：USB storage、IPv6 ping/TCP、200 包 verify、strict A/B、24h soak。
- **风险/退路**：Wi-Fi 不在 1.0；只有 Wi-Fi 的机器 HCL 标“离线”，不假装联网。

**开发日记**：  
“USB 盘第一次在真机上被识别时，我盯着 `blk: sdb` 看了很久。它只是一行日志，但意味着 Freax 不再只认识 QEMU 给的设备。”

### 4.3 0.2.0 — 自研显示协议 + X11 协议地基 + ABI v2 冻结

**技术跨越**：从“终端 OS”跨到“自研显示协议/合成器骨架 + X11 协议子集”，不引入 Linux 桌面；FX ABI v2 正式冻结。

- **ABI**：UNIX socket/SCM_RIGHTS、shared memory、mmap/mremap/msync、epoll/poll、futex/pthread、signals、dlopen/TLS、locale、ioctl、mman flags；ABI v2 200+ 冻结。
- **图形**：FDP 显示协议骨架、framebuffer/DRM 抽象、自研 FR 2D 矩形/字体 proof；FX11 X11 协议子集（窗口/事件/矩形）。
- **运行时**：JamVM/OpenJDK Zero HelloWorld；CPython 基础库。
- **明确边界**：不引入 Xvfb/Xorg/GNOME/KDE/Wayland 作为桌面；不以 Mesa/OSMesa 作为桌面渲染器；GLX/全 GPU 后置。
- **门禁**：FX11 X11 client、FR 2D proof、Java HelloWorld、ABI v2 冻结、strict A/B、24h soak。
- **风险/退路**：自研 X11 协议与渲染是长杆；Xorg/Wayland/GTK 不引入；GLX/全 GPU 后置；0.2.0 只做 readiness + proof。

**开发日记**：  
“X11 的第一个窗口不是黑色，是一块 320×200 的纯色矩形。它很丑，但那是 Freax 第一次不是用字符和人说话，而且这块矩形是 FR 自己画出来的。”

### 4.4 0.2.1 — 自研 2D 渲染 + X11 客户端 + OpenAL proof

**技术跨越**：从“能画一个矩形”跨到“自研 FR 2D 合成器 + 真实 X11 客户端 + OpenAL 最小播放”，仍然不套 Linux 桌面。

- **X11**：FX11 自研 X11 服务端子集；窗口、事件、剪贴板、SHM、SCM_RIGHTS；一个真实 X11 client；不移植 Xorg/Xvfb。
- **渲染**：FR 2D 合成器（damage、alpha、缩放、裁剪、字体）；软件光栅；FX3D 可选 proof；不以 Mesa/OSMesa 作为桌面渲染器。
- **OpenAL**：OpenAL Soft null/file 后端；最小 PCM 播放；HDA/USB audio 后置。
- **Java**：JamVM 基础类库；AWT/Swing 不承诺。
- **门禁**：X11 客户端截图、FR 2D 渲染、音频文件播放、strict A/B、24h soak。
- **风险/退路**：GLX、全 GPU、HDA 后置；proof 不等于全支持；X11 只做协议兼容，不做 Linux 桌面。

**开发日记**：  
“音频第一次从文件后端出声时，我在凌晨把同一段 PCM 听了三遍。它不是音乐，但它是 Freax 自己的声音；窗口也是 FR 自己合成的，不是借来的桌面。”

### 4.5 0.2.2 — 4.x 文件系统

**技术跨越**：从“ext2 + fsck”跨到“ext4 rw + JBD2 + overlayfs/squashfs”。

- **ext4/JBD2**：日志回放、崩溃一致性、fsck、断电恢复；ext2 继续作为安装盘。
- **VFS**：symlink/hardlink/xattr/ACL/inotify、rename/unlink/rmdir/fsync 完整语义。
- **镜像**：squashfs（Live）、overlayfs（只读根/回滚）、tmpfs。
- **配额/统计**：磁盘配额、statfs/fstatfs、syncfs。
- **门禁**：断电注入、e2fsck、overlay 挂载/回滚、strict A/B、24h soak。
- **风险/退路**：JBD2 是长杆；ext2 仍是 0.2.2 的可靠安装盘。

**开发日记**：  
“JBD2 回放第一次在断电后把文件救回来时，我才敢把 ext2 从‘唯一可靠’改成‘可靠之一’。”

### 4.6 0.2.3 — 4.x 安全基线

**技术跨越**：从“ASLR/SMEP 局部”跨到“SMAP/KASLR/seccomp/capability/LSM/audit 成套”。

- **CPU/内存**：SMAP、KASLR、ASLR 完整；W^X；栈保护。
- **过滤**：seccomp-bpf（KILL/ERRNO/TRACE/ALLOW）；capability 20+；LSM hook；审计。
- **模块/包**：模块签名、包签名、密钥轮换与吊销流程。
- **测试**：负例、越权、越界、竞态、资源耗尽、fuzz。
- **门禁**：安全测试全过；stub audit 0；strict A/B；24h soak。
- **风险/退路**：KPTI 视性能决定；不把自研 CSPRNG 称为认证密码模块。

**开发日记**：  
“安全不是把 flag 打开。第一次用 seccomp 拦住一个越权调用时，我才觉得‘默认不信任’这句话有重量。”

### 4.7 0.3.0 — 5.x 内核核心

**技术跨越**：从“单机单用户”跨到“资源控制 + 隔离 + 多核扩展”。

- **cgroup v2 子集**：cpu/memory/pids/io；PSI 基础。
- **namespace**：pid/mnt/net/user；rlimit；OOM killer。
- **SMP**：16+ 核、负载均衡、IPI、TLB shootdown、RCU、lockdep、KASAN 等价。
- **调度/内存**：CFS/RT、页回收、swap 可选、NUMA 评估。
- **门禁**：cgroup/namespace 测试、16 核 QEMU、24h soak、无 panic。
- **风险/退路**：swap/NUMA 可后置；先把 cgroup/namespace 做对。

**开发日记**：  
“16 个核同时启动的那次，串口里每一行 `cpu online` 都像一次心跳。多核不是数字，是不再让一个核替所有人扛。”

### 4.8 0.3.1 — 驱动生态

**技术跨越**：从“能识别设备”跨到“热插拔 + 多队列 + 错误恢复”。

- **存储**：NVMe 多队列/PRP list/错误恢复；AHCI 热插拔；USB storage。
- **USB**：xHCI 多设备、热插拔、USB3；HID 键鼠并存。
- **网络**：e1000e/r8169 真机；PCIe 资源管理；MSI/MSI-X 评估。
- **门禁**：QEMU 设备矩阵 + 真机 KPI（非门禁）；strict A/B；24h soak。
- **风险/退路**：USB4/Thunderbolt、Wi-Fi 后置；不承诺全驱动。

**开发日记**：  
“热插拔第一次在运行中识别到新盘时，我没有重启。那一刻我知道，Freax 开始像个真正的系统，而不是一次性的演示。”

### 4.9 0.3.2 — 5.x 网络

**技术跨越**：从“IPv6 能 ping”跨到“IPv6 双栈 + netfilter/netlink + TLS1.3 + 性能”。

- **协议**：IPv6 NDP/DHCPv6/ICMPv6/TCP6/UDP6；UNIX socket 完整；socket 选项。
- **过滤/管理**：netfilter 基础（filter/NAT）、netlink、路由表。
- **TLS**：TLS1.3、证书链、SNI、ALPN；HTTPS 仓库。
- **性能**：TCP 吞吐/延迟；epoll 扩展；多队列网卡。
- **门禁**：IPv6 实际收发、netfilter、TLS1.3、吞吐 ≥ 同环境 Linux 70%。
- **风险/退路**：Wi-Fi 仍后置；不把“能握手”当“全协议栈”。

**开发日记**：  
“双栈第一次同时 ping 通 v4 和 v6 时，我把两条命令并排放在屏幕上看了很久。网络不是一条线，是两张网。”

### 4.10 0.3.3 — 自研桌面预览 + Minecraft 五版本

**技术跨越**：从“终端/单个 X client”跨到“自研 FDP/FR/FXTK 桌面会话”，并在自研桌面上跑起 Minecraft；X11 只做兼容网关。

- **合成器**：FDP 显示协议 + FR 2D 合成器；窗口、输入、焦点、剪贴板、字体；不使用 Wayland/GNOME/KDE。
- **工具包**：FXTK 最小控件、布局、主题；不使用 GTK/Qt。
- **X11**：FX11 作为 X11 兼容网关，让 X11 应用运行；不移植 Xorg 作为桌面。
- **应用**：自研文件管理器、终端、编辑器、图片查看器；150 应用。
- **Minecraft 验证（硬要求）**：
  - 版本：Minecraft Java Edition **26.2、26.3、1.8.8、1.2、1.11**，全部在自研桌面运行。
  - 运行环境：Java 8（1.2/1.8.8/1.11）+ Java 21（26.2/26.3）；LWJGL/GLFW/OpenAL；OpenGL 2.1（旧版）/3.2+（26.x）通过 FR/FXGL 或 FX11 GLX 兼容路径。
  - HMCL 最新版只作可选对照，不作为依赖；验收以自研启动器或直接启动为准，可完全不用 HMCL。
  - 验收：进主菜单、创建/加载世界、地形渲染、移动/视角、放置/破坏、音频、保存/退出；1280×720 ≥30 FPS；连续 30 分钟无崩溃。
  - 证据：每版截图/录像、串口日志、Java/GL/OpenAL 版本、FPS、世界存档读回。
  - 在线登录/微软认证 P1；0.3.3 以离线模式/本地世界为门禁，不拿“能登录”冒充“能玩”。
- **门禁**：自研桌面会话截图、X11 应用、键鼠、窗口管理、Minecraft 五版本全 PASS、strict A/B、24h soak。
- **风险/退路**：桌面稳定是 2.0；0.3.3 只做预览；Minecraft 依赖 Java 8/21、LWJGL、OpenGL/GLX、OpenAL，任一项未就绪就顺延，不伪造；GLX/GPU 后置。

**开发日记**：  
“第一个窗口能拖动时，我下意识去点右上角的关闭按钮。它还不在，但我知道下一步该做什么了；这次窗口是 FR 画的，不是借 Linux 桌面的。”

### 4.11 0.3.4 — 自举工具链

**技术跨越**：从“TCC”跨到“GCC/G++/Python/Java 自举”。

- **工具链**：binutils、GCC C、G++/libstdc++ 子集、make/cmake、CPython、JamVM。
- **自举**：stage0 → stage1 → stage2；三段哈希。
- **应用**：200 真 app；SDK；移植指南。
- **门禁**：guest 内编译/运行；三段自举；strict A/B；24h soak。
- **风险/退路**：HotSpot、完整 libstdc++ 后置；TCC 保留为兜底。

**开发日记**：  
“GCC 第一次在 Freax 里编译出 GCC 时，我没有欢呼，只是把同一份源码又编了一遍，确认不是巧合。”

### 4.12 0.3.5 — 包生态

**技术跨越**：从“50/200 包”跨到“500 包 + 仓库 + 维护者”。

- **包管理**：依赖求解、事务、升级/回滚、签名、SBOM、可复现。
- **仓库**：stable/testing、镜像、OSS `freax/`、Cory 格式适配（有样本才做）。
- **维护者**：包规范、CI、审核、回滚。
- **门禁**：500 包 verify；安装/升级/回滚；断网回退；签名篡改拒绝。
- **风险/退路**：200 真 app 优先；dev/source 包单独统计。

**开发日记**：  
“第 500 个包通过 verify 时，仓库里没有掌声。但我知道，从这一版起，Freax 不再只是内核，它开始有自己的货架。”

### 4.13 0.3.6 — 可靠性与观测

**技术跨越**：从“能跑 24h”跨到“可观测、可复现、可诊断”。

- **追踪**：ftrace 子集、perf 计数、sysrq、coredump、panic 分析。
- **测试**：fuzz、static、KASAN/lockdep、故障注入、72h soak、1000 boots。
- **性能**：启动、syscall、调度、IO、网络基线。
- **门禁**：72h soak、1000 boots、0 panic/泄漏/FS 损坏。
- **风险/退路**：72h 是墙钟，不能压缩；排期要留足。

**开发日记**：  
“72 小时 soak 结束的那天，我先看的是 `free`，不是版本号。内存没有慢慢漏下去，这比任何庆祝都踏实。”

### 4.14 0.3.7 — 第二架构评估

**技术跨越**：从“x86_64 单架构”跨到“HAL + 第二架构可行性”。

- **HAL**：中断、MMIO、定时器、PCI、显示、输入抽象。
- **第二架构**：ARM64 或 RISC-V 评估；QEMU 启动 proof；不承诺完整支持。
- **门禁**：HAL 文档、第二架构 boot proof、x86 回归。
- **风险/退路**：第二架构完整支持是 2.0；0.3.7 只做评估。

**开发日记**：  
“第一次在第二架构上看到 banner 时，我没有把它叫‘支持’。它只是证明，Freax 的骨架不是只为一个 CPU 长的。”

### 4.15 0.3.8 — 性能工程

**技术跨越**：从“能跑”跨到“有性能预算”。

- **CPU/调度**：上下文切换、syscall、调度延迟、SMP 扩展。
- **IO/FS**：块层、页缓存、ext4、NVMe 队列。
- **网络**：TCP/UDP 吞吐、延迟、epoll。
- **门禁**：启动 <5s、syscall/切换预算、TCP/FS ≥ Linux 70%、回退 <10%。
- **风险/退路**：性能不为跑分牺牲稳定；回退必须可见。

**开发日记**：  
“优化后 syscall 快了一点，但我更在意的是 p99 没有变差。平均值会骗人，尾部不会。”

### 4.16 0.3.9 — 安全认证准备

**技术跨越**：从“安全功能”跨到“可复现、可追溯、可响应”。

- **可复现**：三台机器同哈希；源码/工具链/环境固定。
- **供应链**：SBOM、provenance、签名、密钥轮换、CVE 流程。
- **审计**：外部安全审计、fuzz 报告、漏洞披露。
- **门禁**：可复现、SBOM、CVE 基线、审计问题闭环。
- **风险/退路**：认证不是自封；没有外部审计就写“未认证”。

**开发日记**：  
“把构建环境钉死之后，两次构建终于给出同一个哈希。那一刻我知道，‘可复现’不是口号，是别人能重走你的路。”

### 4.17 0.4.0 — 自研桌面可用 + 5.x-level RC

**技术跨越**：从“能力清单”跨到“自研桌面可用 + 5.x 级 RC”；X11 应用通过 FX11 兼容网关运行，不引入 Linux 桌面。

- **桌面**：FDP/FR/FXTK 自研桌面可用；应用套件、输入/字体/主题；X11 应用通过 FX11 运行。
- **架构**：x86_64 + 第二架构 proof（完整支持视进度）。
- **生态**：500 包、100 应用、维护者流程。
- **HCL**：10 台（KPI，非门禁）；QEMU 严格矩阵。
- **门禁**：全量回归、72h soak、性能、安全、可复现、发布检查表。
- **风险/退路**：RC 可以带已知问题，但必须列出；不写 stable；GPU/GLX 可选，不套 Linux 桌面。

**开发日记**：  
“RC 那天，桌面上的窗口、终端里的 `uname`、仓库里的包，第一次看起来像同一个系统。窗口是 FR 画的，X11 程序只是客人。”

### 4.18 0.4.1 — LTS

**技术跨越**：从“RC”跨到“2 年 LTS 基线”。

- **LTS**：2 年维护、CVE 响应、稳定分支、升级路径。
- **桌面**：自研 FDP/FR/FXTK 桌面进入 LTS；X11 应用通过 FX11 运行；不引入 Linux 桌面。
- **发布**：签名 ISO/IMG、SBOM、checksums、release notes、镜像。
- **生态**：500 包、100 应用、外部维护者、移植指南。
- **门禁**：发布检查表全过；72h soak；可复现；安全审计；文档完整。
- **风险/退路**：LTS 不是“永不变”；安全补丁与硬件支持按分支走。

**开发日记**：  
“0.4.1 不是终点。它只是第一次，我可以把一张 ISO 交给别人，说：这是 Freax，它能自己站起来。”

---

## 5. 发布目录规范

```text
releases/
  README.md                 目录说明、命名、写入规则
  INDEX.md                  所有版本索引
  TEMPLATE/
    RELEASE.md              更新记录模板
    DIARY.md                开发日记模板
  0.1.8/
    image/                  freax-0.1.8.iso / .img
    RELEASE.md
    DIARY.md
    SHA256SUMS
    GATE.md
    artifacts/              serial.log、screenshots、summary.json
  0.1.9/
  ...
  0.4.1/
```

规则：

- 每个版本一个目录；镜像放 `image/`，不覆盖旧版本。
- `SHA256SUMS` 覆盖镜像、SBOM、checksums。
- `GATE.md` 逐项 PASS/FAIL/SKIP；没有证据的 PASS 不算。
- `RELEASE.md` 写：更新、ABI、驱动、破坏性变更、已知问题、升级方式。
- `DIARY.md` 写：这一版最难的事、失败过什么、为什么坚持；发布时替换为真实记录。
- 镜像可以很大；本目录不依赖 Git，按磁盘/OSS 归档。

---

## 6. 五个月周计划

| 周 | 日期 | 版本 | 重点 |
|---|---|---|---|
| W1 | 2026-11-30 | 0.1.8 | ABI 1.2 冻结、TLS、Python、LAN `netup`、50 app |
| W2 | 2026-12-07 | 0.1.8 硬化 | 严格 VM、ABI 负例、24h |
| W3 | 2026-12-14 | 0.1.9 | USB storage、IPv6、200 app |
| W4 | 2026-12-21 | 0.1.9 硬化 | 真机 KPI、网络、稳定性 |
| W5 | 2026-12-28 | 0.2.0 | 自研显示/X11 协议、Java、ABI v2 冻结 |
| W6 | 2027-01-04 | 0.2.0 硬化 | FDP/FX11 proof、Java proof |
| W7 | 2027-01-11 | 0.2.1 | 自研 FR 2D、X11 客户端、OpenAL |
| W8 | 2027-01-18 | 0.2.1 硬化 | 图形/音频 proof、24h |
| W9 | 2027-01-25 | 0.2.2 | ext4/JBD2、overlayfs |
| W10 | 2027-02-01 | 0.2.3 | SMAP/KASLR/seccomp/LSM |
| W11 | 2027-02-08 | 0.2.3 硬化 | 安全负例、fuzz |
| W12 | 2027-02-15 | 0.3.0 | cgroup/namespace/16 核 |
| W13 | 2027-02-22 | 0.3.1 | USB storage/热插拔/多队列 |
| W14 | 2027-03-01 | 0.3.2 | IPv6/netfilter/TLS1.3 |
| W15 | 2027-03-08 | 0.3.3 | 自研桌面 + Minecraft 五版本 |
| W16 | 2027-03-15 | 0.3.4 | GCC/G++/Python/Java |
| W17 | 2027-03-22 | 0.3.5 | 500 包/仓库 |
| W18 | 2027-03-29 | 0.3.6 | ftrace/perf/72h |
| W19 | 2027-04-05 | 0.3.7 | 第二架构评估 |
| W20 | 2027-04-12 | 0.3.8 | 性能 |
| W21 | 2027-04-19 | 0.3.9 | 可复现/供应链 |
| W22 | 2027-04-26 | 0.4.0 | 5.x-level RC |
| W23 | 2027-05-03 | 0.4.1 | LTS 候选 |
| W24 | 2027-05-10 | 0.4.1 | LTS 发布 |

实际排期以门禁为准；滑期不降标准。

---

## 7. 风险与决策

| 风险 | 概率 | 影响 | 缓解 |
|---|---|---|---|
| 5 个月排期过紧 | 高 | 高 | 版本可顺延；先保 0.2.0/0.3.0/0.4.0 大跨越 |
| 自研渲染/X11 协议依赖过深 | 高 | 高 | FR 2D + FX11 子集先行；Xorg/Wayland/GTK 不引入；GPU/GLX 后置 |
| Minecraft 五版本依赖 Java/GL/AL | 高 | 高 | 0.2.x 先完成 Java 8/21、GL/GLX、OpenAL、输入；0.3.3 可顺延，不伪造 |
| JBD2 复杂 | 高 | 高 | ext2 继续作为可靠安装盘；JBD2 独立门禁 |
| seccomp/LSM 安全边界 | 高 | 高 | 负例、fuzz、外部审计；不假 PASS |
| 真机 KPI 样本不足 | 中 | 中 | KPI 不入门禁；如实写“未统计” |
| 500 包质量参差 | 中 | 中 | 包 verify、guest smoke、维护者审核 |
| 无 Git/快照纪律 | 中 | 中 | other/ 目录、SHA、SESSION-LOG |
| 第二架构拖慢主线 | 中 | 中 | 只做 proof，不承诺完整 |

**决策记录**

- 真机启动率是 KPI，不是版本门禁；版本门禁以严格 QEMU 矩阵 + 代码/ABI/测试证据为准。
- 不依赖 QEMU API；virtio 只作可选驱动。
- ABI 目标 ≥200，实际 ABI 1.2=202 已冻结；Linux ABI 只做源码移植，不做二进制兼容。
- 0.4.1 是 LTS 基线，不是“Linux 5.x 逐项等价”。

---

## 8. 附录

### 8.1 严格 QEMU 启动命令（示例）

```bash
GDK_BACKEND=x11 DISPLAY=:1 qemu-system-x86_64 \
  -name FreaxGate \
  -machine q35 -cpu host -accel kvm \
  -bios /usr/share/OVMF/x64/OVMF.4m.fd \
  -m 4G -smp 4 \
  -cdrom build/freax-<version>.iso -boot d \
  -vga std -display gtk \
  -netdev user,id=n0 -device e1000e,netdev=n0
```

BIOS：

```bash
qemu-system-x86_64 -name FreaxGateBIOS \
  -machine q35 -cpu max -m 2G -smp 2 \
  -cdrom build/freax-<version>.iso -boot d \
  -vga std -display gtk
```

### 8.2 无 QEMU API 审计

```bash
grep -RIn "qemu\|fw_cfg\|vmport\|hyperv" arch kernel mm fs drivers net include \
  --exclude-dir=virtio
```

- 只允许可选 virtio 驱动目录出现 virtio；
- 不允许核心启动路径读 fw_cfg/vmport；
- 审计结果写入 `GATE.md`。

### 8.3 一键写 U 盘

```bash
python3 tools/mkusb.py --image releases/<version>/image/freax-<version>.iso --device /dev/sdX
```

要求：二次确认、SHA256、写后校验、失败报错；不调用 QEMU API。

### 8.4 发布检查表

- [ ] G0 构建/check
- [ ] G1 严格 VM 6/6 + 50+50 + 100 boots
- [x] G2 ABI 202/202（1.2 冻结）+ 负例
- [ ] G3 LAN `netup` 真实 IP/网关/DNS + 负例
- [ ] G3 本版功能
- [ ] G4 24h/72h soak + 断电
- [ ] G5 安全/fuzz
- [ ] G6 可复现/SBOM/签名
- [ ] G7 无 QEMU API
- [ ] G8 releases/<version>/ 完整
- [ ] 真机 KPI 记录（非门禁）

### 8.5 每版 RELEASE.md 模板

见 `releases/TEMPLATE/RELEASE.md`。

### 8.6 每版 DIARY.md 模板

见 `releases/TEMPLATE/DIARY.md`。
