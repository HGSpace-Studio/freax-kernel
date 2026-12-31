#ifndef FREAX_MBEDTLS_PLATFORM_UTIL_H
#define FREAX_MBEDTLS_PLATFORM_UTIL_H
#include <stddef.h>
void mbedtls_platform_zeroize(void *buf, size_t len);
#endif
