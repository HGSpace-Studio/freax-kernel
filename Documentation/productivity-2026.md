# Freax Productivity Suite (2026-12-18)

This milestone upgrades the bundled desktop applications away from demo
viewers toward daily Windows 11-style productivity tools. All applications
remain native Freax ABI programs (no Linux syscall/ELF compatibility layer).

## Shared Windows 11 Fluent UI framework

`include/freax/fxui.h` + `usr/lib/fxui.c` + `usr/lib/fxui_fluent.c` add a
Windows 11 Fluent palette and reusable chrome used by the productivity apps:

- Light palette: Mica-like `#F3F3F3` background, `#FFFFFF` cards, `#1A1A1A`
  text, `#5D5D5D` muted text, `#0067C0` accent, `#E1E1E1` borders.
- Dark palette: `#202020` background, `#272727` panels, `#F2F2F2` text,
  `#4CC2FF` accent. Custom user themes still override via existing theme code.
- `fxui_fluent_header`, `fxui_fluent_tabs`, `fxui_fluent_button`,
  `fxui_fluent_tool`, `fxui_fluent_status`, `fxui_fluent_sidebar_item`.
- Existing FXUI widgets (`fxui_text_area`, `fxui_slider`, `fxui_button`, ...)
  remain unchanged for other apps/tests.

## FreaxOffice (`/bin/fxoffice`)

A single Fluent-styled Office shell with Home/Insert/View ribbon, page/slide
rail, document workspace, and status bar. Format detection by extension:

- **Word / DOCX** (`DOC_WORD`): parses `word/document.xml` with zlib inflate,
  preserves paragraphs and Heading1/2/3/Title styles, lays out white paper pages
  with page navigation and word count; Edit mode converts to editable source
  (`# Heading`) and Save writes a valid OOXML DOCX (stored ZIP.
- **Spreadsheet / CSV** (`DOC_SHEET` for `.csv`): parses quoted comma-separated
  rows into the active sheet grid, edits/selects like XLSX, and saves valid CSV
  with quoting for commas/quotes; desktop `.csv` opens in FreaxOffice.
- **Excel / XLSX** (`DOC_SHEET`): parses workbook sheet list + relationships
  (up to 4 sheets), `xl/sharedStrings.xml` and each worksheet's cells (shared
  strings, inline strings, numbers) into 80x12 grids with A-Z/row headers,
  formula/edit bar, selection border and clickable sheet sidebar tabs; click
  cell, Enter/type to edit, Enter commit, Save writes a valid multi-sheet OOXML
  XLSX (workbook.xml, workbook.xml.rels, per-sheet worksheets, Content_Types)
  using inline strings.
- **PowerPoint / PPTX** (`DOC_SLIDES`): enumerates `ppt/slides/slideN.xml`,
  extracts title/body paragraphs into a 16:9 slide canvas with thumbnail rail,
  slide navigation, slideshow mode, and editable text source. Save repacks the
  original PPTX package in place, replacing only `ppt/slides/slideN.xml` and
  preserving themes, slide masters, layouts and other parts byte-for-byte
  (new slides are title + body text boxes). Validated by LibreOffice conversion
  to PDF/text.
- CLI: `fxoffice --roundtrip OUT INPUT` parses and re-saves DOCX/XLSX/PPTX
  for automation and validation.
- `tests/fxoffice_window.py` PASS (window + FX11 server), and
  `tests/productivity_apps.py` verifies XLSX/PPTX windows and DOCX/XLSX
  round-trips; saved files were additionally opened/converted by LibreOffice
  on the host (DOCX text and XLSX CSV matched the source fixtures).

## Notepad (`/bin/fxnotes`, window title kept `Freax Notes` for compatibility)

Windows 11-style Notepad with header, New/Save/Word wrap/A-/A+/Clear toolbar,
large text area with existing IME support, path argument for opening arbitrary
files, `Ctrl+S` (key 19) save to `/home/root/notes.txt` by default, status bar
with Modified/Saved, Ln/Col, zoom and UTF-8. `tests/fxnotes_save.py` and
`tests/pinyin_ime.py` compatibility preserved.

## Media Player (`/bin/fxplayer`)

Windows 11 Media Player dark layout with playlist sidebar, album placeholder,
now-playing metadata, waveform, click/drag progress, Previous/Play-Pause/Stop/
Next, keyboard space/arrows/1-9, and folder playlist scanning. Audio formats:

- PCM WAV (16-bit, mono/stereo, 8-48 kHz) via existing parser; other WAV
  variants (24/32-bit PCM, float, ADPCM etc) fall back to `dr_wav` adapter
  (`usr/lib/audio_wav.c`) decoded to stereo s16 PCM. Tested with 24-bit
  `/home/root/Music/Freax-Chime24.wav` (1 s 44.1 kHz -> 176,400 bytes).
- MP3 via `dr_mp3` adapter (`usr/lib/audio_mp3.c`); decodes to stereo 16-bit
  PCM, mono is duplicated to stereo, tested loading `/home/root/Music/Freax-Chime.mp3`.
- FLAC via `dr_flac` adapter (`usr/lib/audio_flac.c`, public domain/MIT-0,
  license header retained); decodes to stereo s16 PCM, mono duplicated to
  stereo, tested loading `/home/root/Music/Freax-Chime.flac`.
- Ogg Vorbis via `stb_vorbis` adapter (`usr/lib/audio_ogg.c`, public
  domain/MIT, header retained); decodes to stereo s16 PCM, mono duplicated to
  stereo, tested loading `/home/root/Music/Freax-Chime.ogg` (211,680 bytes
  PCM = 1.2 s 44.1 kHz stereo). Freestanding math subset (sin/cos/exp/log/pow/
  floor/ldexp/sqrt) is local to the adapter; no libm dependency.
- Playback uses the async kernel audio queue (`FX_audio_submit/drain/flush`)
  so UI remains responsive; existing WAV playback gate still passes.
- Limit: no FLAC/OGG/AAC yet; no real-time mixing; large MP3 decode is bounded
  by 16M frames (~6 min stereo 44.1 kHz) to avoid memory exhaustion.

## Video Player (`/bin/fxvideo`)

Windows 11-style dark video player for MPEG-PS (`.mpg/.mpeg`) files using
`pl_mpeg` (MIT, `third_party/pl_mpeg/pl_mpeg.h`): decodes MPEG-1 video frames
to RGBA and MP2 audio to stereo s16 PCM. UI: title bar, fitted 16:9/4:3 canvas,
play/pause/stop, ±2s seek, click/drag timeline, time labels, status bar,
Space/Enter/arrow keys, Q exit. Audio uses the same async kernel queue as
Media Player. Sample `/home/root/Videos/Freax-Demo.mpg` (320x240, 25 fps,
2.36 s, MP2 audio 44.1 kHz) loads and decodes in `tests/productivity_apps.py`.

## Photos / Image Viewer (`/bin/fxview`)

Windows 11 Photos dark command-bar UI: previous/next folder browsing, zoom
+/-/Fit/1:1, 90-degree rotate, slideshow toggle, status bar, folder scan.
Formats: PNG, BMP, PPM (native decoders in `usr/lib/image.c`) plus baseline
JPEG via `stb_image` (only JPEG enabled, TLS disabled for freestanding build).
Sample JPEG `/home/root/Pictures/Freax-Demo.jpg` decodes to 1280x800 in
`tests/productivity_apps.py`. Photos Start-menu entry now opens `fxview`
(instead of the FXUI widget gallery demo).

## PDF Reader (`/bin/fxpdf`)

Windows 11-style PDF reader shell: header, command bar (Prev/Next/zoom/fit),
thumbnail rail, white page with drop shadow, status bar, page/zoom keys.
Keeps native PDF 1.x text/page parser (FlateDecode, text operators) and now
renders basic vector paths: `m/l/re/h` path construction, `f/F/f*/S/s/B/b`
fill/stroke, `w` line width, `rg/RG/g/G/k/K` colors, `q/Q` graphics state;
scanline polygon fill and line strokes are scaled/clipped to the page. Path
curves `c`/`v`/`y` are flattened to line segments; text arrays `TJ` with
per-run kerning adjustments are supported alongside `Tj`/`'`. PDF text uses
the current fill color. It also renders image XObjects via `Do`:
DCTDecode (JPEG, using the same `stb_image` JPEG path as Photos), raw and
FlateDecode RGB/Gray/CMYK 8-bit images, positioned via `cm` affine unit-square
mapping and clipped to the page (6-image in-memory cache). Embedded fonts,
full transparency/form XObjects remain unimplemented.
`tests/pdf_reader.py` PASS (2 pages, page turn, exit); vector and image PDFs
are verified by `vectorpdf` (`/home/root/Vector.pdf`) and `imagepdf`
(`/home/root/Image.pdf`, embedded 320x200 JPEG image + text) in
`tests/productivity_apps.py`. The reader caches the rendered page surface and
only re-parses content streams/images when page or zoom changes, avoiding
inflate/JPEG work on every FXUI repaint tick.

## Desktop integration

- `.docx/.xlsx/.pptx` open in `fxoffice`; `.pdf` opens `fxpdf`; `.png/.bmp/
  .ppm/.jpg/.jpeg` open `fxview`; `.wav` opens `fxplayer`.
- Sample assets installed: `/share/office/demo.docx`, `demo.xlsx`, `demo.pptx`;
  `/home/root/Pictures/Freax-Demo.jpg`; `/home/root/Music/Freax-Demo.wav` and
  `Freax-Chime.mp3`.

## Open-source components and license notices

Third-party license/attribution notices are retained verbatim in their source
headers (they are not removed or hidden):

- `third_party/stb/stb_image.h` — stb_image v2.34, public domain / MIT
  (dual-licensed; see header). Used only for JPEG decoding in `fxview`,
  `desktop`, and `fxpdf`; compiled with `STBI_NO_THREAD_LOCALS` for the
  freestanding Freax ABI.
- `third_party/dr_libs/dr_mp3.h` — dr_mp3 v0.7.5, public domain or MIT-0
  (see header). Used only for MP3 decoding.
- `third_party/pl_mpeg/pl_mpeg.h` — PL_MPEG (MIT, copyright Dominic Szablewski;
  see header). Used by `fxvideo` for MPEG-1 video and MP2 audio decode.
- `third_party/dr_libs/dr_flac.h` — dr_flac (public domain/MIT-0, see header).
  Used by `fxplayer` via `usr/lib/audio_flac.c` for FLAC decode.
- `third_party/dr_libs/dr_wav.h` — dr_wav (public domain/MIT-0, see header).
  Used by `fxplayer` via `usr/lib/audio_wav.c` as WAV format fallback.
- `third_party/stb/stb_vorbis.c` — stb_vorbis (public domain/MIT, see header).
  Used by `fxplayer` via `usr/lib/audio_ogg.c` for Ogg Vorbis decode.
- Existing zlib 1.3.1 license/attribution remains in `third_party/zlib-1.3.1`.

## Verification

- `tests/productivity_apps.py` PASS:
  - XLSX and PPTX windows render under `fx11d` (1920x1200 screenshots),
    JPEG Photos decodes 1280x800, GIF Photos decodes 320x200 (static first
    frame), MP3 Media Player loads 44.1 kHz stereo,
    Video Player decodes a 320x240 MPEG-1 frame + 423,936 bytes MP2 audio, and
    DOCX/XLSX/PPTX roundtrip CLI saves all three formats (PPTX repack validated
    by LibreOffice conversion to PDF with matching slide text).
- `tests/fxoffice_window.py` PASS (1920x1200, colors 175).
- `tests/pdf_reader.py` PASS pages=2.
- `tests/desktop_media.py` PASS photos=1 player=1 audio=1.
- `tests/fxnotes_save.py` PASS bytes=2.
- Host LibreOffice validation of round-tripped files: DOCX text (124 bytes)
  and XLSX CSV rows matched the generated fixtures.

## Honest limits / next work

- PPTX saving repacks the original package and replaces slide XML text only
  (no adding/deleting slides, charts, animations or media editing); XLSX
  formulas/formatting are displayed as values/text, no charts/pivot/conditional
  formatting; DOCX formatting is limited to headings/paragraphs on save (styles
  beyond heading are lost on round-trip). Not a full Microsoft Office replacement.
- WAV (PCM16 + dr_wav fallback)/MP3/FLAC/OGG audio; video is MPEG-1/MP2 only;
  JPEG is baseline only (no progressive/CMYK); GIF renders the static first
  frame (no GIF animation), no HEIC/WebP.
- PDF basic vector paths/colors, Bezier path curves, `TJ` text arrays, and
  image XObjects (JPEG DCTDecode, raw/Flate RGB/Gray/CMYK) are rendered;
  embedded fonts, form XObjects, transparency, and text selection/search are
  still not implemented.
- Desktop built-in text editor remains for `.txt` (heavily covered by IME
  gates); `fxnotes` provides a separate Notepad app and can open paths via arg.
  File association switch to fxnotes for `.txt` is deferred until IME gates are
  migrated.
- Linux ABI translation at package install, deeper kernel/graphics performance,
  full browser and 2022+ real-hardware HCL remain future work; no fake PASS is
  claimed for those.

## Multi-agent expansion round 2 (2026-12-19)

- FreaxOffice XLSX formula evaluation (`usr/fxoffice.c`): parses `<f>` formulas
  as `=...`, displays computed values with a bounded fixed-point evaluator
  supporting `SUM/AVERAGE/MIN/MAX` ranges, cell refs, `+ - * /`, unary signs and
  parentheses (3 decimal places, `#ERR` on errors), while preserving formulas
  in the edit bar/save path. Fixture `assets/office-formula.xlsx` →
  `/home/root/Formula.xlsx`. Gate `tests/office_formula.py` PASS
  (`B1=60, B2=20, B3=30, C1=50`).
- Photos PNG export (`usr/fxview.c`): `s` writes the current rotated image to
  `/home/root/Pictures/fxview-save.png` with a freestanding RGB PNG writer
  (stored DEFLATE blocks, CRC32/Adler-32, partial-write handling); logs
  `FXVIEW SAVE path=... width=... height=... bytes=...`. Gate
  `tests/photo_save.py` PASS (save + reload of saved PNG at original size).
- Media Player playback modes (`usr/fxplayer.c`): `l` cycles repeat
  off/all/one, `h` toggles shuffle; worker completion via `waitpid(WNOHANG)`
  triggers safe auto-advance/stop according to repeat/shuffle (per-cycle
  played bitmap), preserves existing WAV/MP3/FLAC/OGG decoding, seek and track
  selection. Gate `tests/player_modes.py` PASS (`repeat=2 shuffle=1`).

- Notepad find (`usr/fxnotes.c`): `Ctrl+F` opens a Fluent find overlay;
  case-insensitive search over the document sets the cursor/lines and logs
  `FXNOTES FIND OPEN/query=... line=.../MISS/CLOSE`; Enter finds next with
  wrap, Backspace edits, Esc closes. Gate `tests/fxnotes_find.py` PASS;
  `tests/fxnotes_save.py` regression PASS.
- Linux source package `data=` files (`usr/fxpkg.c`): each
  `data=<source_rel> <dest_rel>` copies an in-package file to the install root,
  records it in the installed manifest (`verify-installed` reports `files=2`),
  and preserves permissions; `tests/linux_convert.py` PASS.

## Multi-agent expansion round 4 (2026-12-19)

- Media Player M3U/M3U8 playlist (`usr/fxplayer.c`): loads playlists relative
  to the playlist file, filters supported audio extensions, keeps full paths
  and basenames, caps at 32 tracks/64KB, preserves repeat/shuffle/auto-advance
  and folder scanning.  Logs `FXPLAYER PLAYLIST path=... tracks=...`.  Gate
  `tests/player_m3u.py` PASS (tracks=2 switch=1).
- PDF text export (`usr/fxpdf.c`): `e` extracts page text (literal/hex strings)
  to `/home/root/Document.txt` with page separators, 8KB/page and 256KB total
  caps, logs `FXPDF TEXT path=... pages=... bytes=...`.  Gate
  `tests/pdf_export.py` PASS (file=1 text=1).
- Files filename filter (`usr/desktop.c`): `/` opens live case-insensitive
  filename filtering in the Files panel with visible-index mapping so
  selection/open/rename/delete/paste stay on actual entries; footer overlay
  shows filter/visible/total, Esc clears.  Gate `tests/desktop_files_search.py`
  PASS (filter=1 close=1).

## Multi-agent expansion round 5 (2026-12-19)

- SVG image decoding (`usr/lib/svg_impl.c` + `usr/lib/image.c`): NanoSVG
  parser/rasterizer integrated into the shared image loader (512KB input cap,
  4096px/pixel caps, alpha blended over white); Photos lists/opens `.svg`,
  desktop associates `.svg` to `fxview`, browser `<img>` uses the same loader.
  Fixture `assets/svg-demo.svg` → `/home/root/Pictures/Freax-Logo.svg`. Gates
  `tests/photo_svg.py` PASS (viewer=1 browser=1).
- HTTP gzip/deflate decoding (`usr/lib/http_encoding.c` + `usr/fxbrowser.c`):
  handles `Content-Encoding` after dechunking for pages and images, logs
  `FXBROWSER ENCODING ...`; `tests/browser_gzip.py` PASS and all browser
  regressions PASS.
- Native libm for fxposix (`compat/fxposix/include/math.h`,
  `usr/lib/fxposix_math.c`, `tools/build_fxposix.py`): 35 double functions +
  35 float wrappers compiled into `/data/fxposix.o`, so source packages using
  `<math.h>` compile/link to the Freax ABI.  `tests/linux_math.py` PASS
  (`math=1 link=1`), `tests/linux_convert.py` regression PASS.
- GPU drivers (`drivers/gpu/`): PCI display-device enumeration and family
  tables in the FREAX GPU source tree `drivers/gpu/freax-gpu/`. `vmware_svga.c` is a native SVGA-II /
  VirtualBox VMSVGA framebuffer + FIFO driver: PCI `15ad:0405`, BAR0 I/O
  registers, BAR1 VRAM mapped write-combining via PAT (`cpu_pat_enable_wc`,
  `paging_map_mmio_wc`), BAR2 FIFO ring, native 32bpp XRGB mode readback,
  firmware framebuffer copy, `console_adopt_fb` handover, per-blit
  `SVGA_CMD_UPDATE` damage through FIFO, `/proc/gpu` ready/accel fields and
  System Information GPU lines. `tests/gpu_svga.py` PASS on QEMU
  `-vga vmware` (`ready=1 framebuffer=1 desktop=1 wc=1 fifo=1`) and the final
  image was verified headless in VirtualBox 7.2 with VMSVGA (desktop, Files
  and Minecraft 26.1 loading render through SVGA VRAM; evidence
  `artifacts/gpu-svga/`). `tests/gpu_probe.py` PASS for the existing VirtIO
  GPU control-plane probe (`virtio-gpu` remains `GET_DISPLAY_INFO` only;
  GBOBJECTS/SVGA3D, Intel/AMD/NVIDIA and VirGL backends are vendored but not
  ported; OpenGL still llvmpipe, so no 60fps/hardware-3D claim).

## Multi-agent expansion round 6 (2026-12-19)

- New native app `usr/fxarchive.c` (Archive Manager, `/bin/fxarchive`): Fluent
  900x620 window, tar header parser (checksum/ustar prefix/octal sizes, 64
  entries/8MB cap), file/folder list with keyboard/mouse selection, Extract
  All (`e`) to `/home/root/Downloads/<basename>/` with path sanitization and
  8MB output cap; desktop launcher entry and `.tar` association. Fixture
  `assets/archive-demo.tar` → `/home/root/Demo.tar`. Gate `tests/fxarchive.py`
  PASS (entries=2 extract=1).
- fxposix pthread support: `compat/fxposix/include/pthread.h` maps the
  pthread API to native fxthread types/functions; `fxthread.c` is combined into
  `/data/fxposix.o` via `tools/build_fxposix.py` with the math objects. Limit:
  no TLS/cancellation/robust attrs, 16 key slots, 64KiB default stack. Gate
  `tests/linux_pthread.py` PASS (mutex=1 threads=1).
- PDF page rotation (`usr/fxpdf.c`): `r` cycles view rotation 0/90/180/270 with
  1:1 rotated blit; fit/zoom uses rotated dimensions, cache invalidates on
  rotation; logs `FXPDF ROTATE deg=... page=...`. Gate `tests/pdf_rotate.py`
  PASS; pdf_search/pdf_export regressions PASS.

## Files UI redesign and optional hardware drivers (2026-12-19)

- Files panel (`usr/desktop.c`): Windows 11 Fluent command bar with six icon
  actions, clickable breadcrumb path, left navigation pane (This PC/Home/
  Desktop/Documents/Downloads/Pictures/Music/Projects/FAT), details columns
  (Name/Type/Size/Modified), alternating row hover/selection with accent bar,
  filter footer retained; keyboard/mouse actions and existing logs preserved.
  Gates `tests/desktop_files_ui.py`, `tests/desktop_files.py`,
  `tests/desktop_files_search.py` PASS.
- VMMouse (`drivers/input/vmmouse.c`): optional hypervisor/backdoor probe,
  absolute pointer packets converted to existing mouse deltas, PS/2 fallback
  preserved, `/proc/vmmouse` status. `tests/vmmouse.py` PASS.
- VirtIO RNG (`drivers/misc/virtio_rng.c`): optional modern/legacy PCI probe,
  queue-0 512-byte random request, `virtio_rng_bytes()` API and `/proc/rng`
  status; absent device skips cleanly. `tests/virtio_rng.py` PASS.
- Physical boot path remains independent of these optional VM devices; real
  hardware HCL still unverified (0/3 honest).

## UI polish and SB16 (2026-12-19)

- Calculator (`usr/fxcalc.c`): Windows 11 Fluent 420x580 UI with white display
  card, 4x5 rounded button grid, mouse hover/press/submit + keyboard, adaptive
  long-number display, fixed multi-digit fixed-point parsing bug; existing
  overflow/error behavior preserved. `tests/fxcalc_ui.py` and
  `tests/fxcalc_overflow.py` PASS.
- Paint (`usr/fxpaint.c`): Fluent 920x700 UI with command bar tool icons
  (Pen/Line/Rect/Ellipse/Eraser), 12-swatch palette with accent selection
  ring, white canvas card, status bar, New/Save; pen release now finalizes the
  last segment. Also fixed `usr/fx11d.c` dropping zero-delta mouse release
  events. `tests/fxpaint_ui.py` PASS.
- SB16 (`drivers/audio/sb16.c`): ISA probe 0x220/0x240/0x260/0x210, DSP 4.x
  reset/version, mixer IRQ/DMA discovery, 8237 slave DMA, 16-bit stereo IRQ
  playback with linear resampling fallback and `/proc/sb16`. Optional driver,
  absent hardware skips cleanly. `tests/sb16.py` PASS (probe=1 play=1).
