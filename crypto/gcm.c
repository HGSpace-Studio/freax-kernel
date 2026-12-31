#include <freax/aes.h>
#include <freax/string.h>

static void gf_shift_right(unsigned char v[16])
{
    unsigned char carry = 0;

    for (int i = 0; i < 16; i++) {
        unsigned char next = (unsigned char)(v[i] & 1);

        v[i] = (unsigned char)((v[i] >> 1) | (carry << 7));
        carry = next;
    }
}

static void gf_mul(unsigned char x[16], const unsigned char h[16])
{
    unsigned char z[16];
    unsigned char v[16];

    memset(z, 0, sizeof(z));
    memcpy(v, h, sizeof(v));
    for (unsigned int bit = 0; bit < 128; bit++) {
        if (x[bit / 8] & (0x80 >> (bit % 8))) {
            for (unsigned int i = 0; i < 16; i++)
                z[i] ^= v[i];
        }
        if (v[15] & 1) {
            gf_shift_right(v);
            v[0] ^= 0xe1;
        } else {
            gf_shift_right(v);
        }
    }
    memcpy(x, z, sizeof(z));
}

static void ghash_block(unsigned char y[16], const unsigned char h[16],
                        const unsigned char block[16])
{
    unsigned char x[16];

    for (unsigned int i = 0; i < 16; i++)
        x[i] = (unsigned char)(y[i] ^ block[i]);
    gf_mul(x, h);
    memcpy(y, x, sizeof(x));
}

static void ghash_data(unsigned char y[16], const unsigned char h[16],
                       const unsigned char *data, unsigned long len)
{
    unsigned char block[16];

    while (len >= 16) {
        ghash_block(y, h, data);
        data += 16;
        len -= 16;
    }
    if (len) {
        memset(block, 0, sizeof(block));
        memcpy(block, data, len);
        ghash_block(y, h, block);
    }
}

static void length_block(unsigned char out[16], unsigned long aad_len,
                         unsigned long len)
{
    unsigned long long aad_bits = (unsigned long long)aad_len * 8;
    unsigned long long len_bits = (unsigned long long)len * 8;

    memset(out, 0, 16);
    for (unsigned int i = 0; i < 8; i++) {
        out[7 - i] = (unsigned char)(aad_bits >> (i * 8));
        out[15 - i] = (unsigned char)(len_bits >> (i * 8));
    }
}

static void ctr_inc32(unsigned char ctr[16])
{
    for (int i = 15; i >= 12; i--) {
        if (++ctr[i])
            break;
    }
}

static void ctrl_crypt(const struct aes128_ctx *aes, unsigned char ctr[16],
                       const unsigned char *in, unsigned char *out,
                       unsigned long len)
{
    unsigned char stream[16];

    while (len) {
        unsigned long n = len < 16 ? len : 16;

        aes128_encrypt(aes, ctr, stream);
        for (unsigned long i = 0; i < n; i++)
            out[i] = (unsigned char)(in[i] ^ stream[i]);
        in += n;
        out += n;
        len -= n;
        ctr_inc32(ctr);
    }
}

static void gcm_tag(const unsigned char key[16], const unsigned char iv[12],
                    const unsigned char *aad, unsigned long aad_len,
                    const unsigned char *ct, unsigned long len,
                    unsigned char tag[16])
{
    struct aes128_ctx aes;
    unsigned char h[16];
    unsigned char y[16];
    unsigned char j0[16];
    unsigned char ek[16];
    unsigned char lens[16];

    memset(h, 0, sizeof(h));
    aes128_init(&aes, key);
    aes128_encrypt(&aes, h, h);
    memset(y, 0, sizeof(y));
    ghash_data(y, h, aad, aad_len);
    ghash_data(y, h, ct, len);
    length_block(lens, aad_len, len);
    ghash_block(y, h, lens);
    memcpy(j0, iv, 12);
    j0[12] = 0;
    j0[13] = 0;
    j0[14] = 0;
    j0[15] = 1;
    aes128_encrypt(&aes, j0, ek);
    for (unsigned int i = 0; i < 16; i++)
        tag[i] = (unsigned char)(y[i] ^ ek[i]);
}

void aes128_gcm_encrypt(const unsigned char key[16], const unsigned char iv[12],
                        const unsigned char *aad, unsigned long aad_len,
                        const unsigned char *in, unsigned long len,
                        unsigned char *out, unsigned char tag[16])
{
    struct aes128_ctx aes;
    unsigned char ctr[16];

    aes128_init(&aes, key);
    memcpy(ctr, iv, 12);
    ctr[12] = 0;
    ctr[13] = 0;
    ctr[14] = 0;
    ctr[15] = 1;
    ctr_inc32(ctr);
    ctrl_crypt(&aes, ctr, in, out, len);
    gcm_tag(key, iv, aad, aad_len, out, len, tag);
}

int aes128_gcm_decrypt(const unsigned char key[16], const unsigned char iv[12],
                       const unsigned char *aad, unsigned long aad_len,
                       const unsigned char *in, unsigned long len,
                       unsigned char *out, const unsigned char tag[16])
{
    unsigned char want[16];
    unsigned char diff = 0;

    gcm_tag(key, iv, aad, aad_len, in, len, want);
    for (unsigned int i = 0; i < 16; i++)
        diff |= (unsigned char)(want[i] ^ tag[i]);
    if (diff)
        return -1;
    {
        struct aes128_ctx aes;
        unsigned char ctr[16];

        aes128_init(&aes, key);
        memcpy(ctr, iv, 12);
        ctr[12] = 0;
        ctr[13] = 0;
        ctr[14] = 0;
        ctr[15] = 1;
        ctr_inc32(ctr);
        ctrl_crypt(&aes, ctr, in, out, len);
    }
    return 0;
}
