#ifndef FREAX_MBEDTLS_CONSTANT_TIME_H
#define FREAX_MBEDTLS_CONSTANT_TIME_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
int mbedtls_ct_memcmp(const void *a, const void *b, size_t n);
#ifdef __cplusplus
}
#endif
#endif
