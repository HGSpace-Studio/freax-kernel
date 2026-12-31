# FX ABI v16 review

Date: 2026-12-17

Scope: `include/uapi/freax/*.h`, syscall dispatch, native POSIX runtime layer
(`usr/lib/fxposix.c`), and filesystem descriptor semantics.

## Result

- ABI is 1.16. v15 -> v16 adds `FX_geteuid` (0x350) and `FX_getegid` (0x351)
  for POSIX effective identity queries; no constant or structure was removed.
- The call table contains 241 calls and all 241 have x86_64 dispatch cases.
- `FX_open`/`FX_openat` now honor `O_RDWR` through a native `FS_O_RDWR` flag;
  `FX_fcntl(FX_F_GETFL)` reports 0/1/2 for read/write/readwrite, and closed or
  reused file descriptors clear stale `append`/`status` state. This fixes
  observable `open(..., O_RDWR)` and `O_APPEND` bugs without a Linux ABI layer.
- `fxlibc` `open()` now forwards `O_CREAT|O_EXCL|O_TRUNC|O_APPEND|O_NOFOLLOW`
  and access mode instead of dropping them; `vsnprintf()` numeric output is
  bounds-checked (needed for `asprintf`/`snprintf(NULL, 0, ...)`).
- The native POSIX adapter `usr/lib/fxposix.c` + `compat/fxposix/include`
  implements standard headers and working POSIX entry points on the FX ABI:
  stdio parsing/formatting helpers (`sscanf`, `sscanf` lengths, `asprintf`,
  `dprintf`, `getdelim`, `fseeko`), `getopt`/`getopt_long`, `realpath`,
  `mkstemp`/`mkdtemp`, `strtoll`/`strtoull`/`strtod`, file `*at()` APIs,
  `pread`/`pwrite`/`readv`/`writev`, `poll`/`ppoll`/`select`/`pselect`,
  signals (`sigaction`, sigsets), time/`strftime`, and IPv4 sockets
  (`socket`, `bind`, `connect`, `listen`, `accept`, `send`/`recv`,
  `getsockname`/`getpeername`, `setsockopt`, `inet_pton`/`inet_ntop`,
  numeric DNS via optional `dns_resolve_a`, `getaddrinfo`).
- A portable POSIX C demo (`usr/posix_demo.c`) is compiled inside the Freax
  guest by native TCC against `/usr/include` + `/data/fxlibc.o` +
  `/data/fxposix.o` and executed. `usr/tcc_start.S` now accepts both the
  kernel stack ABI and the `/lib/ld.so` register ABI so dynamic TCC programs
  receive correct `argc`/`argv`.
- `FX_shm_attach` and `FX_console_gen` still have dispatch cases but no direct
  test/source reference in the matrix; this remains a coverage gap, not a
  PASS claim.

## Evidence

```sh
python3 tools/abi_snapshot.py --check Documentation/abi/fx-abi-v16.json
python3 tools/abi_calls.py --check Documentation/abi/fx-abi-calls-v16.json
python3 tools/abi_calls.py --check Documentation/abi/fx-abi-calls-v13.json
python3 tools/abi_matrix.py --frozen Documentation/abi/fx-abi-calls-v16.json \
  --out Documentation/abi/fx-abi-v16-matrix.md
python3 tests/posixabi.py
python3 tests/fxposix.py
python3 tests/open_trunc.py
python3 tests/wget_http.py
```

This review covers ABI/API consistency, dispatch, and targeted guest tests; it
is not a stable-release, hardware-compatibility, or long-duration soak approval.
