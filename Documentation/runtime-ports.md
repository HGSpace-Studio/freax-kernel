# Freax runtime / graphics / audio compatibility layers

Updated 2026-12-17 (Freax 0.3.31 development, no Linux ABI compatibility layer).

## Implemented in this tree

### Native POSIX runtime layer (`fxposix`)
- Headers: `compat/fxposix/include/` (shipped to guest `/usr/include`),
  implementation: `usr/lib/fxposix.c`, build: `tools/build_fxposix.py`.
- Opt-in object `/data/fxposix.o` linked with `fxlibc` on the native FX ABI;
  no Linux syscall numbers or binary compatibility layer.
- Implemented APIs: POSIX file calls (`openat`, `fstatat`, `unlinkat`, `mkdirat`,
  `renameat`, `symlinkat`, `readlinkat`, `linkat`, `faccessat`, `fchmodat`,
  `fchownat`, `truncate`, `pread`/`pwrite`, `readv`/`writev`, `preadv`/`pwritev`,
  `pipe2`, `dup3`, `close_range`, `getrandom`), `poll`/`ppoll`/`select`/`pselect`,
  `getopt`/`getopt_long`, `sscanf`/`vsscanf`, `asprintf`/`vasprintf`,
  `dprintf`/`vdprintf`, `getdelim`, `fseeko`/`ftello`, `mkstemp`/`mkdtemp`,
  `realpath`, `strtoll`/`strtoull`/`strtod`, string helpers (`stpcpy`,
  `strlcpy`/`strlcat`, `mempcpy`, `explicit_bzero`), signals (`sigaction`, sigset
  helpers, `pause`/`sigsuspend`/`alarm`), time (`gettimeofday`,
  `clock_getres`/`nanosleep`/`clock_nanosleep`, `localtime_r`/`gmtime_r`/
  `mktime`/`strftime`), process groups/credentials, termios/tty helpers and IPv4
  sockets (`socket`, `bind`, `connect`, `listen`, `accept`, `send`/`recv`,
  `sendto`/`recvfrom`, `getsockname`/`getpeername`, `setsockopt`/`getsockopt`,
  `inet_pton`/`inet_ntop`/`inet_aton`/`inet_ntoa`, `getaddrinfo` with numeric
  IPv4 and optional `dns_resolve_a`).
- Freax ABI 1.16 additions/fixes used by this layer: `FX_geteuid`/`FX_getegid`;
  native `FS_O_RDWR`; `FX_fcntl(FX_F_GETFL)` 0/1/2 reporting; `O_APPEND` state is
  cleared when an fd entry is reused; `fxlibc open()` forwards all open flags.
- Verification: `tests/fxposix.py` (ABI 1.16, POSIX API, TCP socket against a host
  test server, in-guest TCC compilation/link/run of portable `usr/posix_demo.c`).
- Limits: `select` uses the FX 64-fd kernel limit; AF_UNIX sockets remain the
  separate `FX_unix_*` API; `popen`/`system` are not provided; `FD_CLOEXEC`
  setting is reported unsupported by `fcntl` (no false close-on-exec claim).

### OpenAL 1.1 API subset (expanded)
- Headers: `include/AL/al.h`, `include/AL/alc.h`
- Implementation: `usr/lib/openal.c`
- Device/context lifecycle, buffer generation/data/query (including integer/
  vector buffer/listener/source entry points), source lifecycle, gain/pitch/
  looping/buffer binding, play/pause/play-resume/stop/rewind, vector variants,
  source state/type/offset queries, error state and extension queries.
- Pause/resume preserves a frame offset via `AL_SAMPLE_OFFSET`/
  `AL_BYTE_OFFSET`/`AL_SEC_OFFSET`; resume renders from the saved offset.
- Buffer formats: MONO8, MONO16, STEREO8, STEREO16 plus `AL_EXT_FLOAT32`
  MONO_FLOAT32/STEREO_FLOAT32; converted to stereo signed 16-bit and played
  asynchronously through the Freax FX audio syscall (AC97/HDA).
- Playback path: `alSourcePlay` uses the ABI 1.17 asynchronous audio queue
  (`FX_audio_submit` + `FX_audio_drain`); pause/stop flushes pending chunks.
- Streaming queues: `alSourceQueueBuffers` / `alSourceUnqueueBuffers`,
  `AL_BUFFERS_QUEUED`, `AL_BUFFERS_PROCESSED`, mixed sequentially at one
  frequency and played as one async chunk.
- Positional audio subset: listener gain/position/velocity/orientation;
  source position/velocity/direction, source-relative, reference/max distance,
  rolloff, cone angles/outer gain, distance models (inverse/linear/exponent,
  clamped and unclamped), equal-power stereo panning and distance attenuation
  applied in software before FX audio playback.
- Demo: `usr/oaldemo.c` -> `/bin/oaldemo`; test: `tests/openal.py` captures
  QEMU AC97 WAV sink and verifies frames/peak/non-zero samples plus static,
  streaming (16-bit + float32 + 8-bit), pause/offset, listener3i, 3D query and
  error paths.
- Limits: pitch is stored/queried but not resampled; no HRTF/EFX/filters,
  capture, multiple devices or backend plugins; software mixer/backend is
  Freax FX audio, not upstream OpenAL Soft.

### GLFW 3 API subset
- Header: `include/GLFW/glfw3.h`
- Implementation: `usr/lib/glfw.c` backed by FX11 desktop window protocol and
  `fxui_app` event pump.
- Window create/destroy, should-close, size/framebuffer size, context current,
  swap interval, poll/wait events, monotonic time, key/mouse button/cursor
  callbacks, key/mouse state queries, primary monitor/video mode stub.
- Demo: `usr/glfwdemo.c` -> `/bin/glfwdemo` with OpenGL 1.1 cube loop;
  test: `tests/glfw.py` (opens 800x600 FX11 window, verifies presentation and
  screenshot colors, closes on Esc).
- Limits: no multi-window contexts, resize events, scroll/char/text callbacks,
  joystick/gamepad, monitor enumeration, native Vulkan/GPU swapchain or
  GL loader/GLX/EGL.

### OpenGL / FreaxGL software rasterizer (fixed pipeline + 3.3 core subset)
- `include/GL/gl.h`, `usr/lib/gl.h`, `usr/lib/gl.c`, `usr/lib/gl33.c`,
  `usr/lib/gl33_shader.c`: software rasterizer used by `fxglcube`, `glfwdemo`
  and `gl33test`; legacy fixed-function calls remain available.
- FreaxGL 3.3 core-style API subset: `glCreateShader`/`glShaderSource`/
  `glCompileShader`, `glCreateProgram`/`glAttachShader`/`glLinkProgram`/
  `glUseProgram`, `glGetShaderiv`/`glGetProgramiv`/info logs/active uniform
  and attribute queries, `glGetUniformLocation`/`glUniform*`/`glUniformMatrix4fv`,
  `glGetAttribLocation`/`glBindAttribLocation`, VAO (`glGenVertexArrays`/
  `glBindVertexArray`), VBO/EBO (`glGenBuffers`/`glBindBuffer`/`glBufferData`/
  `glBufferSubData`), `glVertexAttribPointer`/`glEnableVertexAttribArray`,
  `glDrawArrays`/`glDrawElements`/`glDrawElementsBaseVertex`, `glActiveTexture`
  with 8 units, `glGenerateMipmap`, `glBlendFuncSeparate`/`glBlendEquation*`,
  and basic FBO/RBO (`glGenFramebuffers`, `glBindFramebuffer`,
  `glFramebufferTexture2D`, `glCheckFramebufferStatus`, renderbuffers).
- GLSL 3.30 subset interpreter: `#version`/layout(location=N)/in/out/uniform/
  attribute/varying declarations, constructors, swizzles, arithmetic, vec/mat4
  multiply, `dot/length/normalize/mix/clamp/min/max/abs/sin/cos/tan/pow/floor/
  fract/step/smoothstep`, `texture`/`texture2D`, simple `if` and straight-line
  main() statements. Unsupported GLSL features fail compilation with a log.
- Queries report `GL_VERSION = "3.3 FreaxGL"`,
  `GL_SHADING_LANGUAGE_VERSION = "3.30 FreaxGL"`, `GL_MAJOR_VERSION=3`,
  `GL_MINOR_VERSION=3`, core profile bit.
- Tests: `tests/gl33_host.py` (host shader triangle, indexed draw, texture,
  FBO readback), `tests/gl33.py` (guest `/bin/gl33test`), plus legacy
  `tests/gl_host.py`, `tests/glfw.py`, `tests/desktop_gl.py`.
- Limits: this is a software subset, not a conformant OpenGL 3.3/4.4 driver;
  no geometry/tessellation/compute shaders, no loops/arrays/multiple render
  targets, no MSAA/GPU acceleration, no GLX/EGL/GLVND, and no Vulkan ICD
  (FreaxVK remains a separate software subset).
- Immediate mode: POINTS/LINES/LINE_STRIP/LINE_LOOP/TRIANGLES/
  TRIANGLE_STRIP/TRIANGLE_FAN/QUADS/POLYGON, glRect*, float/double/int/ubyte
  color/vertex/texcoord/normal entry points, double matrix forms.
- Matrices: modelview/projection/texture matrices, push/pop/load/mult,
  ortho/frustum/translate/scale/rotate, texture coordinate transform.
- State: depth test with all compare functions, depth mask, color mask,
  blend with common factors, cull/front face, wireframe polygon mode,
  scissor test, clear depth/color.
- Client arrays: vertex/color/texcoord pointers (float/double/ubyte),
  `glDrawArrays`, `glDrawElements` (ubyte/ushort/uint).
- Textures: RGBA/RGB/LUMINANCE/ALPHA/LUMINANCE_ALPHA upload, sub-image
  update, clamp/repeat wrap, bind/delete, nearest sampling.
- Queries: `glGetIntegerv`, `glGetFloatv`, `glGetBooleanv`, `glReadPixels`,
  `glGetString`, `glGetError`.
- Host test: `tests/gl_host.py` covers rasterization, depth, lines/points,
  matrices, client arrays, textures/subimage, scissor/readback, wireframe
  and error state.
- `usr/lib/vk_soft.c` provides the separate FreaxVK software pipeline subset.
- Full OpenGL 4.4/conformant GLSL compiler, GPU acceleration and full Vulkan
  ICD are NOT implemented; the 3.3 core subset above is software-only.

### WiFi / Bluetooth / hardware
- WPA2-PSK core: `include/freax/wifi.h` + `net/wifi_wpa.c` implements
  PBKDF2-HMAC-SHA1 PMK derivation, 64-hex PMK parsing, WPA2 PRF, 384-bit CCMP
  PTK derivation and 128-bit EAPOL-Key MIC generation/constant-time check.
  Host test `tests/wpa_host.py` verifies the IEEE 802.11i PMK vector and
  Python-cross-checked PTK/MIC values.
- Bluetooth UI: `usr/fxbluetooth.c` -> `/bin/fxbluetooth` reads
  `/proc/bluetooth` live, requests HCI inquiry via `/proc/bluetooth` and shows
  adapter/device list; Settings Bluetooth page now has a Scan action.
- WiFi manager core: `net/wifi.c` + `/proc/net/wifi` supports `scan`,
  `disconnect`, `connect <ssid> [password]`, radio registration and AP list;
  `usr/fxwifi.c` -> `/bin/fxwifi` provides network selection, masked password
  input, Connect/Disconnect/Scan and state display; `usr/wifitest.c` exercises
  wrong-password rejection, WPA2-PSK 4-way PTK/MIC verification and open
  association through `net/wifi_test.c`. The test radio is a clearly labelled
  virtual radio attached only with proc command `simon` (boot default has no
  WiFi adapter, so existing honest "no WiFi" panels stay unchanged).
- Intel igb (82576/82580/I350) driver: `drivers/net/igb.c` uses the igb queue
  register block, advanced RX/TX descriptors, MDIC PHY autoneg restart, and is
  verified with QEMU's `igb` 8086:10c9 model (DHCP + gateway ping,
  `tests/net_igb.py`).
- WiFi netdev/data path: successful `wifi_connect_start()` registers `wlan0`
  (default netdev) with `wifi_net_rx()`/`tx_net` hooks, so DHCP, ARP, ping and
  SNTP run over the wireless interface. The virtual test radio bridges these
  Ethernet frames to `eth0` (including RX redirect) to validate the full path;
  `/proc/net/wifi` reports `netdev=wlan0`, `wlan_tx`, `wlan_rx`, and
  `wifitest --netuse`/`tests/wifi_netuse.py` verify DHCP + SNTP + ping.
- MT7922 driver now allocates the RX data ring (0x520, 256 descriptors),
  initializes MDP DCR0/DCR1, and counts `mt7922_rx_data` frames (scan results
  arrive on this ring). Still missing: real MT7922 firmware association
  (802.11 auth/assoc MCU STA/BSS/WTBL setup), WPA2 4-way/key installation, TX
  data ring, and on-silicon validation; `mt7922_connect` remains
  `-ENOTSUP` and real-hardware HCL stays 0/3.

### Official Freax management apps (new)
- `fxdevmgr` Freax Device Manager (`/proc/pci`, partitions, net/audio,
  Bluetooth summary tabs).
- `fxsysinfo` Freax System Information (summary/hardware/components/
  environment; exports report to `/home/root/sysinfo.txt`).
- `fxeventvwr` Freax Event Viewer (live `/proc/kmsg`, `/proc/audit`,
  kernel info).
- `fxdiskmgr` Freax Disk Management (statfs volumes with usage bars and
  `/proc/partitions` view).
- `fxservices` Freax Services (kernel modules/tasks/interrupts view).
- `fxbluetooth` Freax Bluetooth (adapter scan/status).
- `fxwifi` Freax Wi-Fi (scan, AP selection, masked password entry, connect).
- `fxpeople` Freax People (local contacts persisted to `.config/people.txt`).
- `fxcontrol` Freax Control Panel (launcher for system management apps).
- `fxresmon` Freax Resource Monitor (live `/proc` memory/task/network graph).
- `fxweather` Freax Weather (city input, fetches wttr.in over HTTP via FX_http_get,
  caches last conditions in `.config/weather.txt`; network required).
- `fxsecurity` Freax Security (overview, firewall rule count/add ICMP drop/clear via
  FX_netfilter, recent audit log; no antivirus engine is bundled).
- Gates: `tests/desktop_official.py` launches all twelve through the desktop,
  verifies window presentation/screenshot colors/exit; `tests/wifi.py` runs the
  WiFi core + UI password flow against the virtual test radio.
- These are independent Freax implementations with system-data-backed
  functions; they are not bit-for-bit copies of proprietary Windows apps and
  do not use Microsoft assets/trademarks.

### Native Java class-file runtime subset (`fxjvm`)
- `usr/fxjvm.c` + `usr/fxjvm_exec.c` -> `/bin/fxjvm`; no Linux compatibility
  layer; class files are read directly from Freax files.
- Reads Java 8 (major 52) and Java 17 (major 61) class files (accepts 45..65),
  including full constant-pool tags, BootstrapMethods, StackMap skipping,
  fields, methods and exception table.
- Interpreter: common loads/stores/stack ops, int/long/float/double math,
  conversions/comparisons, branches, switches, arrays (including multi-dim),
  objects/fields, user-class methods/constructors/super classes, static
  `<clinit>`, `checkcast`/`instanceof`, `athrow` with catch handlers, and
  `invokedynamic` string concatenation (`StringConcatFactory.makeConcat`/
  `makeConcatWithConstants`).
- Core native API subset: `java/lang/Object`, `String`, `StringBuilder`/
  `StringBuffer`, `System.out/err/currentTimeMillis/nanoTime/arraycopy`,
  `Math`, `Integer`/`Long`/`Boolean` parsing/formatting, `ArrayList`
  (add/get/set/size/remove/clear/contains/toString), exceptions/messages.
- Demo assets: official `javac --release 8` and `--release 17` output under
  `/share/java8` and `/share/java17`; `tests/fxjvm.py` runs `/bin/fxjvm` in
  guest and verifies output and `major=52`/`61`.
- Limits: NOT official OpenJDK 8/17 (no HotSpot, JNI, java.lang.invoke beyond
  string concat, reflection, threads, full Java SE/XML/Swing/AWT/JavaFX,
  LWJGL, HMCL or `javac` in guest). It is a native porting foundation, not a
  complete Java SE runtime; do not claim official Java 8/17 compatibility.

## Removed by request
- Old `fxjava` preview interpreter and its Java class previews/tests (replaced
  in this tree by the new native `/bin/fxjvm` subset above; not OpenJDK).
- `FreaxCraft` voxel demo and desktop/menu/test references.
- The Start tile and desktop shortcut previously used by FreaxCraft now point
  to Calendar (`/bin/fxcalendar`).

## Not yet implemented (honest status)
- Full official JVM (OpenJDK/HotSpot 8/17 or equivalent), full Java SE class
  libraries, Swing/JavaFX, AWT/GLFW bindings for Java, LWJGL, JNI bridge and
  HMCL. `fxjvm` only covers the class-file subset documented above.
- Full OpenAL Soft, full GLFW upstream port, conformant OpenGL 3.3/4.4 driver,
  GLSL full language, Vulkan ICD, GLVND/EGL.
- Full Windows 11 app parity and 1:1 proprietary UI; Freax apps are native
  equivalents built on FXUI with Freax-owned visuals. New apps so far include
  Calendar/Tasks/Clock/Calculator/Notes/Paint/Photos/Player/PDF/Office/Store/
  Settings/Task Manager/Device Manager/System Information/Event Viewer/Disk
  Management/Services/Bluetooth/Wi-Fi/People/Control Panel/Resource Monitor.
- WiFi password connection requires a real WiFi driver/firmware plus the
  supplicant state machine; no supported WiFi hardware driver exists yet.
  Ethernet DHCP/USB tethering and Wonder browser HTTPS are working.

### Stability/ABI 1.17 additions (2026-12-17)
- Kernel audio worker `audiod` with bounded PCM queue: `FX_audio_submit`,
  `FX_audio_drain`, `FX_audio_flush`; verified by `tests/audio_async.py`
  (HDA/AC97 submit ~1 ms vs ~1 s drain), `boot_chime.py`, `hda_audio.py`,
  `openal.py`.
- Scheduler policy/priority calls + POSIX `sched.h`; `pthread_cond_timedwait`
  and futex sleeper timeout; verified by `tests/runtime17.py`.
- Desktop app supervisor (restart up to 3 crashes, blue recovery screen) and
  `/bin/fxsnap` user-data snapshot/restore; see `Documentation/stability-2026.md`.
- Limits: policy calls are fairness-weight approximations, not hard RT; audio is
  one global sequential queue without realtime mixing; fxsnap is file-level
  user-data backup, not a block-level system snapshot; no Linux 6.4 ABI claim.

### SMP / RT / affinity follow-up (2026-12-17)
- AP scheduler online: per-CPU GDT/TSS, idle tasks, run queues, load balancing and
  per-task `on_cpu`/`syscall_regs`/TLB/CR3 fixes; `smp_parallel.py` shows 3.51x
  speedup with children on CPU 0..3 on a 4-vCPU KVM guest.
- `SCHED_FIFO/RR` implemented as priority classes over the Fair scheduler (RR 4 ms
  slice); `rt_sched.py` verifies priority validation and FIFO wake latency under a
  normal hog (KVM single vCPU, max_late_ms=0). Not a certified hard-real-time kernel.
- Affinity syscalls now store and enforce per-task 64-bit CPU masks.
- Still unverified/unsupported: real 2022+ physical HCL, full Linux 6.4 ABI,
  shared-mm multi-thread TLB shootdown, native modern GPU/I225/RTL8125/WiFi drivers.

### Productivity media codecs (2026-12-18)
- `third_party/stb/stb_image.h` (stb_image v2.34, public domain/MIT, header
  retained) is linked into `fxview`, `desktop` and `fxpdf` via
  `usr/lib/stb_image_impl.c` with JPEG-only configuration and
  `STBI_NO_THREAD_LOCALS` for the freestanding Freax ABI; Windows not present.
- `third_party/dr_libs/dr_mp3.h` (dr_mp3 v0.7.5, public domain/MIT-0, header
  retained) is linked into `fxplayer` via `usr/lib/audio_mp3.c`; decodes MP3 to
  stereo s16 PCM for `FX_audio_submit`. `third_party/dr_libs/dr_flac.h`
  (dr_flac, public domain/MIT-0, header retained) is linked via
  `usr/lib/audio_flac.c` for FLAC decode. `third_party/stb/stb_vorbis.c`
  (stb_vorbis, public domain/MIT, header retained) is linked via
  `usr/lib/audio_ogg.c` for Ogg Vorbis decode. `third_party/dr_libs/dr_wav.h`
  (dr_wav, public domain/MIT-0, header retained) is linked via
  `usr/lib/audio_wav.c` as WAV format fallback. No upstream license notices changed.
- See `Documentation/productivity-2026.md` for app capabilities and limits.
