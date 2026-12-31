# M4 范围（包管理与安装器）

M4 出口：`tests/level_M4.sh` exit 0，并由脚本生成 `tasks/M4-DONE`。

## P0

- fxpkg v2：包清单、版本、依赖、冲突、校验和、签名、安装/卸载/升级。
- 本地与远端仓库索引、稳定/测试双通道、回滚。
- 依赖求解：版本约束、冲突检测、事务式安装/卸载。
- 安装器：GPT/MBR、ext4 根、引导器、用户创建、网络配置。
- 镜像生成：可复现 ISO/IMG、SBOM、签名。
- 每项真实 QEMU guest 证据，不伪造宿主输出。

## 门禁

- tests/m4_pkg.py、m4_repo.py、m4_installer.py、m4_image.py
- tests/level_M4.sh 仅全过时生成 tasks/M4-DONE
- Documentation/milestones/M4-report.md

## 不属于 M4

TCC/GCC 自举（M5/M6）、内核新特性（M7）、桌面。
