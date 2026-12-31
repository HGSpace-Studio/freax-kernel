/* Minimal freestanding <features.h> shim for the musl math sources.
 * musl marks internal math helpers with the `hidden` visibility attribute;
 * build_fxposix.py also defines hidden on the compiler command line. */
#ifndef FX_MUSL_COMPAT_FEATURES_H
#define FX_MUSL_COMPAT_FEATURES_H

#ifndef hidden
#define hidden __attribute__((__visibility__("hidden")))
#endif

#endif
