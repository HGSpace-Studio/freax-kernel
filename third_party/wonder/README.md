# Wonder browser engine (NetSurf Hubbub stack)

Vendored for Freax Wonder Browser under the MIT licence:

- `libhubbub` - HTML5 tokeniser/treebuilder parser, from servo/libhubbub
  (NetSurf project), https://github.com/servo/libhubbub
- `libparserutils` - parser input/charset utilities, from
  servo/libparserutils, https://github.com/servo/libparserutils
- `libwapcaplet` - string interning, from netsurf-browser/libwapcaplet,
  https://github.com/netsurf-browser/libwapcaplet

Local changes: `src/charset/aliases.inc` and `src/tokeniser/entities.inc` were
generated with the upstream perl scripts; the HTML `dir` tag enum was renamed
`HUBBUB_DIR` to avoid colliding with the Freax libc `DIR` typedef.  The parser
is compiled with `WITHOUT_ICONV_FILTER`.

Each subdirectory retains its upstream `COPYING` file.
