# L13 最小策略边界

这是内建的、编译期固定顺序的拒绝型策略链，不是完整 LSM。每个策略只可返回
`0`（继续）或负 errno（立即拒绝并写入 audit ring），后续策略不能放行先前的拒绝。
DAC 与已有的 syscall allowlist 仍独立生效；内核任务与 UID 0 不受本策略限制。

已接入的用户态操作：

- `inode`：在现有 DAC 后检查 `fs_open(O_CREAT)`、`fs_create`、`fs_mkdir`、
  `fs_unlink`、`fs_chmod`、`fs_chown`；非 root 禁止修改 `/bin`、`/etc`、
  `/lib`、`/proc`、`/sys` 及其子路径，返回 `-EACCES`。路径分量的 `.`/`..`
  会折叠，边界按完整目录名匹配。目录的普通读取仍允许。
- `file`：同样保护这些路径的写入打开，且对已打开并通过 fork/dup 继承的文件
  描述符再次检查写入；避免 root 打开文件后降权再写。返回 `-EACCES`。普通
  只读描述符的写入和只写描述符的读取按 FD 模式返回 `-EBADF`。
- `task`：非 root 不得向不同 UID 的用户任务发信号，返回 `-EPERM`；原有内核
  任务和 PID 保护在其前执行。
- `socket`：非 root 的显式 `bind` 不能使用 1..1023 端口，返回 `-EACCES`；
  原有句柄、端口范围、已绑定检查优先执行。

`usr/policytest.c` 在 QEMU 中以 root 准备一个归测试用户所有且可写的 `/etc`
文件，并仅在测试镜像中放宽目录 DAC，再降权验证策略拒绝（包含路径别名、
继承描述符）及审计；也验证 `/tmp` 创建写入、只读打开与高端口 bind 继续可用。
`tests/security/policy.py` 纳入 `make test`。

未覆盖：内核直接调用 VFS/ramfs、描述符访问控制的通用重验证、task 的其他生命周期
操作、socket 的 connect/send/accept、挂载与设备操作、动态模块注册、并发策略更新、
安全标签与命名空间级策略。现有文件系统的路径解析、FD 生命周期及 DAC 竞态也
未因本子任务消失；因此不能把这套 hook 当作通用隔离或完整 LSM。
