# Freax 内核级 FINUX 兼容层

版本保持 `0.3.31`。该层在 Freax 内部以每个任务的 `TF_LINUX_ABI` 标志运行，**不替换原生 FX ABI**：
原生 Freax ELF 继续使用 FX 系统调用表，Linux ELF 由同一内核加载并通过 `linux_abi_dispatch()` 翻译 Linux x86-64 系统调用。没有使用解释器或源码重编译来伪装 Linux 兼容性。

## 已实现（2026-12-19 验收）

### ELF 加载与 glibc 启动

- Linux 镜像识别：`OSABI = GNU/Linux (3)`、`PT_GNU_STACK`、`PT_GNU_RELRO`、`PT_GNU_PROPERTY`，以及 `PT_INTERP` 为 `ld-linux*`/`ld-musl*` 的动态程序。
- 静态/动态 Linux x86-64 ELF 均可由内核直接执行；`PT_INTERP` 解释器支持 `ET_DYN` 的 `/lib64/ld-linux-x86-64.so.2`，映射在独立解释器基址 `0x08000000`。
- 进程初始栈 16 字节对齐，按 FINUX ABI 布局：`argc, argv[], NULL, envp[], NULL, auxv[]`。
- auxv 提供：`AT_PHDR/AT_PHENT/AT_PHNUM/AT_PAGESZ/AT_BASE/AT_FLAGS/AT_ENTRY/AT_UID/AT_EUID/AT_GID/AT_EGID/AT_PLATFORM ("x86_64")/AT_HWCAP/AT_CLKTCK/AT_SECURE/AT_RANDOM/AT_HWCAP2/AT_EXECFN`，并保留原生 Freax ld.so 使用的 `AT_FREAX_BASE`。
- 镜像内打包 `/lib64/ld-linux-x86-64.so.2`、`/usr/lib/libc.so.6`；`/bin/linux-dyn` 为动态 PIE glibc 测试程序。
- 为使现代 glibc 正常启动补齐的内核能力：
  - XSAVE/AVX 状态：BSP/AP 均设置 `CR4.OSXSAVE` 与 `XCR0 = x87|SSE|YMM (7)`，任务 FPU 状态扩展到 832 字节并使用 `xsave64/xrstor64`（修复 glibc 选择 AVX 代码时的 `#UD`）。
  - 文件 `mmap` 支持 `MAP_FIXED` 地址替换；`munmap`/`mprotect` 支持拆分部分 VMA；`MAP_FIXED` 匿名映射替换既有区间。
  - ramfs 大文件预留不再因 2 MiB→4 MiB 的 2 的幂倍增越过单次连续分配边界而失败（修复 2.4 MiB glibc 被截断到 2 MiB）。
  - Linux `stat/fstat/newfstatat` 返回完整 `S_IFREG/S_IFDIR/S_IFLNK` 类型位，并为 ramfs 文件提供基于路径哈希的非零 `st_dev/st_ino`（修复动态加载器把 libc 误判为已加载的主程序、导致 `__libc_start_main@GLIBC_2.34` 未定义）。

### Linux 系统调用翻译

- 基础：`read/write/open/close/stat/fstat/lstat/lseek/mmap/mprotect/munmap/brk/access/readv/writev`、`getpid/getppid/gettid/getuid/gid/euid/egid`、`uname/getcwd/chdir/mkdir/rmdir/unlink/rename/readlink`、`gettimeofday/clock_gettime/clock_getres/clock_nanosleep/nanosleep`、`futex/set_tid_address/set_robust_list/prlimit64/getrandom`、`fork/clone/execve/wait4/exit/exit_group` 等。
- 信号：`rt_sigaction`（Linux `{handler,flags,restorer,mask}` 与 Freax 布局双向转换）、`rt_sigprocmask`（8 字节 sigset）、`rt_sigreturn`、`sigaltstack`、`kill/tkill/tgkill/pause/sigsuspend`。简单处理器返回与阻塞/解除阻塞已在 `/bin/linux-abi-probe` 验证。
- TTY/ioctl：`TCGETS/TCSETS/TCSETSW/TCSETSF/TCGETS2/TCSETS2/TCSETSW2/TCSETSF2`、`TIOCGWINSZ/TIOCSWINSZ`、`TIOCSCTTY/TIOCGPGRP/TIOCSPGRP`、`TCSBRK/FIONREAD/FIONBIO` 等，`termios2` 为 44 字节布局。
- 套接字：`socket/connect/accept/accept4/bind/listen/sendto/recvfrom/sendmsg/recvmsg/shutdown/getsockname/getpeername/setsockopt/getsockopt/socketpair`。Linux `sockaddr_in` 网络字节序与 Freax 主机字节序互转；支持 AF_INET TCP/UDP 及基础 AF_UNIX 路径；`read/write/readv/writev/fcntl` 可作用于套接字句柄。
- 轮询/杂项：`poll/ppoll/select/pselect6`、`pipe/pipe2`、`eventfd/eventfd2`、`timerfd_create`、`getrlimit/setrlimit`、`getdents64`、`mkdirat/unlinkat/renameat/readlinkat/faccessat/faccessat2/utimensat`、`prctl`、`sched_getaffinity/sched_setaffinity`、`getcpu`、`times`、`sysinfo`、`setpgid/getpgid/setsid/getsid/getpgrp`、`setresuid/setresgid/setreuid/setregid/setuid/setgid/getresuid/getresgid/getgroups/setgroups` 等。

### 明确的限制（未虚报）

- 不是完整 Linux 6.4 ABI；已实现 `epoll_create/epoll_create1/epoll_ctl/epoll_wait/epoll_pwait/epoll_pwait2`、`timerfd_settime/gettime`、`mremap`、`fallocate`、`memfd_create`、`sched_*` 调度查询、`exit_group` 线程组终止等；`rseq`/`clone3` 仍返回 `-ENOSYS`，未知调用记录 `linux-abi: unsupported syscall nr=...` 并返回 `-ENOSYS`。
- 文件描述符语义继续补齐：Linux `fstat` 可识别 pipe/eventfd/timerfd/signalfd/epoll/AF_UNIX socket 与 tty；`pipe2(O_CLOEXEC)`、`fcntl(F_GETFD/F_SETFD)` CLOEXEC 在 `execve` 生效；任务退出时立即释放 fd 表（线程共享时按引用计数），避免子进程退出后管道写端悬空导致 `read()` 永久阻塞。
- 进程创建语义：修复线程退出回收时误清理共享 mm 的问题（现在统一走 `mm_put` 引用计数）；补充 `CLONE_VFORK` 父子同步（子 exec/exit 前父阻塞）和 `vfork` 共享栈，Java `jspawnhelper`/`posix_spawn` 路线可走通。
- 文件/系统信息：`/proc/self/mountinfo`、`/proc/mounts`、`/proc/stat`、`/sys/devices/system/cpu/{online,possible,present}` 已提供，Linux stat `st_dev` 与 mountinfo 一致；基础 `/etc/hosts` 与 `/etc/resolv.conf` 默认写入 rootfs。
- 注意：上述是兼容层当前真实覆盖，不等于完整 Linux；IPv6、控制消息/SCM_RIGHTS、完整信号 `sa_mask`/ucontext、完整 DNS/在线认证仍需继续。
- 信号不保存每信号 `sa_mask`，`SA_SIGINFO` 三参数/ucontext 布局未完整兼容；高级 glibc/多线程信号栈场景需继续推进。
- 套接字只支持 AF_INET（IPv4）与基础 AF_UNIX；IPv6、`sendmsg` 控制消息/scm_rights、非零标志受限。
- 动态链接验证为 glibc 启动、TLS/`arch_prctl`、`malloc`/`printf`/`clock_gettime` 等基础路径；尚未导入完整 Linux rootfs、官方 Minecraft Java/LWJGL、或者所有第三方 `.so`。
- `tests/linux_abi.py` 使用宿主 glibc 装载器/库作为兼容性验证输入，相关许可声明继续保留；未做任何删除/隐藏许可的操作。

## 验收命令

```bash
python3 tests/linux_abi.py     # linux=1 probe=1 dyn=1 native=1
python3 tests/mc188.py         # Minecraft 1.8.8 协议 47 原生客户端 mock 服验收
python3 tests/fxchess.py       # 新增 Freax Chess 原生 Fluent 应用验收
python3 tests/home_persist.py
python3 tests/desktop_menu.py
python3 tests/render_smooth.py
python3 tests/fxarchive.py
python3 tests/browser_links.py
python3 tests/photo_save.py
python3 tests/fxcalc_ui.py
python3 tests/desktop_files_ui.py
python3 tests/native_apps.py
python3 tests/tlb_shootdown.py
```

2026-12-19 以上全部 PASS 于镜像 `13056118`；随后为官方 Linux Minecraft 路线继续扩展后的检查点镜像 `freax.img` SHA256 `28128f2f4b289c49a19dff261509541bc0be2fb1a3c53fb995300c0f72f76a71`，`freax-tty.img` SHA256 `f1c2832c67b0ed450c0d01313a28c6bc361f624f3ffdd07c3ca362f0396a3383`，`tests/linux_abi.py` 与 `tests/native_apps.py` PASS，VBox 7.2 headless 1920x1200 启动截屏 `artifacts/vbox-20261219/desktop-28128f2f.png`，ACPI 关机成功，UART off。

## 官方 Minecraft Java 26.1（Linux 版）路线 — 历史 bring-up 检查点（已由下文取代）

原生 `/bin/mc188` 是 Freax FX ABI 程序，**不是** FINUX 兼容层上的 Minecraft。真正目标已改为本机 `.minecraftx/versions/26.1` 的官方 Java 版客户端 + Zulu OpenJDK 25 Linux 运行时。

已完成的前置bring-up（2026-12-19 检查点）：
- Linux ELF 加载器支持默认 envp（`LD_LIBRARY_PATH` 指向运行时/库盘）、`/proc/self/exe` 与 `/proc/self/cwd`/`/proc/self/fd/*` readlink、`/proc/self/maps`（供 glibc `pthread_getattr_np` 解析 `[stack]`）、`S_IFREG` 等 stat 转换。
- 文件 mmap 改为惰性页映射 + 内核态 uaccess 触发文件缺页，修复大库加载性能与路径字符串位于文件映射页时的内核缺页。
- 新增 Linux `pread64(17)`、`pwrite64(18)`、`fchdir(81)`、`flock(73)`、`statfs/fstatfs(137/138)`、`RLIMIT_STACK`/`prlimit64` 全部资源语义、Linux `clone` 标志到 Freax 标志翻译（`CLONE_VM/FILES/THREAD/SETTLS/PARENT_SETTID/CHILD_CLEARTID/CHILD_SETTID`）、`exit` 与 `exit_group` 分离。
- 用外部 ext2 库盘实际运行 Zulu OpenJDK 25 Linux `java`：已越过动态装载、`libjli`/`libjvm` 映射、`libjvm.so` 加载、`pthread_getattr_np`（现返回 0）。（历史阶段。后续已补齐 X11/GLFW/EGL/OpenAL 桥接与 JRE+assets 根文件系统，并进入欢迎界面；见下一节。）


## 2026-12-19 第二轮：官方 Minecraft Java 26.1 / GTK3 菜单 / SMP 稳定性

本轮在保持版本 `0.3.31`、开发者 `Freax Team` / `HGSpace Studio` 不变的前提下完成：

- **官方 Minecraft Java 26.1 在 Freax 桌面启动并进入欢迎/主菜单界面**：Zulu OpenJDK 25 + LWJGL 3.4.1 + 自研 GLFW/EGL/llvmpipe 桥接，日志出现 `Backend library: LWJGL version 3.4.1+2`、`Sound engine started`、纹理 atlas `Created: ...`，桌面窗口 `DESKTOP CLIENT READY 960x540 Minecraft 26.1`；截图 `artifacts/freax-mc/minecraft-26.1-welcome.png`。仍需注明：目前为离线开发账号环境，在线认证/完整存档进入世界尚未验收；Fabric/模组未测。
- **GTK3 应用真实交互**：自研 X11 core 服务器新增 override-redirect popup -> FX11 无边框最上层窗口，GTK3 菜单栏下拉菜单（File -> New/Open/Quit）作为原生无装饰弹出层显示、点击菜单项触发 `GTKMENU ITEM New`，菜单关闭后焦点回到应用；输入框键盘输入触发 key 事件；截图 `artifacts/freax-mc/gtk3-menu.png`。
- **内核稳定性修复（由 Minecraft/JVM 压力暴露）**：
  - 线程退出回收误清理共享 mm -> 统一 `mm_put` 引用计数；`execve` 替换 mm 使用 `mm_put(old)`。
  - `CLONE_VFORK` 支持父子同步，`vfork/posix_spawn` 不再与父进程并发破坏共享栈/mm。
  - fd 表在任务退出时立即释放引用，修复子进程退出后父进程 `read()` 等 EOF 永久阻塞；`CLOEXEC` 与 Linux `fstat` 管道类型修复 `jspawnhelper` 的 `Incorrect input pipe`。
  - SMP TLB shootdown 死锁：在自旋锁等待循环中轮询并响应 pending TLB shootdown，修复 CPU 持 IRQ 关自旋等待锁时无法回 ack 导致 10 秒 panic。
  - Linux `getcwd` 返回长度、`statfs/fstatfs`/`getrusage` 不再把内核栈指针误传 `copy_to_user`；`rlimit NOFILE` 单独跟踪 hard max（默认 256 供 JVM 长 classpath，用户可降低后读回正确 max）；native/Linux 两种 robust futex 链表布局按 `TF_LINUX_ABI` 区分，native `threadtest` 恢复通过。
- **回归验证**：`tests/tlb_shootdown.py` PASS（shootdowns=240 cpus=4 remote-ack=1）；`tests/linux_abi.py` PASS（linux=1 probe=1 dyn=1 native=1）；`tests/posixabi.py` PASS；`tests/clone_futex.py` PASS；`tests/desktop_files.py` PASS；Linux epoll 探针 `EPOLLPROBE DONE fails=0`（pipe/eventfd/timerfd/EPOLLET/EPOLLONESHOT/epoll_pwait/epoll_pwait2/40 pipes）。
- 当前构建镜像：`freax.img` SHA256 `4b578f0877d38f224ca734165f477a0ed83a52015b51cab9687ada4a2d120ee5`，`freax-tty.img` SHA256 `5a2107a6e9347accea35cb89c5f7f98049a5f9a1042c8e41d5b854bfd7bdbf40`（未提交，工作树保持 dirty）。
- 明确未完成/不虚报：Freax 日常主力机成熟度仍未到 6/10；真实 WiFi/MT7922 射频与 WPA、蓝牙配对/A2DP、实体机 HCL 0/3、GL4.4/完整 GPU 加速、完整 Linux 6.4 ABI/IPv6、在线 Minecraft 认证与世界生成、Wonder 完整 CSS/JS、OpenAL 真实音频输出（目前 Sound engine 启动但主要走 null/软件后端，未验证扬声器出声）仍需继续。

- **桌面图标重做（2026-12-19）**：左下角启动按钮改用 Freax 官方圆形 F 徽标（`freax-seal.svg`，无方块背景）；所有应用/桌面/任务栏/开始菜单/系统托盘图标重绘为透明无底板 Fluent 风格（`tools/gen_fluent_icons.py` + `tools/import_icons.py` -> `usr/lib/app_icons.h` 64px RGBA）；未知应用使用中性通用窗口图标而非 Freax 标志；PDF/图片/Office/音频/视频/归档文件按扩展名映射图标；Minecraft 与 Chess 使用独立图标；截图 `artifacts/freax-mc/desktop-fluent-icons.png`。


## 2026-12-19 追加大改：FINUX ABI 联网修复 / KDE 风格文件管理器与滑块 / Minecraft 网络与渲染优化

- **FINUX ABI 网络栈修复**：DHCP 成功写入 `/etc/resolv.conf`（真实 DNS+后备，`fs_write_small_text`）；打包 `libnss_dns.so.2`/`libnss_files.so.2`/`libresolv.so.2` 与 seed `nsswitch.conf`；`net/core/socket.c` UDP `connect()` 自动绑定即时端口、`sys_socket_ready` 返回 `FX_EPOLLOUT`；FINUX ABI `setsockopt/getsockopt` 接受 `IPPROTO_IP`（glibc `IP_RECVERR`）、`linux_poll_one` 报告 socket `POLLOUT`、新增 `linux_sendmsg_call`/`linux_recvmsg_call` 翻译 iovec/msg_name。实测 guest glibc `getaddrinfo("example.com")` 返回 `rc=0 addr=172.66.147.243`；Minecraft 26.1 请求 Mojang HTTPS 收到真实 401（`InvalidCredentialsException Status 401`，离线 token 预期），不再 `UnknownHostException`，证明 Java DNS/TCP/TLS 链已通。在线微软认证仍未实现；服务器联机进世界未实测。
- **Files 重做**：居中 960x820、KDE Places 188px 侧栏+选中胶囊/蓝条、圆角地址面包屑、KDE 蓝色双色文件夹、小号列表字体（名称48%/类型16%/大小14%/时间22%，无斑马纹）、底栏项目数；`tests/desktop_files_ui.py`/`icons_ui.py`/`desktop_windows10_ui.py`/`desktop_files.py`/`desktop_files_search.py` PASS。
- **KDE Breeze 滑块**：亮度/音量 4px 细轨、`#3daee9` 填充、白圆手柄带 hover/drag 蓝环、右侧百分比，可按住拖动。
- **Minecraft 启动/渲染优化**：GLFW `glReadPixels(GL_BGRA)` 直写 0x00RRGGBB+行交换（去逐像素循环），移除人为 8ms 帧休眠；重新编译含 `glfw_stubs.c` 的 `libglfw.so`（补回 `glfwJoystickPresent` 等导出）；FX11 全帧直读入 `xclient->px`；新增 `console_blit_user()` 免 2MB kmalloc 拷贝直写 XRGB 帧缓冲；`desktop: client fps=N` 遥测；MC `options.txt` fast 预设（renderDistance 8/simulation 6/无云影/无mipmap/无粒子/maxFps120）。QEMU/KVM 实测：4 vCPU 点击 Play→窗口约36s、首帧约40-60s，加载阶段 fps 5-11；8 vCPU+fast 采样 1-7（仍处资源/atlas 加载，75s 后才 Sound engine/atlas 完成）；**未达到稳定 60fps，也未在采样窗口到达稳定主菜单；启动明显慢于 Linux 原生**。根因是 llvmpipe 纯 CPU 软件渲染 + 无原生 GPU 驱动（VBox SVGA 同样无 3D），需 GPU 加速/驱动路线，不能用设置虚报。
- **VBox 同步验证**：VM 挂载 `Freax-0.3.31-38b76707.vdi` + `Freax-Minecraft-26.1-38b76707.vdi`，8 vCPU/4096MB；headless 启动 `net: dhcp 10.0.2.15 gw 10.0.2.2 dns 192.168.1.1`、`desktop: autonet start`、`NETJOIN ntp ok host=pool.ntp.org epoch=1797694070`、`desktop: netjoin done`；截图 `artifacts/vbox-20261219/desktop-38b76707.png`；ACPI 关机成功、UART off。
- **验证与哈希**：`tests/desktop_files_ui.py`、`icons_ui.py`、`desktop_windows10_ui.py`、`desktop_files.py`、`desktop_files_search.py`、`desktop_network_panel.py`、`desktop_wifi_flyout.py`、`linux_abi.py` PASS。`tests/desktop_resize.py` 坐标已按新布局更新，但当前 QEMU 11.1 QMP `input-send-event` 在按住按钮的 rel 事件上以 buttons=0 注入（kernel 实测 b=0），合成拖拽无法触发 resize；真实 PS/2/USB 鼠标路径不经过此 QMP 限制。当前镜像 `freax.img` SHA256 `38b767079a22bfb0484ddb9be6013ae3f17e492e3604b6523086d147c83761e5`，`freax-tty.img` SHA256 `3df694a51d4257d31a2b0c9356b45dfef81f60b5c221faf565291e46508fd4ab`（未提交）。
- **未完成/不虚报**：真实 WiFi（VBox 只有有线虚拟 NIC，无法扫描宿主机 DS HOME；MT7922 驱动仍无 BSS/STA/关联/WPA/CCMP/数据面，connect `-ENOTSUP`；XJ380 走 FINUX 兼容层而 Freax 无 Linux 内核驱动兼容层）；实体机 HCL 0/3 未验证；蓝牙仅 HCI 扫描；Minecraft 稳定 60fps/快速加载/进服未达成；触控板多指手势未做。

## 2026-12-19 深夜收尾：FINUX 命名 / VBox Minecraft 稳定运行修复

- **命名**：兼容层对外显示与文档统一为 **FINUX 兼容层 / FINUX ABI**；`/bin/mclaunch` 副标题改为 `Minecraft Java Edition 26.1 · FINUX ABI`；README/PROJECT-STATUS/本文档当前部分同步使用 FINUX 名称（历史里程碑审计文档保留原文，不追改历史）。内核 uname 对兼容进程仍必须返回 Linux 6.4 标识以保持二进制兼容，这是 ABI 协议字段，不是显示名称。
- **8 vCPU 稳定性关键修复（根因）**：新用户任务第一次被调度时，`kernel/user.c` 的 `user_trampoline()` 与 `user_fork_child_trampoline()` 只调用了 `sched_finish_switch()`，**漏掉 `in_schedule = 0`**（只有内核线程 trampoline 通过 `sched_trampoline_enter()` 清了它）。在 SMP 上 CPU 直接切到新用户进程后，该 CPU 的 `in_schedule` 残留 1，之后该进程调用 `sched_exit()` -> `schedule()` 命中 `if (in_schedule) return;` 直接返回，触发 `sched_exit: returned from schedule` 内核 panic（8 vCPU 下 Minecraft 启动/退出 Java 子进程时必现，且会导致后续 TLB shootdown 次生 panic）。修复：两个用户 trampoline 改调 `sched_trampoline_enter()`（清 in_schedule + 完成切换记账 + 开中断）；`sched_exit()` 改为带诊断的循环，若检测到陈旧 `in_schedule` 打印并清除后重新调度，保证退出任务绝不返回用户态/panic。
- **VBox Minecraft 稳定启动实测（成功）**：VM `Freax 0.3.31` 使用 `Freax-0.3.31-a97259b0.vdi` + `Freax-Minecraft-26.1-38b76707.vdi`，8 vCPU/4096MB，headless（UART1 临时记录后恢复 off）；通过 Alt+F2 运行 `/bin/mclaunch`（界面显示 FINUX ABI），Enter 启动 Minecraft 26.1；窗口出现 `DESKTOP CLIENT READY 960x540 Minecraft 26.1`、`DESKTOP CLIENT PRESENTED Minecraft 26.1 seq=0`，最终加载到 **Welcome to Minecraft! / Accessibility Settings 欢迎界面**（截图 `artifacts/vbox-20261219/mc-vbox-a972-welcome.png`），并持续运行约 20 分钟无 panic/无蓝屏（日志 `artifacts/vbox-20261219/vbox-uart-a972-minecraft.log`，最新 `desktop: client fps=3 Minecraft 26.1`）。**稳定不崩溃已达成；但帧率只有约 3fps（加载时更低），达不到不卡顿/60fps**，原因是 VBox SVGA 无 3D 驱动 + llvmpipe 纯 CPU 软件渲染，仍需 GPU 加速驱动路线。自动网络/NTP 正常（DHCP dns 192.168.1.1，NETJOIN ntp ok）。测试后 ACPI 关机成功、UART off、VM poweroff。
- **最终镜像**：`freax.img` SHA256 `a97259b02878d50ba8f317528b6d3e71c7ed2cb6417c66e4b07cc9e9d3a30e0f`，`freax-tty.img` SHA256 `6a04375d17930ab0bab5d3cef249c60a026ca2798332fca2a9bc3543a4104868`（未提交）。最终回归：`tests/linux_abi.py` PASS、`tests/desktop_files_ui.py` PASS、`tests/icons_ui.py` PASS、`tests/desktop_wifi_flyout.py` PASS（`tray=1 scan=2 open=1 password=1 dhcp=1 ntp=1`）。VBox 已挂载新主 VDI 并关机/UART off。

## 2026-12-20：FINUX 网络兼容修复与 Minecraft 26.1 真实服务器进世界

本轮在保持版本 `0.3.31`、开发者 `Freax Team` / `HGSpace Studio`、FINUX 命名不变的前提下，补齐官方 Minecraft Java 26.1 联机所需的 FINUX ABI 网络语义：

- **网络接口 ioctl**：`linux_ioctl_call()` 增加 `SIOCGIFCONF`、`SIOCGIFNAME`/`SIOCGIFFLAGS`/`SIOCGIFADDR`/`SIOCGIFNETMASK`/`SIOCGIFBRDADDR`/`SIOCGIFDSTADDR`/`SIOCGIFHWADDR`/`SIOCGIFMTU`/`SIOCGIFINDEX`/`SIOCGIFMETRIC`/`SIOCGIFTXQLEN`/`SIOCGIFMAP`；`SIOCGIFCONF` 支持 JDK `NetworkInterface.getAll()` 的两遍调用（`ifc_buf=NULL` 返回所需字节数，再填 `ifreq` 数组），提供 `lo`（127.0.0.1/掩码 255.0.0.0/ARPHRD_LOOPBACK）和真实 `eth0`。修复 Java/Netty `Failed to retrieve the list of available network interfaces: ioctl(SIOCGIFCONF) failed` 与 `No network interfaces configured`。
- **mmsg 补充**：实现 Linux `recvmmsg(299)` 与 `sendmmsg(307)`（逐条复用 `linux_recvmsg_call`/`linux_sendmsg_call`，支持 vlen 上限、超时、`MSG_WAITFORONE` 和 `msg_len` 回写），消除 JVM/Netty 的 `unsupported syscall nr=299/307`。
- **线程组 socket 语义**：`ksock_table` 的 owner 从 Linux TID（`pid`）改为进程组 `tgid`，JVM 各 Java/Netty 线程共享同一套 socket；`KSOCK_MAX` 16→64、`TCP_CONNS` 8→16；`sched_exit()` 仅在线程组最后一个任务退出时才 `sys_socket_release_pid(tgid)`，避免 Java 工作线程退出误关进程 socket 导致 Netty `close(..) failed with error(-9): Bad file descriptor`。
- **epoll EPOLLET 唤醒修复（关键根因）**：`lx_epoll_wait_common()` 的 ET latch 在“消费者已 drain、下一次 epoll_wait 前又被 eventfd 重新触发”时会漏报（事件循环错过 eventfd wakeup，Netty `Missed eventfd write`，握手/Hello 延迟 30+ 秒，Paper 30 秒读超时后断开，表现为 `Failed to connect: Timed out`）。现对 eventfd/timerfd/signalfd 等 IPC 对象与 socket 句柄按 level-triggered 方式报告，保留 pipe/file 的 ET 锁存语义。`artifacts/freax-mc/src/epollprobe.c` 重跑 `EPOLLPROBE DONE fails=0`。
- **实测**：QEMU/KVM 8 vCPU/4G、`-vga vmware`；本地 Paper 26.1.2（HGSpace 资料内 `paper-server.jar`，protocol 775，`online-mode=false`，`enforce-secure-profile=false`）监听 25575；官方 Minecraft 26.1 使用离线开发账号 `Player`，`--quickPlayMultiplayer 10.0.2.2:25575`。服务端日志出现 `UUID of player Player is ...`、`Player joined the game`、`Player[/127.0.0.1:...] logged in with entity id ... at ([minecraft:overworld]-2.5, -60.0, -5.5)`；客户端收到 `[System] [CHAT] Player joined the game`、`Loaded 2 advancements`，并在约 1-2 分钟后显示完整游戏世界（平坦世界、快捷栏、准星、玩家手臂/移动提示 UI），截图 `artifacts/mc-join/mc26.1-paper-world.png`（另有 joining 画面、181s 帧、客户端串口日志 `mc26.1-client-serial.log`、服务端日志 `paper-26.1.2-server.log`）。测试时临时在 MC 盘写入 quickplay 参数与跳过首次 onboarding 的 options；随后已恢复原 `java.args/options.txt` 并删除测试探针/Netty 测试类。
- **最终镜像与回归**：`freax.img` SHA256 `5f4280a8ec1559c75193dabf4211ae726b86553417fb5141837fa4b88376cd15`，`freax-tty.img` SHA256 `544473c9729315bb861daabc68aaee41aeb1f0de8c4ddc24c2a1d6736ca00fe7`；`tests/linux_abi.py` PASS（linux=1 probe=1 dyn=1 native=1）、epollprobe fails=0；VBox 7.2 headless 挂载 `Freax-0.3.31-5f4280a8.vdi` + `Freax-Minecraft-26.1-38b76707.vdi`（VMSVGA，8 vCPU/4096MB），GPU ready、DHCP 10.0.2.15、NTP 校时通过、ACPI 关机/UART off（`artifacts/mc-join/vbox-final-*`）。
- **仍未完成/不虚报**：这是离线开发账号 + 离线模式 Paper 的本地服务器进世界验收；微软在线认证、正版会话服务器、公网服务器、多人交互/战斗、真实 GPU 加速与 60fps 仍未完成（当前进世界后约 1-5fps，仍为 llvmpipe + VMSVGA 软件渲染）。实体机 HCL 仍 0/3。Minecraft 首次进世界在慢速软件渲染下需要约 1-2 分钟加载，不能宣称“与 Linux 原生一样快”。

## 2026-12-23（0.3.32）：真实 Linux Xlib / Xaw 桌面软件与 FINUX ABI

0.3.32（2026 年终版）在 FINUX ABI + 自研 FX11 桌面上直接运行真实发行版 Linux X11 客户端，不引入 Linux rootfs/chroot：

- **`/bin/linux-x11demo`**：源码 `linux/x11demo.c`（`linux/build_x11demo.sh` 用宿主 `cc -O2 ... -lX11` 编译）为真实 glibc 动态 PIE，动态依赖 `/lib64/ld-linux-x86-64.so.2`、libc、libX11、libxcb、libXau、libXdmcp。`XOpenDisplay(":0")` 连接 `x11d`，创建 420x260 窗口，绘制文本/Fluent 色块，响应 Expose/ConfigureNotify/ButtonPress/KeyPress/WM_DELETE_WINDOW；`tests/linux_x11.py` 验证像素（背景/青色条/红色块）、鼠标点击、双击标题栏最大化 1888x1064、还原 420x260、Alt+F4 正常退出，PASS（`glibc=1 libX11=1 draw=1 input=1 resize=1 close=1`）。
- **`/bin/xmessage`**：直接打包宿主标准 X11/Xaw/Xt 程序（27 KB）及其运行库 libXaw.so.7、libXt.so.6、libXmu.so.6、libXpm.so.4、libXext.so.6、libSM.so.6、libICE.so.6、libuuid.so.1；对应许可证 `third_party/x11-libs-licenses/` 全部打包到 `/usr/share/licenses/`。`tests/linux_xmessage.py` 启动真实 Athena Widgets 对话框（“Hello-from-FINUX-X11”、okay 按钮），截屏校验浅色对话框像素，Alt+F4 触发 Xt 正常退出且桌面不再把 Xt 的正常非零退出码当作崩溃重启，PASS（`libXaw=1 libXt=1 draw=1 close=1`）。
- **桌面关闭语义修复**：`usr/desktop.c` supervisor 记录每个受监督进程绑定的 X11 兼容窗口；用户通过标题栏/Alt+F4 关闭窗口发送 WM_DELETE 后，进程若以 Xt 风格非零状态退出则记为 `desktop: app closed path=... code=...`，不触发崩溃自动重启/蓝屏恢复。
- **X11 桥接**：`x11d` 动态根屏幕、FX11_CREATE_X11、FX11_FOCUS/RESIZE/RESIZE_ACK/SET_TITLE、客户端自缩放、实时标题/类名、滚轮 Button4/5、LeaveNotify、剪贴板 CLIPBOARD/PRIMARY 读取桥接与 WM_DELETE；`tests/desktop_x11.py` 同时 PASS。
- **已修复的测试发现 bug**：字长版 `memmove` 向后重叠路径按正序复制 4 个 word 会覆盖尚未读取的源字节；改为高位 word 优先复制后 `usr/fxmemtest.c` 对 0..193 字节、多偏移、正反重叠与自拷贝全部通过，QEMU TCG 2 vCPU 下 `memcpy=2366 MiB/s memset=4937 MiB/s memmove=3960 MiB/s`（`native_apps` PASS）。
- **限制不变**：未实现完整 Linux 6.4 驱动兼容层，微软在线 Minecraft 认证/公网服务器未完成，真实 MT7922 WiFi 射频与实体机 HCL 0/3 未完成；X11 桥接为 core 子集（无 XRender/XKB/GLX/合成器扩展）。Minecraft 26.1 可离线启动到欢迎界面并经本地离线 Paper 进世界（1-5fps），不虚报 60fps。


## 2026-12-26：FINUX ABI 稳定化与更多真实 Linux / 图形化程序

本轮针对“让更多真实 Linux 程序与图形化程序稳定运行”做了内核修复、真实宿主二进制扩充与门禁补齐（版本仍为 0.3.32，工作树保持 dirty）：

### 内核 FINUX ABI 修复（均由新探针实测暴露）

- **`clone` fork 路径修复**：Linux x86-64 的 `clone(56)` 在没有 `CLONE_VM`（fork-like，子栈为 0，glibc `fork()` 常见路径）时，原先被送进线程 clone 分支并按“需要 CLONE_VM/子栈”拒绝（`EFAULT`），导致真实 glibc 程序调用 `fork()` 失败。现在无 `CLONE_VM` 时走完整 `mm_fork` 路径；新增 `user_fork_current_ex()` 处理 `CLONE_PARENT_SETTID` / `CLONE_CHILD_SETTID` / `CLONE_CHILD_CLEARTID`，子进程在进入用户态前在自己的地址空间写入 tid。8 次连续 fork/wait 循环验证通过。
- **`wait4` 状态编码**：Linux `wait4(61)` 现在把 Freax 原始退出码转换为 Linux wait status `(code & 0xff) << 8`，`WIFEXITED/WEXITSTATUS` 在 glibc 中正确工作（子进程 `_exit(7)` 返回 status=7）。
- **每信号 `sa_mask`**：`struct task` 新增 `sig_mask[64]`，`rt_sigaction(13)` 读写 `sa_mask`，`linux_deliver_one()` 在进入处理器时把 `sa_mask` 与自身信号加入阻塞集，`rt_sigreturn` 从 `ucontext.uc_sigmask` 恢复；`SA_SIGINFO` 三参数处理器与嵌套 `raise(SIGUSR2)` 被 `sa_mask` 延迟到 `SIGUSR1` 处理器返回后再投递（顺序与阻塞断言通过），fork/clone 复制该字段。

### 新增真实 Linux（宿主编译）程序

- **`/bin/linx-probe`**（动态 glibc）：6 项子测试——pthread 4 线程互斥计数 10000 + TLS + condvar、`SA_SIGINFO`/`sa_mask`/`sigprocmask`、`pipe`+`fork`+`waitpid`+8 连 fork 循环、`epoll_create1`+`eventfd`+`timerfd`+`pipe`、`open/pwrite/pread/mmap(MAP_SHARED)/fstat/ftruncate/stat/rename/mkdir/opendir`、`AF_UNIX socketpair`+`regcomp/regexec`+`qsort`；输出 `LINXPROBE PASS subtests=6`，`tests/linux_programs.py` 每次启动连续运行两遍 PASS。
- **`/bin/linx-calc`**（Xlib 计算器，320x420）：鼠标/键盘输入、Fluent 配色绘制、Expose/ConfigureNotify/WM_DELETE；门禁点击 `7 + 5 =` 得到 `LINXCALC RESULT 12` 并干净关闭。
- **`/bin/linx-draw`**（Xlib 画板，520x400）：调色板、点击连线、C 清空、Q/Esc/关闭；门禁验证 `LINXDRAW LINE` 与 `LINXDRAW CLEAR`。
- **`/bin/linx-clock`**（Xlib 模拟时钟，360x360）：使用 `select(ConnectionNumber(dpy)+1, …, 120ms)` 驱动秒针/数字重绘；门禁等待 `LINXCLOCK TICK 3` 并正常关闭。
- **`/bin/xdpyinfo`**（宿主真实 X.Org 工具）+ `libX11-xcb/libXtst/libXi/libXrender/libXcomposite/libXinerama/libXxf86vm` 运行库与许可证：在 Freax 桌面上输出 `name of display: :0`、`version number: 11.0`、`vendor string: Freax`、`dimensions: 1920x1200 pixels`、`depth of root window: 24 planes`。
- 桌面 Alt+F2 运行列表新增 `Linx Calculator` / `Linx Paint` / `Linx Clock`（`usr/desktop.c`），与既有 `Linux X11 Demo` 并列。
- 源码与构建：`linux/linx_probe.c`、`linux/linx_calc.c`、`linux/linx_draw.c`、`linux/linx_clock.c`、`linux/build_linx_apps.sh`；产物位于 `assets/linuxabi/`。

### 验证（最终镜像）

- `tests/linux_programs.py` PASS（`linx-probe=2 hello=1 dyn=1 failures=0`）。
- `tests/linux_x11_suite.py` PASS：`linx_calc 7+5=12`、`linx_draw line+clear`、`linx_clock tick=3`、`xdpyinfo display=:0 1920x1200x24 vendor=Freax`。
- `tests/linux_abi.py` PASS（`linux=1 probe=1 dyn=1 native=1`）。
- `tests/linux_x11.py` PASS（`glibc=1 libX11=1 draw=1 input=1 resize=1 close=1`）。
- `tests/linux_xmessage.py` PASS（`libXaw=1 libXt=1 draw=1 close=1`）。
- `tests/native_apps.py` PASS。
- `tests/ui_gate.sh` 已加入 `linux_programs.py` 与 `linux_x11_suite.py`。

### 当前镜像与边界

- `freax.img` SHA-256 `6621e920e72ad0f502dddb6584f703e232bc15ed2817064d66cf05a39b4743fe`
- `freax-tty.img` SHA-256 `8a420d88b7c36f98e680c9126946db3a15dab5540f5ab0e61f8e655dc88b10a5`
- 边界：FINUX ABI 仍不是完整 Linux 6.4；X11 为 core 子集（无 XRender/XKB/GLX/合成器扩展），IPv6/SCM_RIGHTS/完整信号 ucontext/fpstate 细节、原生 GPU 与 WiFi 仍未完成；GTK3 运行时因体积（约 80MB 闭包）未并入 256MiB 单镜像，继续用 Xlib/Xaw/Xt 程序验证图形路径。


## 2026-12-26：Minecraft 26.1 清晰度 / 输入延迟 / 启动优化（仍未达可玩帧率）

- `artifacts/freax-mc/src/glfw_compat.c`：50% 内部渲染 + 桌面最近邻 2x 放大（锐利像素，替代双线性模糊）；`LP_NUM_THREADS=min(6, cpus-2)`；`GALLIUM_DRIVER=llvmpipe`；移除 alpha 掩码循环；增加 `[freax-glfw] render_scale=... lp_threads=...` 与 swap 耗时诊断。
- `usr/desktop.c`：聚焦客户端取消帧准入休眠（后台窗口 2fps）；快路径允许最多 64 个外部脏 tile；缩放客户端使用 `FXCOMP_FILTER_NEAREST`。
- Minecraft 运行盘：`-Xms512M -Xmx1200M`、去 `AlwaysPreTouch`、GC 2/1 线程、RD4/模拟5/粒子2/maxFps60、Sodium chunk threads 2 / render ahead 2 / 关高级 staging。
- 实测：swap 14-27ms（原 77-164ms）、present 0.7-1.4ms（原 19.7-46ms）、加载 FPS 7-14（原 3-6）、Play→进世界约 112s（原 150s+）；480s 长跑中世界生成 16%→94% 伴随 17–33s server 停顿，约 360s 出现第一人称画面，稳定后约 8–9fps（原 1–3fps），仍未达 30fps/正常游玩。根因 llvmpipe CPU 渲染 + 单线程渲染路径，无硬件 GPU；下一步需 SVGA3D/VirGL 或真实 GPU 驱动。证据 `artifacts/mc-opt/`。
- 最终镜像 `freax.img fec3a6b1...` / `freax-tty.img 07fa59a0...`；VBox `Freax-0.3.32-fec3a6b1.vdi` + `Freax-Minecraft-26.1-play-opt.vdi`，截屏 `artifacts/0.3.32-vbox/desktop-fec3a6b1.png`，poweroff/UART off。
