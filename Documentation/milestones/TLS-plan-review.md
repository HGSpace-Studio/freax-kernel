# TLS / HTTPS repository plan review

日期：2026-11-24
状态：TLS 1.2 客户端与 HTTPS 仓库安装已实现并通过本地门禁；生产 CA bundle/DNS 主机名解析待补。

## 目标

1.1 让 fxpkg 从 HTTPS 仓库拉取签名包，不依赖 Linux 兼容层。

## 依赖

- 现有：ChaCha20/DRBG、RSA-2048/SHA-256、HTTP 客户端、fxpkg 签名校验。
- 缺：TLS record、握手、AEAD、X25519/ECDHE、证书链、主机名校验、熵。

## 分阶段

1. TLS 1.2 ECDHE-RSA-AES128-GCM-SHA256 最小客户端，仅用于仓库。
2. 证书链：内置 Freax 仓库根 CA；校验 SAN/有效期；禁止空校验。
3. fxpkg：`https://` 走 TLS，保留 `http://` 和本地 `packages/` 回退，仍必须验包签名。
4. 测试：本地 TLS 服务器、错误证书、过期证书、篡改记录、断线重连。
5. TLS 1.3 与 X25519 作为后续，不阻塞 1.1 最小闭环。

## 风险

- 自己实现握手容易出现侧信道/状态机错误；必须用固定向量和负面测试。
- 不引入 OpenSSL/mbedTLS 第三方代码，除非先做 license/SBOM 审查。
- 不把“HTTP + RSA 包签名”宣传成 TLS。

## 实现记录（2026-11-29）

- `usr/lib/tls_client.c`：TLS 1.2 ECDHE-RSA-AES128-GCM-SHA256，x25519、PRF、AES-GCM、Finished 校验。
- `usr/lib/der.c`：X.509 DER、RSA-2048 PKCS#1 SHA256、链、SAN(IP/DNS)、有效期。
- `tests/tls_https.py`：PASS 正向；wrong hostname/self-signed/expired 均拒绝。
- `tests/tls_repo.py`：`fxpkg2 --repo https://...` 拉 index 与签名包并安装 lib-libver，PASS。
- - 用户态 DNS：`usr/lib/dns_client.c` 读 `/etc/freax/resolv.conf`（server [port]）或 DHCP lease DNS，HTTPS 主机名/SNI 可用；测试 `tls_repo` 用 freax.test 解析后安装。
- CA bundle：`/etc/freax/ca.bundle` 支持多张 DER 信任根；当前含测试根、ISRG Root X1、GlobalSign Root CA R3。
- 生产验证：`tests/tls_remote.py` 通过 QEMU NAT DNS 解析并访问 `https://www.python.org/`，TLS 1.2 + 生产根 + SNI + 主机名校验 PASS。
- 当前限制：只带 3 张根，未覆盖全部公共 CA；CA bundle 轮换/更多根仍需扩展。

## 门禁

`TLS-QEMU-DONE`：guest 从本地 HTTPS 服务器下载并校验签名包；错误证书被拒绝；串口证据。
真机网络/证书轮换归 HW/运维。
