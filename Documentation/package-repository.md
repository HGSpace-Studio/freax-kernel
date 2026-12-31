# Freax 软件包仓库

更新：2026-12-15。本地 0.3.31 仓库 659 包（176 原生应用、173 库、308 数据/源码/头、2 内核模块）；远端 663 个对象、36,167,111 字节，sequence=21。仓库由 `tools/build_apps_repo.py` 生成，`tools/oss_sync.py`
发布到 OSS `freax/` 前缀；客户端只信任仓库签名，不依赖 Linux 包格式。

## 远端地址

```text
http://corypm.oss-cn-beijing.aliyuncs.com/freax/stable/x86_64-fx/abi-1
```

安装：

```text
fxpkg2 --repo <远端地址> repo-info
fxpkg2 --repo <远端地址> install bin-gzip
fxpkg2 --repo <远端地址> install lib-zlib
```

## 包类型

- `bin-*`：原生 Freax 应用，安装到 `/bin`；包含基础文本/文件工具、
  `base64`、`tee`、`tr`、`cut`、`sort`、`uniq`、`rev`、`nl`、`mktemp`、`which`、
  `netup`/`lan`、`tlsget`、`tcc`、`gzip`、`date`、`uname`、`uptime`、
  `free`、`yes`、`tac`、`df`、`du`、`tail`、`touch`、`ln`、`readlink`、
  `realpath`、`hostname`、`whoami`、`nproc`、`sync`、`truncate`、`cmp`、`paste`、
  `fold`、`split`、`comm`、`logname`、`tty`、`clear`、`find`、`sed`。
- 图形化应用包（FXUI/FX11、安装到 `/bin`）：`bin-fxcalc`、`bin-fxnotes`、
  `bin-fxpaint`、`bin-fxgallery`、`bin-fxclock`、`bin-fxcharmap`、
  `bin-fxplayer`、`bin-fxview`、`bin-fxglcube`、`bin-fxsettings`、
  `bin-fxstore_ui`、`bin-fxinstaller`、`bin-fxtheme`、`bin-fxoffice`、
  `bin-fxpdf`、`bin-fxvk`、`bin-fxcalendar`、`bin-fxtodo`、
  `bin-fxtaskmgr`、`bin-oaldemo`、`bin-glfwdemo`、`bin-fxdevmgr`、`bin-fxsysinfo`、
  `bin-fxeventvwr`、`bin-fxdiskmgr`、`bin-fxservices`、`bin-fxbluetooth`、
  `bin-fxwifi`、`bin-wifitest`、`bin-fxpeople`、`bin-fxcontrol`、`bin-fxresmon`、
  `bin-fxweather`、`bin-fxsecurity`、`bin-wonder`（Wonder 浏览器，TLS 1.2/Hubbub）。
  - `fxcalendar`：月历、上下月/今天快捷键、本地时区日期。
  - `fxtodo`：任务清单、完成/删除/清理，保存到
    `/home/root/.config/fxtodo.txt`。
  - `fxtaskmgr`：实时任务管理器，每 500 ms 读取 `/proc` 显示 CPU、内存、
    任务数和运行时间。
  - `fxdevmgr`：设备管理器（PCI、块设备、网络/音频、蓝牙摘要页）。
  - `fxsysinfo`：系统信息（摘要/硬件/组件/环境，可导出 `/home/root/sysinfo.txt`）。
  - `fxeventvwr`：事件查看器（`/proc/kmsg`、`/proc/audit`、内核信息）。
  - `fxdiskmgr`：磁盘管理（statfs 卷用量条与 `/proc/partitions`）。
  - `fxservices`：服务（内核模块、任务、中断信息）。
  - `fxbluetooth`：蓝牙扫描与适配器/设备列表（`/proc/bluetooth`）。
  - `fxwifi`：WiFi 选网、掩码密码输入、连接/断开/扫描（`/proc/net/wifi`；
    验证使用显式虚拟测试电台，默认不伪造物理适配器）。
  - `fxpeople`：本地联系人增删改查，持久化 `.config/people.txt`。
  - `fxcontrol`：控制面板，集中启动系统管理应用。
  - `fxresmon`：资源监视器，实时 `/proc` 内存/任务/网络速率曲线。
  - `fxweather`：天气应用，输入城市后通过 HTTP 获取 wttr.in 当前天气并缓存。
  - `fxsecurity`：安全中心，展示防火墙规则数量、添加/清除测试规则与审计日志。
- 仓库同时包含 `hdr-wifi`（`include/freax/wifi.h`）以及全部新应用源码包。
- `lib-*`：共享库或静态库，安装到 `/lib`。
- `tp-*`：第三方移植模块，含 FX ABI 对象与上游源码；Lua/zlib/minizip 共 56 个模块包。
- `tool-*`：汇编/链接/归档等工具。
- `hdr-*`：`/include/freax` 开发头。
- `src-*`、`libsrc-*`：对应源码包。
- `mod-*`：内核模块。

## 第三方程序

- `bin-tcc`：TinyCC 0.9.27，许可证 `third_party/tcc-0.9.27/COPYING`。
- `bin-gzip`：zlib 1.3.1 的 minigzip，许可证 `third_party/zlib-1.3.1/LICENSE`；
  作为 `/bin/gzip` 安装，支持 `-c` 压缩与 `-d -c` 解压。
- `lib-zlib` / `src-zlib`：zlib 静态库、头与源码子集。
- `lib-lua`：Lua 5.4.7 静态库与头；`tp-lua-*` 为各模块的 FX ABI 对象与源码。
- `tp-zlib-*` / `tp-minizip-*`：zlib/minizip 模块移植包。

## Linux 源码包转换（不提供 Linux 二进制兼容层）

签名 source-only FX 包可携带 C/POSIX 源码与 `fxport.conf`（`output=bin/...`、
`source=...`）。`fxpkg2 install-linux NAME` 从仓库获取并校验签名/sequence，
解压后用 guest 原生 `/bin/tcc` 与 `/data/fxlibc.o`、`/data/fxposix.o` 编译链接
为原生 FX ABI ELF，安装到目标 root 的 `bin/` 并写已安装 manifest；
`fxpkg2 convert-linux FILE|URL` 同样支持本地/HTTP(S) 包文件；普通
`install-file` 与仓库 `install NAME` 也会自动检测包内 `fxport.conf` 并走同一
转换安装路径。详见
`Documentation/linux-src-packages.md`；测试 `tests/linux_convert.py` PASS。
仍不是 Linux ELF 二进制兼容层，也不支持任意 autotools/C++/动态链接。

## 验证

- 本地仓库：`tests/apps_repo.py`（HTTP 仓库、安装 `bin-gzip`/`lib-zlib`、gzip 往返）。
- 新图形包：`tests/gui_packages.py`（从本地仓库安装 `bin-fxcalendar`、`bin-fxtodo`、
  `bin-fxtaskmgr`，在桌面上打开窗口、交互并验证任务持久化）。
- 远端仓库：`tests/oss_apps.py`（OSS 地址、repo-info、安装 `bin-gzip`、gzip 往返）；
  `bin-fxcalendar`/`bin-fxtaskmgr` 已通过远端 OSS 仓库实测安装；sequence=21 新增 Weather/Security 及 `fxcontrol` 扩展。
- 生成仓库后必须 `repo-info` 显示 `signature=ok`；失败不得写 PASS。
