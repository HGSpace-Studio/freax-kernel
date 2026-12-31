# M2 验收报告

状态：PASS。`tests/level_M2.sh` exit 0，并由脚本生成 `tasks/M2-DONE`。

## 门禁

- build：PASS
- `ninja check`：0 error / 0 warning
- L2-L9：15/15、15/15、18/18、12/12、5/5、10/10、12/12、37/37
- native-apps：PASS
- 4 核 smp-user：PASS
- m2_mmap：PASS（mmaptest）
- m2_ipc：PASS（unix socket/eventfd/timerfd/signalfd/shm/sem/pipe）
- m2_apps：PASS
- m2_stress：60 秒 4 核 PASS
- 100 次启动：`artifacts/m0-boots/20261121T121144Z-164550/`，100/100 PASS

## 证据

- `artifacts/m2-mmap/20261121T113449Z-149610/`
- `artifacts/m2-ipc/20261121T120411Z-163561/`
- `artifacts/M2/runs/20261121T120605Z-163793/`
- `artifacts/m0-smoke/`（60 秒 smoke）
- `tasks/M2-DONE`：snapshot 015-m2-done

## 限制

- 72 小时 soak 不阻塞，报告 long-soak pending。
- P1：SCM_RIGHTS、POSIX mq、memfd_create、MADV_FREE、swap、NUMA、
  userfaultfd、ext4 读写与日志。
