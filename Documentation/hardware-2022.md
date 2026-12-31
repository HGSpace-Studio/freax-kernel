# 2022+ laptop/desktop hardware adaptation (0.3.31-dev)

Updated 2026-12-17. This is a working compatibility slice, not a claim that
every 2022+ laptop/desktop is supported. No Linux binary compatibility layer is
used; all drivers below are native Freax kernel code.

## Adaptive display path (native HiDPI density + UEFI GOP)

- The UEFI loader (`bootloader/arch/x86_64/uefi/efi_graphics.c`) selects a
  comfortable desktop mode in `gfxmode=auto`: the tallest landscape GOP mode up
  to 1200 lines (tie-broken by width), or the smallest landscape mode above
  1200 when a panel offers only taller modes. Square/portrait helper modes are
  filtered out (landscape aspect at least 5:4), and fabricated 4K/8K GOP entries
  are not selected automatically. An explicit `gfxmode=WxH` still selects that
  exact mode when offered and falls back to 1024x768 otherwise.
- The desktop (`usr/desktop.c`) chooses an adaptive UI density from the
  physical framebuffer height and renders the logical scene **directly into a
  native framebuffer backing store** through FR2D (`fr2d_create_scaled`), not by
  rasterising at 1x and upscaling the finished canvas:
  - <=1200 lines (1920x1200, 1920x1080, 1366x768, 1280x720, 1024x768) -> 100%
    native 1:1 UI.
  - 2560x1440 -> 125% (logical 2048x1152).
  - 2560x1600 / 1800-line panels -> 150% (logical 1707x1067).
  - 3840x2160 (4K) -> 200% (logical 1920x1080).
  - FR2D primitives, rounded-corner coverage, wallpaper filtering and text are
    rasterised at the physical backing resolution; compact UI text uses native
    20/24/32 px FreeType atlases for 125/150/200% (with the full 16 px atlas for
    100%). FXUI applications negotiate `FX11_CREATE_DPIAWARE` with physical
    backing pixels and logical window/input coordinates, so their text and
    widgets are native-sharp too.
- Pointer events stay in logical UI coordinates, so hit-testing, window
  resizing and edge drags keep the same coordinates at every density. The
  framebuffer console scales its antialiased font with panel height
  (`fb_scale = fb.height / 540`, capped at 4).
- The FX Compositor 2 (FXC2) stage keeps a native damage-tile scene, a separate
  cursor overlay and per-client frame admission. Every scene or window update
  goes through one staging surface and one framebuffer blit with the cursor
  composited into the same buffer when it intersects the update, so moving the
  pointer over a repainting app never blanks the cursor between two blits;
  adjacent cursor moves are staged as one combined patch. Focus changes repaint
  only the affected title bars and taskbar slots instead of the whole desktop.
  Hover hit-testing is resolved against the actual topmost window so a covered
  Files/Editor window no longer repaints (and drags the cursor layer) under an
  active app. `FX_fb_blit` damage rectangles are filter-aware: integer 2x/3x/4x
  replication, area minification and centre-aligned bilinear magnification.
  Full-frame clients are throttled with socket backpressure to the desktop's
  measured presentation budget; background/minimised clients are heavily
  throttled and heavy repaints pause behind open menus, so one window rendering
  continuously cannot make the shell unresponsive. FXUI apps coalesce pointer
  motion per button state, skip off-window motion events, and diff rows with
  word-at-a-time `memcmp` instead of scanning every pixel; the base libc
  `memcpy`/`memset`/`memcmp` move 32 bytes per loop (SSE is disabled in the base
  user ABI), which also keeps app launch and large surface uploads smooth.
- This is still a firmware-framebuffer/VM display path: no native
  Intel/AMD/NVIDIA GPU 2D/3D acceleration driver is present. `FreaxGL` remains
  software rendering.

## Native GPU display driver: VMware SVGA-II / VirtualBox VMSVGA (2026-12-20)

- The FREAX GPU driver source tree lives in `drivers/gpu/freax-gpu/` as an
  official Freax source section.
- `drivers/gpu/vmware_svga.c` is a native Freax kernel port of the
  `svga/vmware_svga.cpp`, `svga_fifo.cpp` and `svga_io.cpp` SVGA-II transport:
  - binds PCI `15ad:0405` (QEMU `-vga vmware`, VirtualBox VMSVGA);
  - validates BAR0 index/value registers, BAR1 VRAM and BAR2 FIFO, enables
    memory/IO/bus-master, negotiates SVGA-II v2 (`0x90000002`);
  - maps VRAM write-combining using PAT entry 4 (`cpu_pat_enable_wc()` on BSP
    and all APs, `paging_map_mmio_wc()` huge pages) and FIFO uncached;
  - publishes the FIFO ring header (`min/max/next/stop`, extended FIFO
    registers), programs the native SVGA mode (width/height/32bpp XRGB),
    verifies pitch/masks/framebuffer offset by register readback, and takes
    over `SVGA_REG_CONFIG_DONE`;
  - copies the current firmware framebuffer into the SVGA VRAM primary, then
    hands VRAM to the console (`console_adopt_fb`); every `FX_fb_blit` damage
    rectangle is reported to the host through FIFO `SVGA_CMD_UPDATE` (with
    `SVGA_REG_SYNC`). `/proc/gpu` reports `status=ready`, mode/pitch/offset,
    VRAM/FIFO sizes, FIFO capabilities and `wc=1 accel=svga2-fifo`; System
    Information shows the GPU adapter/driver/status.
- Verified:
  - QEMU/KVM `-vga vmware`: `gpu0 ... driver=vmware-svga status=ready`,
    mode 1920x1200 pitch 7680, fb `0x80000000`, VRAM 16 MiB, FIFO 64 KiB,
    `fifocaps=1 wc=1`; desktop first frame renders via SVGA VRAM.
    `tests/gpu_svga.py` PASS (`ready=1 framebuffer=1 desktop=1 wc=1 fifo=1`);
    screenshot `artifacts/gpu-svga/qemu-vmware-desktop.ppm`.
  - VirtualBox 7.2 headless with `graphicscontroller="vmsvga"`:
    `gpu0 pci=00:02.0 vendor=15ad device=0405 driver=vmware-svga
    status=ready`, mode 1920x1200 fb `0xe0000000`, VRAM 128 MiB, FIFO 2 MiB,
    `wc=1`; desktop and Files window rendered through the driver; Minecraft
    26.1 launcher/window rendering still works via FINUX ABI (sampled 2-6 fps,
    still llvmpipe CPU OpenGL). Evidence `artifacts/gpu-svga/` (desktop, Files,
    Minecraft loading screenshots and UART log). VM powered off via ACPI with
    UART restored off.
- Honest limits: only the SVGA-II/VMSVGA display/FIFO path is ported to the
  Freax kernel. The FREAX GPU GBOBJECTS/SVGA3D/DX accelerated-2D command
  queue, Intel/AMD/NVIDIA backends, VirtIO/VirGL backend and hardware cursor
  are vendored but not yet ported; `virtio-gpu` remains `GET_DISPLAY_INFO`
  only. OpenGL/OpenGL ES still runs on Mesa llvmpipe, so 60fps Minecraft and
  physical 2022+ GPU acceleration are not achieved. VirtualBox's default
  `VBoxSVGA` (`80ee:beef`) is not bound; the VM was switched to `VMSVGA`.

### Verified in QEMU/OVMF

- `tests/display_adaptive.py` PASS:
  - auto -> `graphics: 1920x1200`, `desktop: mode 1920x1200 ui 1920x1200`
    (1:1, not 2560x1600/8K), screenshot 1920x1200, mouse click opens Settings
    at logical (30,1168)/(340,850).
  - explicit 2560x1440 -> logical UI 2048x1152 at 125% native HiDPI.
  - explicit 2560x1600 -> logical UI 1707x1067 at 150% native HiDPI.
  - explicit 1280x720 -> UI 1280x720 (1:1).
- VirtualBox 7.2 headless auto mode now selects `graphics: 1920x1200` /
  `desktop: mode 1920x1200 ui 1920x1200` (screenshot 1920x1200) instead of the
  7680x4320 GOP maximum; see `artifacts/vbox-20261218/desktop-1920x1200.png`.
- `tests/desktop_mouse_gui.py` PASS on the auto 2560x1600/UI 1920x1200 desktop.
- `tests/desktop_resize.py` PASS on the scaled desktop (builtin + FX11 windows).
- `tests/responsive.py` PASS 1024x768, 1280x720, 1920x1080, 1920x1200.
- `tests/desktop_render_flood.py` PASS: a continuous 800x600 full-frame GLFW
  client stays throttled while start-menu input remains <0.2 s and the client
  closes promptly through the window manager.
- `tests/desktop_fxui.py`, `tests/desktop_files.py`, `tests/render_smooth.py`,
  `tests/fx11.py` PASS after the FXC2 cursor-overlay and HiDPI changes.
- `tests/m7_display.py` PASS 800x600, 1024x768, 1280x720, 1366x768, 1920x1080,
  2560x1440, 3840x2160 fallback. (`tests/boot_menu.py` now writes an explicit
  per-size `gfxmode` into its private test image, PASS 1920x1200.)
- QEMU OVMF exposes modes up to 2560x1600 on this test host; 3840x2160 and
  4096x2160 explicitly requested modes are not offered and fall back to
  1024x768 (tested). The 4K/8K scaling math is the same code path exercised by
  2560x1440/2560x1600.

## PCI / PCIe discovery

- `drivers/pci/pci.c` enumerates all 256 config buses once (function 0 first,
  multifunction bit checked), caches up to 192 devices, and serves
  `pci_find*`, `/proc/pci` and `/sys/bus/pci/devices` from that cache.
- Previously only buses 0..7 were scanned. On a 2022+ board with many PCIe
  root ports, firmware-assigned secondary buses frequently exceed 7; devices on
  those buses were invisible to every driver.
- Verified: `tests/pci_highbus.py` PASS with 12 QEMU `pcie-root-port` devices;
  the e1000e lands on bus 12 (`0c:00.0 8086:10d3`), is enumerated, binds, gets
  DHCP 10.0.2.15 and answers gateway ping.

## Storage: NVMe 4Kn

- `drivers/block/nvme.c` accepts both 512-byte (LBADS=9) and 4096-byte
  (LBADS=12) LBA formats. 4Kn namespaces are exposed to the block layer as
  512-byte sectors; aligned requests map directly to one native 4 KiB page,
  unaligned/partial requests perform read-modify-write under the controller
  lock. Capacity/reporting/logging unchanged.
- Verified: `tests/nvme_4k.py` PASS with QEMU
  `nvme-ns,logical_block_size=4096,physical_block_size=4096` and a 1 KiB-block
  ext2 filesystem (forces partial-block RMW): mount, read, execute, write and
  persist across reboot (`lba=4096`). Existing 512-byte `tests/m7_nvme.py` PASS.

## Ethernet: Intel e1000e family

- `drivers/net/e1000e.c` PCI ID table expanded to 50 models, including Intel
  I217/I218/I219 (0x0D4C/0D4D/0D4E/0D4F/0D53/0D55/0DC5..0DC8/156F/1570/
  15B7..15BE/15D6..15E3/15F4/15F5/15FB/15FC/1A1C..1A1F/550A/550B), I210/I211
  and 82574/82579/82540/82545/QEMU e1000e. These I219 parts use the e1000e
  register model (same legacy RX/TX rings, RAL/RAH MAC, EERD NVM fallback).
- Verified on QEMU 82574L (`tests/m8_e1000e.py` PASS full DHCP/ARP/ICMP/TCP/UDP
  matrix) and QEMU 82540EM (`tests/net_e1000.py` PASS). **Real I219 hardware
  probing/DHCP is not yet verified on a physical 2022+ machine.**

## Other drivers already present

- Storage: AHCI (`drivers/block/ahci.c`), NVMe (above), legacy ATA PIO,
  virtio-blk.
- USB: xHCI host controller (USB2/USB3 speed handling, port reset, hubs, HID
  boot keyboard/mouse, CDC-ECM/RNDIS network tethering, USB mass storage BOT,
  Bluetooth HCI event transport).
- Input: PS/2 keyboard/mouse + USB HID boot keyboard/mouse.
- Audio: generic Intel HDA (PCI class 04/03, codec/widget discovery) and AC97.
- Network: Intel e1000e/I219, igb (82576/82580/I350), Realtek RTL8139 and
  RTL8168/8111 (`rtl8168.c`), virtio-net.
- ACPI shutdown/power-off and basic ACPI tables.

## Not implemented / not verified (honest limits)

- Native GPU drivers for 2022+ integrated/discrete graphics (Intel Xe/Arc, AMD
  RDNA2/RDNA3, NVIDIA Ampere/Ada) are not ported yet (source tables/backends
  live in `drivers/gpu/freax-gpu/`); on physical graphics the
  display still uses the UEFI GOP framebuffer. Only the virtual SVGA-II/VMSVGA
  display/FIFO driver above is active; no accelerated 3D/OpenGL, no hardware
  video decode, no PRIME/hotplug.
- Intel I225/I226 (igc) and Realtek RTL8125 2.5GbE: no verified native driver.
  The existing `rtl8168.c` ID list includes 0x8125 but its register programming
  is the legacy RTL8169 model and has no QEMU model or real-hardware proof;
  treat RTL8125 as unverified/unsupported.
- Wi-Fi: no real hardware driver/firmware loader (Intel AX2xx, MediaTek MT7922,
  Realtek RTL8852 etc. are unsupported); the virtual test radio is not real
  Wi-Fi. Bluetooth HCI works over USB transport; built-in combo Wi-Fi/BT PCIe
  parts are unsupported.
- Laptop I2C-HID touchpads, SoundWire/DSP audio, Thunderbolt/USB4 hotplug,
  ACPI battery/thermal/fan control, fingerprint readers, webcam/camera.
- Real 2022+ HCL: 0 physical machines tested; all evidence above is QEMU/OVMF
  with KVM (plus existing QEMU/VirtualBox boot evidence). Do not mark HCL as
  passing without serial/photo evidence from real laptops/desktops.

## Usage

- `gfxmode=auto` (default) follows the firmware's landscape modes and picks a
  comfortable desktop mode (tallest ≤1200 lines, else smallest above 1200), and
  the desktop scales the UI canvas automatically. To force a native high-DPI
  mode, set e.g. `gfxmode=3840x2160` in `/freax/freax.cfg`; unsupported
  requests fall back to 1024x768 as before.
- Boot UEFI native (not CSM) so GOP exposes native panel modes. Legacy BIOS
  path still uses the stage2 VBE mode.
- Regression commands:
  `python3 tests/display_adaptive.py`, `python3 tests/pci_highbus.py`,
  `python3 tests/nvme_4k.py`, `python3 tests/m7_nvme.py`,
  `python3 tests/m8_e1000e.py`, `python3 tests/desktop_mouse_gui.py`,
  `python3 tests/desktop_resize.py`, `python3 tests/responsive.py`.

## VirtIO GPU VirGL 3D probe (2026-12-31)

The native virtio_gpu driver now negotiates VIRTIO_GPU_F_VIRGL when offered
(for example QEMU -device virtio-gpu-gl-pci -display egl-headless,gl=on),
queries the VirGL capset, creates a 3D context, creates a 64x64 renderable
resource, verifies a guest-to-host-to-guest 3D transfer and submits a VirGL
NOP command. The probe follows the Aether virtio-gpu driver
(aether-os-studio/aether, Apache-2.0). /proc/gpu reports virgl=1 with capset
version/size when the probe succeeds; non-VirGL devices keep the existing 2D
control-plane path. Wiring this 3D transport to a DRM render node and Mesa is
the next step; Minecraft still uses llvmpipe until that lands.
