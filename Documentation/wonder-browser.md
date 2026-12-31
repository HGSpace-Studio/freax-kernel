# Wonder Browser

Wonder is Freax's built-in browser (`/bin/wonder`, source `usr/fxbrowser.c`).
It uses the open-source NetSurf Hubbub HTML5 tokeniser/parser stack vendored
under `third_party/wonder/` (MIT licence, see `third_party/wonder/README.md`).

Features:
- HTTP/1.1 and TLS 1.2 client (DNS, redirects, cookies, chunked responses,
  CA bundle at `/etc/freax/ca.bundle`).  TLS 1.2 supports ECDHE with X25519
  or P-256, AES-128-GCM (ECDHE-RSA and ECDHE-ECDSA), Extended Master Secret,
  RSA PKCS#1 certificates up to 4096-bit, ECDSA P-256/P-384 certificate
  chains (SHA-256/SHA-384), wildcard SANs and cross-signed roots.
  Verified live against `www.baidu.com`, `www.bing.com` (redirects to
  `cn.bing.com`) and `www.hgspace.work`.
- Address bar accepts `http://`/`https://` URLs, bare domains (HTTPS
  fallback) or search terms (Mojeek, independent non-Google index).
- HTML5 tokenisation with entity decoding, script/style/noscript/svg
  stripping, block-tag layout, `<img alt>` text and link collection.
- Windows 11 Edge-style Fluent chrome: 3 tabs with title/favicon/close/new-tab
  button, Back/Forward/Refresh/Home toolbar, address bar, Star bookmarks bar
  persisted at `/home/root/.config/browser_bookmarks`, status bar.
- Per-tab navigation history (up to 24 entries) with back/forward buttons and
  keyboard `z`/`x` shortcuts when the page is focused; `s` toggles bookmark,
  `n` opens a new `about:blank` tab.
- Link list appended to the page; press `Tab` to move focus to the page and
  `1`-`9` to open the numbered link. Arrow keys scroll, Esc close.
- Scrollbar drawn with the FXUI framework.
- Verified by `tests/browser_ui.py` (tabs, back/forward, bookmarks file
  persistence) plus existing HTTP/HTTPS/real-site gates.

Current limits: no CSS layout engine, no JavaScript execution, no image
decoding.  TLS is limited to TLS 1.2 with the two AES-128-GCM ECDHE suites
above (no TLS 1.3, no AES-256/SHA-384 cipher suites and no client
certificates).

## Verification

- `python3 tests/browser_http.py` and `python3 tests/browser_https.py`
  (local HTTP/TLS fixtures, part of `tests/ui_gate.sh`).
- `python3 tests/tls_sites.py` exercises the native TLS/HTTP client against
  `www.baidu.com`, `www.bing.com` and `www.hgspace.work` over QEMU user-net.
- `python3 tests/browser_sites.py` opens Wonder on the same three sites and
  requires `FXBROWSER LOADED status=200` on the final URL (Bing redirects to
  `https://cn.bing.com/`).

TLS implementation units: `usr/lib/tls_client.c` (record/handshake state
machine, EMS, X25519 and P-256 ECDHE), `usr/lib/der.c` (X.509/DER, RSA
PKCS#1 2048/4096-bit, ECDSA P-256/P-384, SHA-384, curve arithmetic),
`usr/lib/dns_client.c` (A records, 2 KiB replies).

## Embedded images (2026-12-19)

Wonder now parses `<img src>` references (up to 4 per page), resolves relative
URLs against the page host, fetches each resource over the existing HTTP/TLS
client (including chunked responses), decodes PNG/JPEG/BMP/PPM with the native
image loader (`usr/lib/image.c` + stb_image) and renders the first image in a
scaled Fluent strip above the page text.  Images are freed on navigation and
tab close.  CSS layout/background images and lazy loading are not implemented
yet.  Gate: `tests/browser_images.py` serves a local 64x48 PNG page and verifies
`FXBROWSER IMAGE src=/pic.png width=64 height=48`, screenshot pixels and clean
app shutdown.  `tests/browser_links.py` verifies real `<title>`, mapped link
lines, mouse click navigation to `/next`, find bar (`FXBROWSER FIND
query=nav line=...`), Esc close and titlebar close.  `tests/browser_save.py`
verifies saving a page and reading the saved marker back through the guest
filesystem.

## Basic CSS colors (2026-12-19)

Wonder parses bounded CSS declarations from `<style>` blocks, inline
`style="..."` attributes, and `<body bgcolor/text>`: supports
`background`/`background-color`/`color` with `#rgb`, `#rrggbb` and named
colors for `body`/`html`/`*` and link `a` rules.  Viewport background, normal
text and link-line colors are applied at draw time and logged as
`FXBROWSER STYLE bg=... fg=... link=...`; later `bgcolor`/`text` attributes
override earlier CSS.  No cascade/inheritance, descendant selectors, `rgb()`,
CSS variables, layout or scripts yet.  Gate: `tests/browser_style.py`.

## gzip/deflate HTTP encoding and SVG images (2026-12-19)

Wonder sends `Accept-Encoding: gzip, deflate` and decodes final HTTP 200
bodies with `Content-Encoding: gzip`/`x-gzip`/`deflate` (after dechunking)
through `usr/lib/http_encoding.c`, bounded to `BODY_MAX`, logging
`FXBROWSER ENCODING <enc> in=... out=...` or `... FAIL`.  SVG images are
decoded by `usr/lib/svg_impl.c` (NanoSVG) via `image_load_memory`, so
`<img src="*.svg">` and the Photos viewer render vector SVGs to RGBA blended
over white (caps: 512KB source, 4096px, 4096*4096 pixels; no SVG text/CSS/
scripts/filters).  Gates: `tests/browser_gzip.py`, `tests/photo_svg.py`.
