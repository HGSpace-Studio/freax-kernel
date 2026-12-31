# M8 package audit

日期：2026-11-22

## 事实

- `/repo-m8`：10 个签名包，M8-SPRINT 验证。
- `/repo-m8-full`：50 个签名包，扩展验证。
- `/repo-m8-200`：200 个签名包，guest repo-info/安装/升级/卸载 PASS。
- 200 包中绝大多数是生成的文本包，仅 base/app/greet 接近真实应用；
  没有 200 个独立应用/库，也没有逐包 source/license/guest 运行测试。
- 1.0 基线 `/repo-m8-real` 是 50 个真实包：32 app（含 7 个基础工具）、
  7 工具、10 动态库、1 内核模块；全部有 source/license/sha256/签名，
  逐包 guest 安装+固定命令见 `M8-package-smoke.md`。

## 结论

- 200 包不等于 M8-DONE；包审计未通过。
- 1.0 先定 50 个真实包目标，每包 source、manifest、license、signature、
  SBOM、guest 运行测试。
- 断电恢复、事务回滚、升级/回滚、recovery 尚未完成。


## 2026-11-22 50 个真实包

- 新增 `/repo-m8-real`：从 50 个已构建的 native FX ABI 可执行文件生成，
  不是文本夹具；每包有 `usr/<app>.c` 源码、Freax-self license、
  manifest、`manifest.json` 审计和 RSA 签名。
- guest 证据：`artifacts/m8-real/serial.log`；`repo-info` = packages=50，
  安装 real-hello 并运行 `/bin/hello`，安装 real-echo PASS。
- 仍缺逐包 guest 运行测试、断电恢复、事务 fsync、升级/回滚、recovery；
  M8-DONE 未生成。
