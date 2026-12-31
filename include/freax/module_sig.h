#ifndef FREAX_MODULE_SIG_H
#define FREAX_MODULE_SIG_H

#include <freax/types.h>
#include <uapi/freax/module_signature.h>

void module_sha384(const u8 *data, usize len, u8 digest[48]);
bool module_ecdsa_verify_digest(const u8 digest[48], const u8 public_key[96],
                                const u8 signature[96]);
bool module_verify_signature(const u8 *image, usize len, const char *name,
                             const char **reason);

#endif
