# 0.1.8 局域网连接（LAN）目标

更新：2026-11-29。归属版本：**0.1.8**。状态：NAT 烟测/负例/并发 PASS；有线桥接与真机 LAN 待验收。

## 1. 目标

0.1.8 必须有一条用户可见的局域网连接指令，把“能 ping QEMU NAT”提升为
“能接入真实 LAN 并正常显示地址”：

- 有线链路 up 后运行 DHCP，获得 LAN 内 IP、掩码、网关、DNS、租期。
- 指令明确打印链路、IP、掩码、网关、DNS、租期和耗时；失败必须报阶段与 errno。
- `netinfo` 同步显示 DHCP 得到的 DNS，不只看 IP。
- 用获得的 DNS 解析一个域名成功；用网关 ping 成功。
- 不伪造地址：无链路、无 DHCP、租约冲突一律失败，不回落写死 IP。

QEMU user NAT（10.0.2.15/10.0.2.3）只算烟测，**不算 LAN 门禁**。
LAN 门禁必须来自有线桥接或真机有线网卡。

## 2. 用户指令

主命令：`netup`；别名：`lan`。

```text
freax> netup
netup: link eth0 up
netup: dhcp ip=192.168.1.23 mask=255.255.255.0 gw=192.168.1.1 dns=192.168.1.1 lease=86400s elapsed=820ms
netup: ping gw 192.168.1.1 ok
netup: dns corypm.oss-cn-beijing.aliyuncs.com ok
```

```text
freax> netup
netup: link eth0 down
netup: fail stage=link err=-ENETDOWN
```

参数：

- `netup`：重新跑 DHCP，刷新地址与 DNS，然后 ping 网关。
- `netup --no-ping`：只取租约，不测网关。
- `netup --dns NAME`：租约成功后解析 NAME；默认解析
  `corypm.oss-cn-beijing.aliyuncs.com`。
- `lan` 与 `netup` 等价。

退出码：0 成功；1 链路失败；2 DHCP 失败；3 网关不可达；4 DNS 失败。

## 3. 内核接口（不升 ABI 1.2）

ABI 1.2 已冻结 202 调用，本目标**不新增系统调用号、不改结构体**，用 procfs：

- `/proc/net/lease` 只读：
  `ip mask gateway dns lease_secs`，无租约时为空。
- `/proc/net/dhcp` 只写：写入 `1` 触发一次 DHCP（最长 6s，串行化），
  成功返回写入长度，失败返回 `-errno`；并发写必须排队，不得重入。
- `FX_netinfo` 结构不变；`netinfo` 命令额外读 `/proc/net/lease` 显示 DNS。

如果实现必须新增 syscall 或改 `freax_netinfo`，停止并升 ABI minor，重跑
202 项与全套门禁，不能悄悄改。

### 3.1 DNS 解析

`netup --dns NAME` 使用用户态 DNS 客户端：优先读 `/etc/freax/resolv.conf`
（一行 `server [port]`），否则用 DHCP 租约里的 DNS。HTTPS 仓库同样用该解析器，
从而可以使用主机名 + SNI，而不只数字 IP。生产 CA bundle 仍是独立待办。

## 4. 接入真实 LAN

有线真机：插网线，`netup`。

宿主机有线桥接（QEMU 与宿主机同一 LAN）：

```bash
sudo ip link add br0 type bridge
sudo ip link set br0 up
sudo ip link set enp3s0 master br0
sudo dhclient br0
qemu-system-x86_64 -machine q35 -cpu host -accel kvm \
  -bios /usr/share/OVMF/x64/OVMF.4m.fd -m 4G -smp 4 \
  -cdrom build/freax.iso -boot d \
  -netdev bridge,id=n0,br=br0 -device e1000e,netdev=n0
```

宿主机只有 Wi-Fi 时不能桥接；此时 QEMU user NAT 只作烟测，LAN 门禁记录
`SKIP` 并绑定 issue 与期限，或改用有线/USB 网卡。

## 5. 验收

| 项 | 判据 | 证据 |
|---|---|---|
| 链路 | `netup` 显示 link up；拔线显示 down 且退出 1 | 串口日志、录像 |
| DHCP | 获得 LAN 网段 IP/掩码/网关/DNS/租期，非 10.0.2.x | `/proc/net/lease`、`netinfo` |
| 网关 | ping 网关成功 | `netup` 输出 |
| DNS | DHCP 的 DNS 非 0，解析域名成功 | `netup --dns` 输出 |
| 负例 | 无链路/无 DHCP 不写假 IP，退出码正确 | 测试日志 |
| 并发 | 两个 `netup` 串行，不破坏租约 | 测试日志 |
| HTTPS | 用该 LAN 访问 OSS/HTTPS 仓库 | OSS 安装日志 |

测试脚本：`tests/net_lan.py`（真机/桥接时跑），QEMU user NAT 用
`tests/net_nat.py` 单独标记 smoke。

## 6. 0.1.8 门禁

- `netup` 在真实 LAN 或宿主有线桥接下 PASS：IP、网关、DNS、租期齐全。
- `netinfo` 显示 DHCP DNS。
- `netup --dns <name>` 解析成功；HTTPS 仓库访问成功。
- 失败路径与并发测试 PASS，不写死 IP、不假成功。
- 真机启动率仍是 KPI，不替代本门禁。
