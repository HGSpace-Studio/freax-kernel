# Linux Source Packages -> Native FX ABI (2026-12-18, legacy optional path)

> 2026-12-19: Freax 已转向内核级 FINUX 兼容层（静态 Linux ELF 直接运行，见 `Documentation/linux-abi-compat.md`）。本源码包转换路径保留为旧式可选兼容路径。

Freax package manager can install a signed **source-only** package by
unpacking it, compiling inside Freax with the native TCC + `fxposix` layer,
and installing the resulting native FX ABI ELF. This is source recompilation
to the Freax ABI, **not** a Linux binary compatibility layer (no Linux ELF
loader, no Linux syscall translation, no `ld-linux` interpreter accepted;
`verify_package` still rejects Linux interpreters).

## Package shape

A normal signed `FXPKG2` package (`arch=x86_64-fx`, `abi=1`,
`fx-marker=FXABI/1`) carrying:

- `fxport.conf` (0644):
  ```text
  output=bin/linux-hello
  source=src/hello_linux.c
  cflags=-DFXPORT_TEST_TAG=42 -DEXTRA=1
  data=share/linuxsrc-hello/data.txt share/linuxsrc-hello/data.txt
  ```
  `output` must be a safe relative path under `bin/`.
  `cflags=` is optional; its value is split on whitespace (spaces/tabs) into
  extra compiler arguments passed to TCC, e.g. `-DFOO=1 -Wall`. No shell or
  quoting is applied. Up to 16 tokens are accepted, each 1-127 printable ASCII
  characters; exceeding a limit or using non-printable characters rejects the
  recipe. Multiple `cflags=` lines append their tokens.
- `data=<source_rel> <dest_rel>` (optional, one file per line): copies an
  extra file from the package payload into the install root alongside the
  compiled binary. Both paths must be safe relative paths (no leading `/`, no
  `.`/`..` segments, allowed characters `A-Za-z0-9._-+/`), separated by
  whitespace; `<dest_rel>` is created under `<root>/` with parent directories
  as needed (e.g. `share/<name>/...` or `etc/...`). Up to 16 `data=` lines are
  accepted, each path shorter than 100 characters. Malformed lines (not
  exactly two tokens), unsafe paths or exceeding the limit reject the recipe.
  Installed data files keep mode 0755 if the package source file was
  executable, otherwise 0644, and are recorded in the manifest.
- source files under the package (C/POSIX subset, compiled with the guest
  `/bin/tcc -I/usr/include -I<tmp> -Dmain=user_main <cflags...> -c ...`).

The package signature, payload SHA-256 and path-traversal checks are the same
as ordinary FX packages.

## Math library

Source packages can `#include <math.h>` and use the native fxposix C99 math
library. The header is installed as `/usr/include/math.h` from
`compat/fxposix/include/math.h` and provides the `double` functions
`sin/cos/tan/asin/acos/atan/atan2/sinh/cosh/tanh/asinh/acosh/atanh/exp/exp2/
expm1/log/log2/log10/log1p/pow/sqrt/cbrt/hypot/fabs/floor/ceil/trunc/round/
fmod/ldexp/scalbn/frexp/modf` (plus `copysign`), their single-precision `*f`
wrappers, `M_PI`/`M_E` and related constants, `HUGE_VAL`/`INFINITY`/`NAN`,
`float_t`/`double_t`, and the `isnan/isinf/isfinite/isnormal/signbit/fpclassify`
classification macros.

Double-precision transcendental and rounding implementations come from the
MIT-licensed musl 1.2.5 math subset copied under `third_party/musl_math/`.
The upstream license notice is retained in `third_party/musl_math/COPYRIGHT`
(plus per-file notices in the copied sources); see
`third_party/musl_math/README.md` and `UPSTREAM.json` for provenance.
`usr/lib/fxposix_math.c` contributes `sqrt`/`sqrtf` (x86_64 SSE2), `fabs`,
`copysign`, `exp2`, `ldexp`, `frexp`, `modf`, and the `*f` wrappers.
`tools/build_fxposix.py` compiles the core adapter, the math sources and
`usr/lib/fxthread.c` as separate freestanding objects (no host libm/libc
dependency, `-fno-builtin -ffp-contract=off`), then combines them with
`x86_64-elf-ld -r` into the single `/data/fxposix.o` object linked into
converted packages, so no extra link step is needed in the guest.

## Pthreads

Source packages can `#include <pthread.h>` and use the native
`usr/lib/fxthread.c` threads implementation, which `tools/build_fxposix.py`
compiles with the same freestanding flags as the core adapter and folds into
`/data/fxposix.o` with `x86_64-elf-ld -r` (no libpthread or host libc).
`compat/fxposix/include/pthread.h` is installed as `/usr/include/
pthread.h`; it is self-contained (only includes `fxlibc.h`) and declares
types/constants whose layouts mirror `usr/lib/fxthread.h`, while mapping
`pthread_*` calls to the `fxthread_*` symbols via macros so TCC-compiled
source links directly against `/data/fxposix.o`.

Provided: `pthread_t`, `pthread_attr_t`, `pthread_mutex_t`/`attr`,
`pthread_cond_t`/`attr`, `pthread_rwlock_t`/`attr`, `pthread_spinlock_t`,
`pthread_barrier_t`/`attr`, `pthread_key_t`, `pthread_once_t`,
`PTHREAD_MUTEX_INITIALIZER`/`PTHREAD_COND_INITIALIZER`/
`PTHREAD_RWLOCK_INITIALIZER`/`PTHREAD_ONCE_INIT`,
`PTHREAD_CREATE_JOINABLE`/`DETACHED`,
`PTHREAD_MUTEX_NORMAL`/`RECURSIVE`/`ERRORCHECK`,
`pthread_create/join/detach/self/equal/exit` (plus `pthread_yield`),
`pthread_attr_*`, `pthread_mutex_*`, `pthread_cond_*`,
`pthread_rwlock_*`, `pthread_spin_*`, `pthread_barrier_*`, `pthread_once`,
`pthread_key_*`/`pthread_setspecific`/`pthread_getspecific`, plus
`pthread_setname_np`/`pthread_getname_np` as best-effort no-ops.
`sched_yield` is already provided by `fxposix.c` (and declared in
`<sched.h>`/`<pthread.h>`).

Semantics and limits:

- Threads use `FX_clone` with `CLONE_VM|CLONE_THREAD|CLONE_FILES|
  CLONE_CHILD_CLEARTID|CLONE_CHILD_SETTID` and `FX_futex` wait/wake; there is
  no `%fs`-based TLS, so `__thread`/`_Thread_local` storage is not supported.
- `pthread_join` must be called by the thread that created the target (the
  kernel wait channel is the parent/child relation); joining from another
  thread is not supported. Detached threads are reaped by their creator on
  later `pthread_create` calls.
- No cancellation, `pthread_atfork`, `pthread_mutex_timedlock`, priority/
  robust mutexes, CPU affinity/attributes or per-thread names; per-thread
  names are no-ops.
- Up to 16 thread-specific key slots (`PTHREAD_KEYS_MAX`), default stack
  64 KiB (`PTHREAD_STACK_MIN` 16 KiB), no guard pages.
- As POSIX requires, pthread functions return an error number directly (the
  `fxthread_*` functions return 0 or positive error values such as `EINVAL`,
  `EBUSY`, `EAGAIN`, `EPERM`, `ETIMEDOUT`, not `-1` + `errno`).
- `pthread_cond_timedwait` uses the guest `FX_clock` as its reference clock;
  `pthread_condattr_setclock`/`pthread_condattr_getclock` are not provided.

## Commands

```text
fxpkg2 --root /home/root/.local --repo http://10.0.2.2:18091 \
       install-linux linuxsrc-hello
fxpkg2 --root /tmp/fxport-root convert-linux \
       http://10.0.2.2:18091/linuxsrc-hello-1.0.0.fxpkg
```

`install-linux` fetches the signed package from the configured repository and
checks repository sequence/signature and package signature before converting.
`convert-linux` accepts a local path, `http://` or `https://` package file.
Standard `install-file` and repository `install` also auto-detect a signed
package containing `fxport.conf` and run the same conversion path, so the GUI
installer's verify + install-file flow converts source packages too.

Conversion steps inside the guest:

1. Verify package signature/hashes and extract payload to `/tmp/fxport-<pid>`.
2. Parse `fxport.conf` and compile each source with `/bin/tcc` against
   `/usr/include` (Freax fxposix headers).
3. Link `/data/tcc-start.o` + objects + `/data/fxlibc.o` + `/data/fxposix.o`
   into a native FX ABI ELF.
4. Install to `<root>/<output>` (mode 0755), install each `data=` file to
   `<root>/<dest_rel>` (creating parents; mode 0755 if the source was
   executable, else 0644), and write a package manifest
   (`name/version/arch/abi`, one `file=... mode size sha256` line per
   installed file including data files, `fx-marker`) under
   `<root>/pkg/<name>/manifest`; `verify-installed` works on the result and
   reports the total installed file count.
5. Print `fxpkg2: install-linux <name> <version> output=... sources=N tx=ok`.

## Verification

`tests/linux_convert.py` PASS:

- Builds a signed `linuxsrc-hello` 1.0.0 source package containing
  generated `src/hello_linux.c`, `share/linuxsrc-hello/data.txt` (marker
  `linux-src-data-ok`) and `fxport.conf` with
  `cflags=-DFXPORT_TEST_TAG=42` and
  `data=share/linuxsrc-hello/data.txt share/linuxsrc-hello/data.txt`.
- Serves it over HTTP to QEMU.
- `install-linux` in guest produces `output=bin/linux-hello sources=1 tx=ok`.
- Running the converted binary (macro applied): `linux-src: PASS name=alice
  argc=2 pid=... tag=42`.
- Installed data file `/tmp/fxport-root/share/linuxsrc-hello/data.txt`
  contains `linux-src-data-ok`.
- `verify-installed linuxsrc-hello` reports `files=2 ok` (binary + data).
- Direct `convert-linux http://...` path installs and runs with `name=bob`.
- Standard `install-file http://...` auto-converts and runs with `name=carol`.
- Standard repository `install linuxsrc-hello` auto-converts and runs with
  `name=dave`.

`tests/linux_math.py` builds a signed `linux-math` 1.0.0 source package whose
`src/math_test.c` includes `<math.h>` and checks `sqrt`, `fabs`, `pow`, `sin`,
`cos`, `floor`, `ceil`, `exp2`, the `sqrtf/fabsf/sinf/cosf/powf` wrappers and
the `isnan/isinf/signbit/isfinite` macros, converts it with `convert-linux`,
runs `/tmp/fxmath-root/bin/linux-math`, and reports
`linux-math: PASS math=1 link=1`.

`tests/linux_pthread.py` builds a signed `linux-pthread` 1.0.0 source package
whose `src/pthread_test.c` includes `<pthread.h>`: two threads each increment
a shared counter 1000 times under a `pthread_mutex_t` initialized with
`PTHREAD_MUTEX_INITIALIZER`, an explicitly `pthread_mutex_init`'d mutex is
lock/unlock/destroy checked, and both threads are joined.  After
`convert-linux`, `/tmp/fxthread-root/bin/linux-pthread` must print
`linux-pthread: PASS counter=2000 mutex=1 threads=1`; the test reports
`linux-pthread: PASS mutex=1 threads=1`.

## Current limits

- Only C source using the supported Freax TCC C99/gnu11 subset and the
  `fxposix` POSIX API subset; no arbitrary `configure`/Makefile/autotools,
  C++, shared libraries, or dynamic linking yet.
- Extra data files are copied one-to-one via `data=` lines (max 16, files
  only, no directories/symlinks/globs, no destination outside the install
  root).
- No binary ABI translator: a Linux ELF cannot be installed directly. The
  supported path is source recompilation to FX ABI (and explicit `fxport.conf`).
- Compiled package manifest is recorded without a repository signature
  (like existing install-file manifests); the source package itself is signed.
- GUI installer works through the standard `install-file` auto-detect path; no
  dedicated source-package indicator in the UI yet.
- The math library covers the C99 double functions listed above and their
  `float` wrappers only; `long double` (`*l`) entry points, `fma`/`fenv`,
  complex (`<complex.h>`), and the remaining optional libm functions
  (`lgamma`, `tgamma`, `erf`, `j0`, `nextafter`, `nan`, ...) are not provided
  yet.  `exp2`, `frexp`, `modf` and the `*f` wrappers are first-party
  wrappers over the included musl double routines rather than musl's own
  float tables.
- Pthreads are the `fxthread` subset described above: no `__thread`/TLS,
  cross-thread join, cancellation, atfork, timed mutex lock, thread names,
  or priority/robust attributes.
