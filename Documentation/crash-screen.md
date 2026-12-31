# Freax 崩溃界面：黑屏、kernel / System 前缀

Freax 不使用蓝屏，也不复制 Linux 的 oops 文本流。当前实现（2026-12-31 起）：
内核 panic 与用户态崩溃都是**纯黑屏幕**，顶部固定文字
`Your system has encountered a problem :(`。

- 内核崩溃：错误码行带 `kernel ` 前缀，例如 `kernel FX-CPU-2002`。
- 用户态崩溃：错误码行带 `System ` 前缀，例如 `System FX-USER-6051`。

内核黑屏由 `kernel/panic.c` + `arch/x86_64/kernel/console.c::console_stop_page()` 绘制；
用户态黑屏由 `usr/desktop.c::draw_blue_screen()` 绘制（函数名保留历史名称，实际已是黑屏），
由桌面守护在应用连续崩溃 3 次或 exec 失败（退出码 127）时进入。进入前桌面守护先按退避
自动重启应用尝试修复（`desktop: auto repair attempt=N`）；仍失败后显示黑屏，倒计时 6 秒
自动调用 `FX_reboot` 从引导阶段重新启动，按任意键可立即重启。普通 CLI 进程的单次
段错误只终止该进程并保留信号语义，不冻结整个系统。

下面的二维码与深色仪表盘设计稿保留为后续增强方案；当前版本先保证文字、颜色、代码前缀
与串口记录一致，并可通过 `tests/desktop_recovery.py` 回归。

## 设计稿（历史增强方案）

## 设计稿

已选定：**第一套深色主方案**。纸墨版保留为备选。

主方案：深色仪表盘，红色只用于错误代码与停止标记。

![Freax STOP 主方案](../design/crash/stop-ink.png)

备选方案：纸墨版，适合打印、高亮环境和无障碍阅读。

![Freax STOP 纸墨版](../design/crash/stop-paper.png)

两份设计稿里的二维码都是真实可扫描的；内容为本文定义的 v1 报告格式。
可用 `zbarimg design/crash/stop-ink.png` 验证。

## 页面结构

| 区域 | 内容 | 规则 |
|---|---|---|
| 顶栏 | `FREAX STOP`、内核版本、ABI、CPU 数 | 固定，不滚动 |
| 错误代码 | `FX-CPU-2018` 等 | 最大字号；必须可肉眼抄写 |
| 标题 | 「内核停止」/「启动停止」 | 使用用户语言，不用 oops 术语 |
| 一句话原因 | 例如“处理器触发不可恢复异常，系统已冻结” | 不超过 40 个汉字 |
| 结构化详情 | 原因、RIP、任务、构建、时间 | 代码、寄存器用等宽字体 |
| 二维码 | 扫描读取完整报告 | 至少 360 px；ECC M；静区 3 模块 |
| 三步恢复 | 扫码 → 强制重启 → 提交报告 | 固定顺序，不写“请联系管理员”这种空话 |
| 页脚 | 报告落盘路径、串口回退说明 | 没有落盘时明确说明只存在二维码/串口 |

排版遵循 8 px 网格。1920×1080 为主要目标；宽度低于 1280 时二维码移到详情下方；
低于 1024 或没有 framebuffer 时退化为串口/文本模式，不尝试画二维码。

## 文案原则

- 说事实：`RIP=0xffffffff8021a4c9`，不说“出了点小问题”。
- 说动作：扫码、长按电源、附代码；不要求用户理解内核内部。
- 不承诺未完成的能力：二维码只携带能装下的报告，完整转储见落盘文件或串口。
- 不显示密码、密钥、用户文件内容；只保留路径、寄存器、调用栈和最近日志尾部。
- 崩溃页不自动重启、不自动上传、不自动写未挂载的文件系统。

## 错误代码

完整目录见 [error-codes.md](error-codes.md)，机器可读版本为
[error-codes.tsv](error-codes.tsv)。当前目录覆盖全部内核 `panic()` /
`panic_regs()` 停点，并预留文件系统、驱动、网络、安全与 ABI 号段。

格式：

```text
FX-<AREA>-<NNNN>
```

| 号段 | 子系统 | 例子 |
|---|---|---|
| 1001-1099 | BOOT | `FX-BOOT-1004` 引导内存地图为空 |
| 2001-2099 | CPU | `FX-CPU-2018` 通用保护异常 |
| 3001-3099 | MEM | `FX-MEM-3009` buddy 双重释放 |
| 4001-4099 | SCHED | `FX-SCHED-4005` 退出时没有当前任务 |
| 4501-4599 | LOCK | `FX-LOCK-4503` 循环锁依赖 |
| 6001-6099 | USER | `FX-USER-6002` fork 缺少用户帧 |
| 7001-7099 | FS | 预留 |
| 8001-8099 | DRV | 预留 |
| 8501-8599 | NET | 预留 |
| 9001-9099 | TEST | ktest 故障夹具，不面向用户 |
| 9501-9599 | SEC | SMEP/SMAP、签名、W^X |
| 9601-9699 | ABI | 启动 ABI 与派发表 |
| 9999 | PANIC | 未分类兜底 |

普通系统调用错误继续返回 FX errno（`-ENOENT`、`-EACCES` 等）。用户态桌面守护捕获的
应用崩溃/启动失败进入 `FX-USER-6050..6056`，显示为 `System FX-USER-xxxx`；内核无法继续
执行时生成 `FX-*` 停点并把屏幕/串口显示为 `kernel FX-*`。

### 编号纪律

1. 新增停点先在目录登记，再写代码。
2. 已发布编号永不复用、不重新解释。
3. 一个代码对应一个稳定触发条件；文案可以改，代码不能改。
4. 未分类停点先落到 `FX-PANIC-9999`，定位后补专用代码。

## 二维码报告格式

v1 是 UTF-8 纯文本，`key=value`，换行分隔，不依赖 Freax 应用即可被普通扫码器
读取。目标是“详细到能定位”，不是把整个 dmesg 塞进去。

```text
FREAX-STOP/1
id=20261206T164512-FX-CPU-2018
code=FX-CPU-2018
kind=STOP
time=2026-12-06T16:45:12+08:00
build=0.3.24
abi=1.14
arch=x86_64
cpus=4
task=desktop
pid=118
cpu=2
uptime_ms=257000
reason=unhandled exception 13: general protection fault
rip=ffffffff8021a4c9
rsp=ffffc90000a17d40
cr2=0000000000000000
trace=exception_dispatch;panic_regs;halt_forever
qr=1/1
log=/home/root/.local/share/freax/crash/20261206T164512-FX-CPU-2018.log
```

### 容量与截断

- 单一二维码，UTF-8，最大 2400 字节；ECC M；版本按内容自动选择。
- 优先级：`code/id/time/build/reason/rip/task` 永远保留；其次是寄存器和 8 帧
  调用栈；最后是最近日志尾部。
- 超出 2400 字节时截断 `trace_tail`，写 `truncated=1`，绝不静默丢弃代码字段。
- 屏幕二维码低于 360 px、或模块尺寸小于 3 px 时，不画二维码，改为串口报告。
- 多帧二维码只作为后续扩展，不纳入 v1；普通扫码器一次只读一帧，体验不可靠。

### 日志落盘

- 完整报告路径：`/home/root/.local/share/freax/crash/<id>.log`
- 只有 `/home` 已挂载且 VFS 处于可安全写入状态时才落盘；崩溃路径不做新挂载。
- 文件名中的 `<id>` 与二维码 `id` 一致，便于用户把截图和文件对应起来。
- 落盘失败不阻塞停止流程：串口始终输出同一份报告，二维码仍在屏幕上。
- 保留策略：默认最近 20 份；由 `fxcrash` 工具查看、导出、清理；不自动上传。

### 隐私

二维码会包含任务名、路径、寄存器和调用栈，不包含文件内容、环境变量、密码或
密钥材料。报告页脚明确提示“截图可能包含路径信息”。

## 实现落点

新增 `include/freax/stop.h`：

```c
struct fx_stop_report {
    const char *code;
    const char *kind;
    const char *reason;
    const char *task;
    u64 rip, rsp, cr2;
    u64 pid, cpu, uptime_ms;
    u64 id_time;
    char trace[1024];
    char tail[1024];
};

void stop_report(struct fx_stop_report *report, struct pt_regs *regs);
void stop_halt(struct fx_stop_report *report) __noreturn;
```

实施顺序：

1. **报告与编号**：把 `panic()` / `panic_regs()` 改为先填充
   `fx_stop_report`，再调用 `stop_halt()`；已有调用点逐步带代码。
2. **串口优先**：先输出纯文本报告，保证任何显示设备坏了都有证据。
3. **落盘**：在 VFS 已就绪时写 `/home` 报告；失败只记录。
4. **文本 STOP**：framebuffer 未就绪时使用高对比文本页。
5. **图形 STOP**：复用 console 的 framebuffer 矩形/字形函数绘制主方案。
6. **QR**：自研定长 byte-mode 编码器，固定 ECC M，静态缓冲，不分配内存；
   单元测试用 `zbarimg` 解码同一 payload。
7. **多核冻结**：通过 NMI/IPI 让其他 CPU 停在安全点，最后一个 CPU 画屏并 halt。

禁止在 STOP 路径：睡眠、等待锁、创建线程、分配不可控内存、挂载文件系统、
调用用户态程序、自动重启。

## 验收

- `panic("...")` 在 1024×768、1920×1080、串口三种路径都能显示代码和报告。
- 二维码可被 `zbarimg` 和手机相机扫描；`code`、`id`、`rip`、`trace` 完整。
- 报告写盘后重启仍能在 `/home/root/.local/share/freax/crash/` 找到。
- 超过 2400 字节时出现 `truncated=1`，关键字段仍在。
- 无 framebuffer、无 `/home`、二维码生成失败时都有明确降级，不黑屏死机。
- 崩溃页不改变磁盘内容（除已挂载 `/home` 的报告文件）。

## 待定

- 主方案选深色还是纸墨版。
- 是否在 0.4 就实现多帧二维码；v1 不建议。
- 是否允许用户从 STOP 页触发安全重启（需要看门狗/ACPI 可靠性）。
