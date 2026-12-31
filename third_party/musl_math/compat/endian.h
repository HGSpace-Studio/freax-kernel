/* Minimal freestanding <endian.h> shim for the musl math sources.
 * The Freax target is x86_64 (little-endian). */
#ifndef FX_MUSL_COMPAT_ENDIAN_H
#define FX_MUSL_COMPAT_ENDIAN_H

#ifndef __LITTLE_ENDIAN
#define __LITTLE_ENDIAN 1234
#endif
#ifndef __BIG_ENDIAN
#define __BIG_ENDIAN 4321
#endif
#ifndef __BYTE_ORDER
#define __BYTE_ORDER __LITTLE_ENDIAN
#endif

#endif
