# 模块签名（L11）

`FX_init_module` 在解析、重定位和执行模块前，使用内核编译进的 P-384 公钥校验
ECDSA-P384/SHA-384。校验失败（含缺少封装）返回 `-EACCES`，并写入内核日志。
`root` 权限是另外一道门禁；签名不代表模块安全，也不实现密钥撤销或轮换。

## 文件格式

签名模块是原始 x86_64 `ET_REL` ELF，末尾追加固定 144 字节的 v2 封装。
v1（只签 ELF 的 `FXMODSG1`）不受支持：

| 偏移（相对尾部） | 长度 | 内容 |
| --- | ---: | --- |
| -144 | 8 | ASCII `FXMODSG2` |
| -136 | 4 | 格式版本 `2`，uint32 小端 |
| -132 | 4 | `FREAX_ABI_VERSION`，uint32 小端 |
| -128 | 32 | ASCII 模块名、NUL 结尾，剩余字节必须为零 |
| -96 | 48 | ECDSA 整数 `r`，大端、零填充至 48 字节 |
| -48 | 48 | ECDSA 整数 `s`，大端、零填充至 48 字节 |

**签名域是原始 ELF 全部字节 || 封装的前 48 字节**（含魔数、格式版本、
ABI 版本与定长模块名），以 SHA-384 求摘要后做 ECDSA-P384 签名；签名的
96 字节本身不进入摘要。内核用 `FX_init_module` 实参中的名称与签名中的
规范名称逐字节比对，并与编译时的 `FREAX_ABI_VERSION`、格式版本比对，
拒绝 NUL 后非零填充。字段校验与验签均先于 ELF 魔数/段表解析、重定位及
入口执行；成功后只向 ELF 解析器传入原始 ELF 长度。无签名、旧版封装、
版本不符、改名、内容/头篡改、错密钥均拒绝。`r`/`s` 为零或不小于群阶及
不在 P-384 曲线上的公钥亦拒绝。日志记录模块名及缺失/格式、ABI、名称、
非规范名称或 ECDSA 失败类别；尾部没有单独签名文件。

## 构建与密钥

`make` 首次运行会在 **被 git 忽略** 的 `build/module_signing_key.pem` 生成一个
权限为 `0600` 的开发密钥，并把对应公钥写入 `include/generated/module_pubkey.h`；
`tools/mkimage.py` 在编译演示模块后调用宿主 OpenSSL 的 SHA-384/ECDSA 签名器。
开发密钥仅用于本地启动测试，不应部署或分发。不要把私钥放进内核镜像、提交到
版本库或随模块发布。`make clean` 会删除默认开发密钥，因此旧签名模块不可复用。

若要使用自己的 P-384 PEM 私钥，可将其保存在源码树外，然后以相同的变量执行
所有构建：

```sh
make MODULE_KEY=/secure/location/module-key.pem -j4
python3 tools/sign_module.py sign --key /secure/location/module-key.pem --name hellomod \
    --input path/to/module.unsigned.ko --output path/to/module.ko
```

需要宿主 `openssl`，运行中的内核不依赖 OpenSSL。签名器从
`include/freax/version.h` 读取 ABI，`--abi` / `--format-version` 覆盖仅供
制作拒绝用例。Make 规则先生成或检查密钥，再**原子写入**对应公钥头文件；
开发密钥先以 `0600` 临时文件写满，再通过硬链接原子发布。签名验证器对象
依赖公钥头文件；镜像构建依赖内核 ELF。`MODULE_KEY` 改变且
公钥内容变化时内核会重编、镜像会重打包；新旧密钥签名模块不互通。

## 验证

运行 `bash tests/level_L11.sh`；`make test` 也包含此门禁。宿主测试将同一份
内核 C 验证器编译为动态库，交叉检查 NIST CAVP FIPS 186-4 `SigVer.rsp`
中 P-384/SHA-384 的独立 PASS/FAIL 向量，另用宿主 OpenSSL 为 16 种长度的
随机消息生成签名并测有效签名/错公钥/改签名/改消息各 16 组，共 64 组断言。
随机交叉验证**不等于 CAVP 认证**。QEMU 测试验证真实 `FX_init_module` 的
改名、错 ABI、错格式、错公钥、unsigned、篡改等拒绝；对有合法签名的
畸形 ELF 测试原 L9 段表溢出、重定位越界；核对只有正常加载调用到模块入口。
向量来源：NIST CAVP `186-4ecdsatestvectors.zip`，见 `tests/module_signing.py`。

本 worktree 于 2026-11-05 的执行记录（保留失败，未改既有门禁阈值）：

| 命令 | 实际结果 |
| --- | --- |
| `make -j16`、`make check` | 构建成功；静态检查 0 错误、0 警告 |
| `python3 tests/module_signing.py` | NIST 1 正 1 负；OpenSSL 随机 16 种长度 × 4 种对照 = 64 次断言、0 失败；8 进程密钥/公钥头并发测试通过 |
| `bash tests/level_L11.sh` | 首次 L9 36/37（PID namespace 日志与相邻文本粘连）；重跑 37/37，L11 11 项负例、9 次正常模块入口通过 |
| `make test` | 两次均为 FAIL：L11、UEFI/BIOS 先通过；后续 uptime 计时第一次失败 5/5、第二次失败 1/5，未继续运行后续测试 |
| `python3 tests/time/check_uptime.py --trials 5 --mode mixed` | 单独复测 5/5 PASS；不代表整套 `make test` 已通过 |

完整 `make test` 目前**不能标为 PASS**。内核并行首次密钥初始化经过 8 进程
脚本测试及 Make 依赖审查；清除现有开发密钥再重建的演练被运行环境密钥保护
规则拦截，未声称这项测试已执行。

此实现是最小单公钥门禁，尚未做侧信道审计、密钥轮换、正式生产安全审计；
尚无可信启动链，不能声称 Secure Boot；不能以开发密钥演示结果替代这些工作。
