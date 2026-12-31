# M0 72 小时长稳运行手册

72 小时门禁不是把 1 小时脚本改个数字。它要求宿主在完整窗口内保持供电、
不休眠、不重启，QEMU 全程存活，且每个 CPU 的 tick 持续前进。

## 运行

```bash
cd /home/happygray110/Code/Freax
DURATION=259200 CORES=4 bash tests/soak/72h.sh
```

脚本会用 `tools/mkimage.py` 重新生成 `build/freax-soak72.img`，以
`-snapshot` 只读方式启动 QEMU，优先使用 KVM，否则记录为 TCG。证据目录为
`artifacts/soak-72h/<run-id>/`：

```text
meta.json       快照 ID、时长、核数、加速器、最终状态
progress.json   最近一次检查点的已运行秒数
qemu.log        QEMU 自身错误
serial.log      原始串口输出
summary.txt     check_soak.py 的逐项结论
exitcode        0=PASS，1=FAIL
sha256.txt      证据包哈希
```

## 通过判据

- QEMU 进程在窗口结束前未退出，`serial.log` 无 `Freax kernel panic`。
- `check_soak.py` 报告 `soak: PASS`，4 个 CPU 的 tick 向量均单调递增且
  相互偏差不超过 2%。
- 不得把 `soak: WARN` 记为 PASS；出现 WARN 先定位再重跑。
- 宿主休眠、断电或人为重启都会产生新的 run-id，旧运行保留，不覆盖。

## 72 小时之后的动作

1. 把 `artifacts/soak-72h/<run-id>/summary.txt` 与 `meta.json` 写入
   `tasks/SESSION-LOG.md` 和 `tasks/AUTONOMOUS-HANDOFF.md`。
2. 只有 72 小时 PASS 且本地 CI 全绿，才更新 `tasks/LAST-KNOWN-GOOD`。
3. 用 `tar` 归档证据包，并记录归档文件的 SHA256。

## 已知限制

72 小时运行期间不能修改源码树；`FREAX_SNAPSHOT_ID` 必须指向本次构建的
快照。若宿主无法保证 72 小时不断电，应先完成 1 小时和 8 小时阶梯，
不要把中断的运行写成通过。


## 跨会话运行（systemd user service）

普通 `bash tests/soak/72h.sh &` 会随启动它的会话终止。已验证的持久方式是
systemd user service：

```bash
systemctl --user is-system-running
systemd-run --user --collect --unit=freax-soak72-20261121 \
  --working-directory=/home/happygray110/Code/Freax \
  --setenv=DURATION=259200 --setenv=CORES=4 \
  --setenv=FREAX_SNAPSHOT_ID=002-m0-audit \
  /bin/bash -lc 'bash tests/soak/72h.sh'
systemctl --user is-active freax-soak72-20261121
```

第一次尝试 `20261120T131928Z-119495` 在 1080 秒后随会话终止而 FAIL；
证据保留，不覆盖。第二次运行 `20261121T074958Z-39351` 使用上述 service，
启动后状态 active。宿主重启会让 QEMU 退出，必须保留失败证据并重新启动
新 run-id，不能把中断的运行写成通过。
