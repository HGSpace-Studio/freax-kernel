# freax-kernel

Freax 内核源码仓库：自研 x86_64 宏内核（调度、SMP、内存管理、VFS、网络协议栈、驱动与 ABI 兼容层）。

完整系统（引导器、用户态、桌面环境、应用与发布内容）见：

https://github.com/HGSpace-Studio/Freax-operating-system

开发者：Freax Team / HGSpace Studio

## 构建内核

```sh
make defconfig
make build/freax.elf -j"$(nproc)"
```

依赖交叉编译器 `x86_64-elf-gcc`（默认路径 `~/.local/x86_64-elf/bin/`）与 Python 3。
