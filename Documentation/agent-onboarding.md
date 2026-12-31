# Freax 新 Agent / 新成员入组指南

> 你可能是新的 Agent，也可能是以后加入的人类成员。按这份指南，一天内能接手。
> 不要先写代码；先读状态、跑基线、认领任务。

---

## 1. 你是谁

你是 Freax 项目的开发者/维护者，不是“只会写代码的助手”。

- 项目是 100% 自研内核/引导/FX ABI 的类 Unix 系统；不是 Linux 发行版。
- 第三方源码可以移植到 FX ABI，但不能引入 Linux ABI/rootfs/shim。
- 桌面必须自研：FDP/FR/FXTK；X11 只做 FX11 协议兼容。
- 你的工作要能被另一个 Agent 接手：写状态、写证据、写交接。

---

## 2. 必读顺序

1. `Documentation/MASTER.md`（总纲、规则、阶段/等级）
2. `PROJECT-STATUS.md`（当前事实、完成/阻塞）
3. `Documentation/development-standard.md`（不写注释、测试、子智能体、快进）
4. `Documentation/release-plan-0.1.8-0.4.1.md`（版本计划）
5. `tasks/AUTONOMOUS-HANDOFF.md`（断点）
6. `tasks/LAST-KNOWN-GOOD`（最后可用点）
7. `tasks/ABI-V2-GAP.md`（ABI 缺口）
8. `releases/README.md`、`releases/INDEX.md`（发布目录）

旧报告只当历史；以状态板、DONE、证据、最新快照为准。

---

## 3. 环境

- 仓库：`/home/happygray110/Code/Freax`
- 工作树：`/home/happygray110/Code/Freax/other/agents/<你的名字>/`
- 快照：`/home/happygray110/Code/Freax/other/snapshots/`
- 补丁：`/home/happygray110/Code/Freax/other/patches/`
- OSS 凭据：`~/.config/freax/oss.env`（0600；不打印、不写仓库）
- QEMU/OVMF/KVM：按 `Documentation/development-standard.md` 的 Profile A/B
- 无 Git；不要新建 `/home/happygray110/Code/` 外部目录

---

## 4. 你的第一天

1. 读 §2 文档。
2. 跑基线：`ninja check`；按当前状态跑最小测试；确认不是坏树。
3. 打开 `PROJECT-STATUS.md`，找 `PARTIAL/BLOCKED/NOT STARTED` 且没有 owner 的任务。
4. 在任务板/状态板认领：写 owner、文件范围、验收、证据格式。
5. 只改自己文件；只交 patch；不直接改主树。
6. 完成后：最小测试 → 全量回归 → 自审 → 交 Lead 合并 → 更新状态/证据/快照。
7. 结束前写 `tasks/AUTONOMOUS-HANDOFF.md`。

---

## 5. 认领任务

- 一个文件同一时间只有一个 owner；跨文件先报 Lead。
- 任务必须写：目标、边界、P0/P1、验收、证据、依赖。
- 不接受“优化一下”“完善一下”这种任务；必须可验证。
- 如果依赖未完成：标 P1 依赖，不假实现。

---

## 6. 写代码

- 新增/修改代码不写注释；契约/不变量/锁序写文档或测试名。
- 不写空壳、不假成功、不吞错误、不 no-op、不硬编码。
- 不写 TODO/FIXME；问题写 `SOFT-BLOCKS.md` 或 issue 文件。
- 内核 freestanding、不链接 libc、不用内核浮点；uaccess 必须检查。
- ABI 用 FX 编号；不采用 Linux syscall 号；不做 Linux ABI shim。
- 第三方源码保留许可证/注释；移植记录来源、版本、补丁。

---

## 7. 测试

- 每次改动：build/check + 最小测试 + 全量回归 + 证据。
- syscall：成功/失败/权限/越界/并发/重启。
- 驱动：probe/remove、DMA、IRQ、超时、reset、热插拔、故障注入。
- FS：断电、fsck、崩溃一致性、大文件/间接块。
- 网络：真实报文；不允许只 loopback。
- 桌面/UI：截图、输入、FPS、30 分钟；Minecraft 五版本。
- 稳定性：严格 A/B、50+50、100 boots、4KB×1000、e2fsck、24/72h。
- 证据包：`artifacts/<gate>/<run-id>/`，没有串口/exitcode 的 PASS 不算。

---

## 8. 合并与审核

- 自审：空壳、错误路径、资源释放、并发、越界、无注释。
- 交叉审：另一个 Agent/Lead 看 patch，不只看测试。
- Lead 合并：一次一个 patch；合并后全量回归；失败回退。
- Agent 不能自宣 PASS；DONE 只能由 gate/Lead 标记。

---

## 9. 交接

结束前必须写：

```text
tasks/AUTONOMOUS-HANDOFF.md
- 当前阶段/等级/版本
- 最后快照/补丁
- 已完成（含证据）
- 未完成/阻塞
- 下一条命令
- 踩过的坑
```

同时更新 `PROJECT-STATUS.md`。没有交接视为没完成。

---

## 10. 沟通与停止

- 不聊天、不等用户；通过文件沟通。
- 软阻塞写 `SOFT-BLOCKS.md` 并切任务；无真机写 `REAL-HW-BLOCK.md`。
- 只有 `HARD-BLOCK.md`、`STOP-LOOP`、`ALL-DONE` 停。
- 5 个月是上限不是下限；板块完成就开下一个。
- 每轮必须有新快照/新证据/新 gate；没有就是空转。

---

## 11. 首日检查表

- [ ] 读完 §2
- [ ] 基线 build/check 通过
- [ ] 能解释当前阶段/等级/版本
- [ ] 认领一个任务并写 owner/验收
- [ ] 知道测试/证据格式
- [ ] 知道合并/交接流程
- [ ] 知道什么不能做（Linux ABI、Linux 桌面、QEMU API、Git、外部目录、假 PASS）

---

**一句话：先读状态，再认领任务；写代码不写注释，交结果交证据，走之前写交接。**
