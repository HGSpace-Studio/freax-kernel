#ifndef FREAX_MBEDTLS_PKCS5_H
#define FREAX_MBEDTLS_PKCS5_H
#include <stddef.h>
#include <stdint.h>
#include "md.h"
int mbedtls_pkcs5_pbkdf2_hmac_ext(mbedtls_md_type_t md_type,
                                  const unsigned char *password, size_t plen,
                                  const unsigned char *salt, size_t slen,
                                  uint32_t iteration_count,
                                  size_t key_length, unsigned char *output);
#endif
