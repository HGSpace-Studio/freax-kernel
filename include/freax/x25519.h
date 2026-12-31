#ifndef FREAX_X25519_H
#define FREAX_X25519_H

void x25519(unsigned char out[32], const unsigned char scalar[32],
            const unsigned char point[32]);
void x25519_base(unsigned char out[32], const unsigned char scalar[32]);

#endif
