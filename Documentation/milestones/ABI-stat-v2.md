# FX ABI v2 stat 扩展

日期：2026-11-22

## 变更

`struct freax_stat` 从 24 字节扩展到 72 字节：

| Offset | Field |
|---:|---|
| 0 | size |
| 8 | type |
| 12 | mode |
| 16 | uid |
| 20 | gid |
| 24 | dev |
| 32 | ino |
| 40 | nlink |
| 44 | pad |
| 48 | atime |
| 56 | mtime |
| 64 | ctime |

- `dev`：ext2 实例 ID + 1；ramfs 为 0。
- `ino`：VFS inode；ramfs fallback 为 0。
- `nlink`：目录 2、文件 1。
- `atime/mtime/ctime`：`time_wall_unix()` 当前时间。
- fxlibc `struct stat` 同步增加 `st_dev/st_ino/st_nlink/st_atime/
  st_mtime/st_ctime`，保留 `st_isdir`。
- `O_NOFOLLOW` 定义为 `0x20000`。当前 VFS 没有符号链接对象/创建路径，
  因此该标志不会遇到可拒绝的最终符号链接；语义为接受并忽略，已在
  本报告明确记录。未来加入 symlink 时必须在 lookup 最终分量处返回
  `ELOOP`。
- `PRIxPTR/PRIdPTR/PRIuPTR`、`PRIx64/PRId64/PRIu64` 已加入 fxlibc 和
  交叉头。

## 证据

- `Documentation/abi/fx-abi-v2.json` 已重新生成并通过
  `tools/abi_snapshot.py --check`。
- L2–L9 全 PASS；`m3_apps.py` 26 应用 PASS。
- M8-SPRINT/M7-SPRINT/M6.1 复验 PASS。
- 全部用户程序已用新 ABI 重建。
