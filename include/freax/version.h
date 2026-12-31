#ifndef FREAX_VERSION_H
#define FREAX_VERSION_H

#define FREAX_VERSION_MAJOR 1
#define FREAX_VERSION_MINOR 0
#define FREAX_VERSION_PATCH 0

#define FREAX_VERSION_STRING "1.0.0"
#define FREAX_VERSION_TAG    "freax-kernel-v1.0.0"
#define FREAX_BOOT_TAG       "freax-bootloader-v0.3.23"

#define FREAX_ABI_VERSION    1
#define FREAX_NAME           "Freax"
#define FREAX_AUTHOR         "Freax Team / HGSpace Studio"

const char *freax_build_date(void);
const char *freax_build_time(void);
const char *freax_build_commit(void);

#endif
