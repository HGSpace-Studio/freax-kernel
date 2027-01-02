# 构建与检查

GNU Make 是当前权威构建入口，负责 C、C++、汇编、UEFI/BIOS 引导器和系统镜像。`tools/fxgen.py` 生成的 Ninja 图还没纳入所有 C++ 源文件。根目录的 `xmake.lua` 只转调 Make，不维护另一套编译图。当前检出中没有 `bootloader/` 目录，因此完整镜像目标尚不能工作；重新克隆/更新到包含该目录的版本后再尝试完整构建。

## 宿主依赖

内核 ELF 构建需要 Python 3、GNU Make 和 `x86_64-elf` GCC/binutils 交叉工具链。默认工具链前缀为 `$HOME/.local/x86_64-elf/bin/x86_64-elf-`，可用 `CROSS=/path/to/x86_64-elf-` 覆盖。完整镜像还需要 NASM、`clang`、`lld-link`、`mkfs.fat`、`mcopy` 等构建工具；QEMU/OVMF 只在启动集成测试时需要。

## 配置与构建

```sh
make defconfig
make -j"$(nproc)"                   # 构建内核、引导器和 freax.img
make -j"$(nproc)" build/freax.elf   # 只构建内核 ELF
make check                     # 运行静态规则检查，不启动内核
```

若安装了 xmake，可使用对应封装。默认任务会把主机构建核心数作为 Make 的并行度；任务不支持读取 xmake 的 `-j` 设置。

```sh
xmake defconfig
xmake -j"$(nproc)"
xmake check
```

`make clean` 或 `xmake clean` 会删除构建目录、镜像和生成配置。默认密钥也在 build 目录中，清理后会重新生成。

## 测试边界

运行测试前先确认仓库里有对应脚本和依赖。Makefile 的 `test` 目标会运行 QEMU 集成测试脚本；它可能启动客体内核。不要在不希望启动内核的环境里运行 `make test` 或 `xmake test`。

如果仓库提供 `unittest` 测试模块，可单独运行纯 Python 测试：

```sh
python3 -m unittest discover -s tests -p 'test_*.py'
```

如果仓库没有 `tests/` 目录或发现零项测试，不能把该命令报告为测试通过。CI 应将脚本缺失标为失败或跳过，并说明原因。

## Git 工作流

- GitFlow 将 `main` 留作发布分支，`develop` 作为集成分支；`feature/<topic>`、`fix/<topic>` 和 `docs/<topic>` 从 `develop` 分出并回到 `develop`。
- 发布准备使用 `release/<version>`，紧急生产修复使用从 `main` 分出的 `hotfix/<topic>`；按维护者的发布流程将 hotfix 同步回 `develop`。
- 当前远端只有 `main`。在维护者建立 `develop` 前，贡献分支从更新后的 `main` 出发，并向 `main` 开 PR；不要自行假设 `develop` 已存在。
- 提交采用 Conventional Commits，例如 `fix(net): bound overlapped TCP receive data`、`docs: clarify the supported build workflow`。
- 每个提交聚焦一类改动。提交前检查 `git diff --check`、`git status` 和暂存区内容；不要把生成的镜像、私钥或日志加入版本控制。

## ABI 与架构资料

ABI 编号是追加式接口约定。ABI 文档和 JSON 快照应成对更新，并由维护者确认兼容性。架构概览、历史阶段记录与当前实现可能不同步；遇到冲突时以当前代码、ABI 快照及可复现的检查结果为准，不将历史记录当作执行指令。

UDP 接收每个已绑定端口最多排队 4 个数据报，每个数据报最多保留 2048 字节。队列满时会丢弃新到的数据报；应用需要自行处理丢包和重试。
