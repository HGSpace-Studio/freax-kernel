# Freax 统一开发标准

> 适用于 0.1.8 → 0.4.1 及之后所有版本、所有子智能体、所有模块。
> 与路线图冲突时，本标准优先；例外必须写进 `Documentation/decisions.md`。

---

## 0. 总则

1. **五个月是上限，不是最低工期。** 板块/版本提前完成，立刻进入下一板块；不许为了对齐日期故意拖时间。
2. **版本号是门禁的结果**，不是进度装饰。门禁未过就顺延，不降标准。
3. **稳定优先**：能跑不等于稳定；稳定是测出来的，不是写出来的。
4. **无空壳**：不返回假成功、不吞错误、不 no-op、不硬编码、不拿宿主输出冒充 guest。
5. **真机优先，QEMU 只做测试**：核心路径不得依赖 virtio/QEMU API；真机启动率是 KPI，不是版本门禁。
6. **无 Git**：快照 + 补丁 + SESSION-LOG；目录纪律见 §4。

---

## 1. 代码标准

### 1.1 不写注释

- **新增/修改代码不写注释**：不写 `//`、`/* */`、行尾说明、TODO/FIXME、注释掉的代码。
- 契约、不变量、锁序、失败路径写进 `Documentation/` 或测试名，不写进代码。
- 不为了删注释去改旧代码；旧注释保留。第三方源码保留上游注释与许可证。
- 汇编只保留必要的段/指令约束说明（写进文档）；不写装饰性注释。
- 文档仍然必须写；“不写注释”不等于“不写文档”。

### 1.2 无空壳

- 不允许 `return 0;` 假装成功、`-ENOSYS` 不记录、空函数体、假 dispatch。
- 不允许为了凑 ABI 数量加编号；每个调用必须有真实实现 + 测试。
- 依赖未实现的子系统，写 P1 依赖并记录，不假实现。
- 失败必须 fail closed；错误码、资源释放、并发、越界都要处理。

### 1.3 内核 / ABI

- freestanding C；内核不链接 libc、不用内核浮点。
- 关键不变量用 `_Static_assert` 固定：结构布局、栈大小、ABI 偏移。
- uaccess 必须检查用户指针；内核 buffer 不得直接当 user pointer。
- ABI 使用 FX 编号；不采用 Linux syscall 号；不提供 Linux ABI shim。
- ABI v3 目标 216/216；v2 的 202 个编号不变；struct/errno/flags 对齐；abi_calls --check；ABI diff + 文档。
- 每个 ABI 变更必须：实现、成功/失败/权限/越界/并发测试、文档、minor bump。

### 1.4 目录纪律

- 新工作树：`Freax/other/agents/<name>/`
- 新快照：`Freax/other/snapshots/`
- 新补丁：`Freax/other/patches/`
- 不在 `/home/happygray110/Code/` 下新建兄弟目录；不建 `Freax/Code/...` 嵌套路径。
- 构建/静态检查不得扫描 `other/`。

---

## 2. 测试标准

### 2.1 每次改动

1. 构建：`ninja` / `ninja check` 0 error。
2. 最小相关测试。
3. 全量回归：L2-L9、ABI、native apps、smp-user、c_boot。
4. 证据：串口、exitcode、summary、sha256；没有证据不算 PASS。

### 2.2 按子系统

| 子系统 | 必测 |
|---|---|
| syscall/ABI | 成功、失败、权限、越界、并发、重启；非法参数；资源释放 |
| 驱动 | probe/remove、DMA、IRQ、超时、reset、热插拔、故障注入 |
| 文件系统 | 断电、fsck、崩溃一致性、大文件/间接块、rename/unlink/rmdir/fsync |
| 网络 | 真实报文；IPv4/IPv6/TCP/UDP/UNIX；TLS handshake/证书；不允许只 loopback 自测 |
| 安全 | 负例、越权、越界、竞态、资源耗尽、fuzz、stub audit |
| 桌面/UI | 截图、输入、窗口、FPS、30 分钟无崩溃；Minecraft 五版本矩阵 |
| 包/生态 | verify、安装/升级/回滚、断网回退、签名篡改拒绝、guest smoke |

### 2.3 稳定性门禁

- 严格 VM Profile A/B；6/6 boot matrix。
- 50 冷 + 50 暖；100 次启动；TTY noise=0。
- 4KB 长命令 ×1000；0 drop、0 overrun。
- 安装/写盘/重启/再读；e2fsck 干净。
- 断电注入：安装/升级/回滚中 kill；恢复后 DB/文件一致。
- 8h burn-in + 24h soak；0.3.6 起 72h。
- 性能回退不超过 10%。

### 2.4 证据与判定

```text
artifacts/<gate>/<run-id>/
  meta.json        环境、命令、版本、快照 ID、时间
  serial.log       原始串口
  exitcode         退出码
  summary.json     逐项 PASS/FAIL/SKIP
  sha256.txt       产物哈希
```

- 无原始日志的 PASS 不算。
- SKIP 必须绑定 issue 与期限。
- 重试生成新 run-id，不覆盖旧证据。
- **禁止**：降阈值、删测试、手写 DONE、宿主输出冒充 guest、用旧门禁冒充新进展。

---

## 3. 子智能体规范

### 3.1 什么时候开启

- 任务独立、文件所有权清晰、可并行，才开子智能体。
- 共享文件、强依赖、小任务不拆；强行拆只会冲突。
- 项目范围扩大时才扩编；扩编也必须遵守本标准。新增需求先更新计划/所有权，再决定是否开子智能体，不因新增需求降低测试标准。
- 最多 2 层、最多 10 至 12 个并发；QEMU 最多 4 路。

### 3.2 角色

- **Lead/Integrator**：任务板、评审、合并、全量门禁、版本号；不包办所有代码。
- **A-J 工作流**：启动/存储/USB/网络/FS/安全 ABI/用户态/生态/测试/文档观测。
- 每个 agent 一个 workdir；只改自己负责的文件；只交 `diff -ruN` patch；不改主树。

### 3.3 协作与证据

- 任务板 + 文件所有权表；每 30 分钟更新；每 2 小时 checkpoint。
- 每个 agent 必须自测；Lead 复验；agent 不能自己宣布 PASS。
- 合并一次一个 patch；合并后全量回归；失败回退，不带病前进。
- 长测不重建 image；每个 QEMU 用独立 image copy；限制 CPU/RAM。
- 只通过文件沟通；不聊天、不等用户；软阻塞写 `SOFT-BLOCKS.md` 并切任务。
- 无真机写 `REAL-HW-BLOCK.md`；只有真正无法继续才写 `HARD-BLOCK.md`。

### 3.4 边界

- 不碰 OSS 除非凭据可用；只写 `freax/`；`cory/` 只读；不打印 key。
- 无 Git；不新建外部 Code 目录；不删除旧快照。
- 不降阈值、不删测试、不手写 DONE、不宿主冒充 guest。

---

## 4. 并行、合并与快进

### 4.1 并行

- 文件所有权先定，再并行；同一文件只能一个 agent 改。
- 构建/静态检查排除 `other/`；避免副本被编进内核。
- 并行 QEMU 用独立镜像；长测镜像只读，不重建。

### 4.2 合并

1. 接收 patch + 证据。
2. 在独立副本应用，跑最小测试。
3. 全量回归。
4. 通过后合并主树；失败回退并记录。
5. 合并后更新 SESSION-LOG/HANDOFF/快照。

### 4.3 快进规则（重点）

- **板块写完就开下一个板块，不要为了凑五个月故意拉长。**
- 版本日期是“最晚目标”，不是“最早允许”；提前完成是好事。
- 提前完成也必须：门禁全过、证据齐全、版本号按规则 bump；不许跳门禁抢版本号。
- 如果某板块被外部条件阻塞（真机/凭据/硬件），切到下一个独立板块，不空转。
- 如果 0.4.1 全部门禁提前完成，直接进入 POST-0.4.1 规划/下一阶段；不要停。
- 只有 HARD-BLOCK、STOP-LOOP、ALL-DONE 停；ALL-DONE 只在 POST-0.4.1 计划完成后写。

---

## 5. 版本与发布

- 状态：`dev` → `rc` → `stable` → `lts`；不跳级、不伪造。
- `version.h` 只在对应门禁全过后修改；0.1.7-rc 与 0.1.8-dev 分离。
- 发布目录：`releases/<version>/`，含 `image/`、`RELEASE.md`、`DIARY.md`、`GATE.md`、`SHA256SUMS`、`artifacts/`。
- `GATE.md` 逐项 PASS/FAIL/SKIP；没有证据的 PASS 不算。
- 真机启动率 40%→99% 是 KPI，不列入版本门禁；没有样本写“未统计”。
- 品牌：FREE · FREAK · UNIX；旧副标已清零，不重做。

---

## 6. 检查清单

### 6.1 写代码前

- [ ] 文件所有权明确
- [ ] 测试方案明确
- [ ] 无注释、无 TODO/FIXME
- [ ] 无空壳、无假成功
- [ ] 目录在 `Freax/other/` 或主树允许范围

### 6.2 合并前

- [ ] build/check 0 error
- [ ] 最小测试 + 全量回归
- [ ] 证据包完整
- [ ] ABI diff/文档已更新
- [ ] 未改阈值、未删测试

### 6.3 发布前

- [ ] G0 至 G8 全过
- [ ] 严格 VM 6/6 + 50+50 + 100 boots
- [ ] 4KB×1000、e2fsck、断电
- [ ] 24h/72h soak
- [ ] 无 QEMU API 审计
- [ ] `releases/<version>/` 完整
- [ ] 真机 KPI 记录（非门禁）

### 6.4 开子智能体前

- [ ] 任务独立、文件不重叠
- [ ] workdir 在 `Freax/other/agents/`
- [ ] 证据与停止条件明确
- [ ] Lead 合并路径明确
- [ ] 不违反 OSS/Git/目录边界

---

## 7. 例外

- 第三方源码保留许可证与上游注释；不适用“不写注释”。
- 迁移/兼容层必须写 `Documentation/decisions.md`，不能静默改标准。
- 安全修复可以先合入，但必须在 24 小时内补测试与文档。

---

## 8. 一句话

**写完一个板块就开下一个；五个月是上限，不是最低工期。不写注释、不写空壳、不造假 PASS，剩下的用证据说话。**
