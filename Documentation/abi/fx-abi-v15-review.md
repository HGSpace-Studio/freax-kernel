# FX ABI v15 review

Date: 2026-12-11

Scope: `include/uapi/freax/*.h`, syscall dispatch, and the 0.3.30 desktop/FXUI work.

## Result

- ABI is 1.15. The v14 -> v15 diff adds `FX_audio_info`, `FX_audio_play`, and
  `FX_audio_volume`, plus `struct freax_audio_info`; no constant or structure was removed.
- The call table contains 239 calls and all 239 have x86_64 dispatch cases.
- Comparison against the frozen v13 call table found four additions and no renumbered
  or removed calls. A v14 call-table snapshot was not present, so v13 is the oldest
  available frozen call table used for this append-only check.
- `FX_shm_attach` and `FX_console_gen` have dispatch cases but no direct test/source
  reference in the matrix. This remains a coverage gap, not a PASS claim.
- FXUI and the embedded desktop FX11 host are user-space consumers of the existing
  socket/framebuffer ABI; this change does not introduce a Linux ABI or compatibility shim.

## Evidence

```sh
python3 tools/abi_snapshot.py --check Documentation/abi/fx-abi-v15.json
python3 tools/abi_calls.py --check Documentation/abi/fx-abi-calls-v13.json
python3 tools/abi_matrix.py --frozen Documentation/abi/fx-abi-calls-v15.json \
  --out Documentation/abi/fx-abi-v15-matrix.md
```

This review covers ABI consistency and dispatch only. It is not a stable-release,
hardware-compatibility, security, or long-duration soak approval.
