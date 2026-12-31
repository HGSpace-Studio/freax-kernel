# CPython Freax port

- `crt_main.S`: `_start` -> main for cross configure/build tests.
- `include/pthread.h`: fxthread mapping.
- `../tools/freax-cc`: cross GCC wrapper with fxlibc/fxthread.
- `cpython-3.12.7-freax.patch`: configure platform branch.

Configure passes; compile stops at missing `wchar.h`.
