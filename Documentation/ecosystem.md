# Freax 原生生态

Freax 应用使用 FX ABI 1.13 与 `fxlibc`，不依赖 Linux 用户态，也不提供 Linux ABI
兼容层或 rootfs。第三方软件以源码移植到 FX ABI 后运行。

## 原生工具

| 命令 | 作用 | 主要接口 |
|---|---|---|
| `fastfetch` / `ffetch` | 系统总览与 ASCII 标识 | `FX_sysinfo`、`/proc` |
| `fxmon` | CPU/内存/任务/显示/固件监视 | `FX_sysinfo`、`/proc` |
| `fxlogo` | 打印 FX 标识与 ABI 版本 | `FX_sysinfo` |
| `fxbench` | CPU 整数循环与内存带宽基线 | `FX_map`、`FX_clock` |
| `fxhex` | 十六进制文件查看 | `FX_open/FX_read` |
| `fxgrep` | 文本搜索，支持 `-i`、`-n` | `FX_open/FX_read` |
| `fxtree` | 目录树浏览，深度限制 | `FX_readdir` |
| `fxedit` | 行编辑器，支持交互与 `--show/--append` | `FX_open/FX_read/FX_write` |
| `fxtar` | tar 创建/列表/解包 | `FX_open/FX_read/FX_write/FX_mkdir` |
| `env` / `printenv` | 环境变量 | `getenv`/`freax_env_*` |
| `xargs` / `diff` / `join` | 文本与命令组合 | `fork`/`exec`/`FX_read` |
| `sha256sum` / `cksum` | 哈希与校验 | `crypto/sha256.c`、CRC-32 |
| `strings` / `hexdump` | 二进制查看 | `FX_open/FX_read` |
| `ps` / `pgrep` / `kill` / `dmesg` | 进程与内核日志 | `/proc/tasks`、`/proc/kmsg`、`FX_signal` |
| `dd` / `wget` | 块复制与 HTTP 下载 | `FX_open`、`FX_http_get` |
| `cp -r` / `rm -r` / `mv` | 递归文件操作 | `opendir/readdir`、`FX_rename` |
| `fxsmp` | 4 核用户进程并发压力 | `FX_fork/FX_wait` |
| `sdkhello` | SDK 示例应用 | `fxlibc`、`FX_sysinfo` |

## SDK

`sdk/` 提供原生应用样例和 Makefile：

```sh
cd sdk
make
```

产物是静态 ELF，入口为 `user_main`。`tools/mkimage.py` 支持把外部 ELF 加入镜像：

```sh
python3 tools/mkimage.py --out freax.img --extra-bin bin/myapp=sdk/myapp.elf
```

`mkimage.py` 会自动编译 `sdk/examples/hello.c` 为 `/bin/sdkhello`，用于验证 SDK。

## 验收

`tests/native_apps.py` 在真实 QEMU guest 中运行 `fastfetch`、`fxlogo`、`fxmon`、
`fxbench`、`fxhex`、`fxgrep`、`fxtree`、`fxedit` 和 `sdkhello`，逐项检查输出。
`make test` 和 `make test-apps` 都会执行它，串口证据保存在
`artifacts/native-apps/serial.log`。

## 约定

- 新应用文件放 `usr/fx*.c`，命令名以 `fx` 开头。
- 只使用 `fxlibc` 和 FX 系统调用，不链接宿主 libc。
- 不写代码注释；错误路径写清文件名与错误码。
- 新增应用后加入 `tools/mkimage.py` 的构建列表，并在 `tests/native_apps.py` 增加断言。
