#include <freax/x25519.h>
#include <freax/string.h>

typedef struct {
    unsigned long v[5];
} fe;

static void fe_0(fe *r)
{
    memset(r, 0, sizeof(*r));
}

static void fe_1(fe *r)
{
    fe_0(r);
    r->v[0] = 1;
}

static void fe_add(fe *r, const fe *a, const fe *b)
{
    for (unsigned int i = 0; i < 5; i++)
        r->v[i] = a->v[i] + b->v[i];
}

static void fe_sub(fe *r, const fe *a, const fe *b)
{
    r->v[0] = a->v[0] + 0xfffffffffffdaull - b->v[0];
    r->v[1] = a->v[1] + 0xffffffffffffeull - b->v[1];
    r->v[2] = a->v[2] + 0xffffffffffffeull - b->v[2];
    r->v[3] = a->v[3] + 0xffffffffffffeull - b->v[3];
    r->v[4] = a->v[4] + 0xffffffffffffeull - b->v[4];
}

static void fe_carry(fe *r)
{
    for (unsigned int i = 0; i < 4; i++) {
        r->v[i + 1] += r->v[i] >> 51;
        r->v[i] &= 0x7ffffffffffffull;
    }
    r->v[0] += 19 * (r->v[4] >> 51);
    r->v[4] &= 0x7ffffffffffffull;
    r->v[1] += r->v[0] >> 51;
    r->v[0] &= 0x7ffffffffffffull;
}

static void fe_mul(fe *r, const fe *a, const fe *b)
{
    unsigned __int128 t[5] = { 0 };
    unsigned long a0 = a->v[0], a1 = a->v[1], a2 = a->v[2], a3 = a->v[3],
                  a4 = a->v[4];
    unsigned long b0 = b->v[0], b1 = b->v[1], b2 = b->v[2], b3 = b->v[3],
                  b4 = b->v[4];

    t[0] = (unsigned __int128)a0 * b0 + 19ull * ((unsigned __int128)a1 * b4 +
           (unsigned __int128)a2 * b3 + (unsigned __int128)a3 * b2 +
           (unsigned __int128)a4 * b1);
    t[1] = (unsigned __int128)a0 * b1 + (unsigned __int128)a1 * b0 +
           19ull * ((unsigned __int128)a2 * b4 + (unsigned __int128)a3 * b3 +
                    (unsigned __int128)a4 * b2);
    t[2] = (unsigned __int128)a0 * b2 + (unsigned __int128)a1 * b1 +
           (unsigned __int128)a2 * b0 + 19ull * ((unsigned __int128)a3 * b4 +
           (unsigned __int128)a4 * b3);
    t[3] = (unsigned __int128)a0 * b3 + (unsigned __int128)a1 * b2 +
           (unsigned __int128)a2 * b1 + (unsigned __int128)a3 * b0 +
           19ull * (unsigned __int128)a4 * b4;
    t[4] = (unsigned __int128)a0 * b4 + (unsigned __int128)a1 * b3 +
           (unsigned __int128)a2 * b2 + (unsigned __int128)a3 * b1 +
           (unsigned __int128)a4 * b0;
    for (unsigned int i = 0; i < 5; i++) {
        unsigned __int128 carry = t[i] >> 51;

        r->v[i] = (unsigned long)(t[i] & 0x7ffffffffffffull);
        if (i < 4)
            t[i + 1] += carry;
        else
            r->v[0] += 19 * (unsigned long)carry;
    }
    fe_carry(r);
}

static void fe_sq(fe *r, const fe *a)
{
    fe_mul(r, a, a);
}

static void fe_mul_small(fe *r, const fe *a, unsigned long n)
{
    unsigned __int128 carry = 0;

    for (unsigned int i = 0; i < 5; i++) {
        unsigned __int128 v = (unsigned __int128)a->v[i] * n + carry;

        r->v[i] = (unsigned long)(v & 0x7ffffffffffffull);
        carry = v >> 51;
    }
    r->v[0] += 19 * (unsigned long)carry;
    fe_carry(r);
}

static void fe_invert(fe *r, const fe *a)
{
    static const unsigned char exp[32] = {
        0xeb, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f,
    };
    fe res;

    fe_1(&res);
    for (int pos = 254; pos >= 0; pos--) {
        fe_sq(&res, &res);
        if ((exp[pos / 8] >> (pos & 7)) & 1)
            fe_mul(&res, &res, a);
    }
    *r = res;
}

static void fe_cswap(fe *a, fe *b, unsigned long swap)
{
    unsigned long mask = 0 - swap;

    for (unsigned int i = 0; i < 5; i++) {
        unsigned long t = mask & (a->v[i] ^ b->v[i]);

        a->v[i] ^= t;
        b->v[i] ^= t;
    }
}

static void fe_frombytes(fe *r, const unsigned char s[32])
{
    r->v[0] = (unsigned long)s[0] | ((unsigned long)s[1] << 8) |
              ((unsigned long)s[2] << 16) | ((unsigned long)s[3] << 24) |
              ((unsigned long)s[4] << 32) | ((unsigned long)s[5] << 40) |
              ((unsigned long)(s[6] & 7) << 48);
    r->v[1] = ((unsigned long)s[6] >> 3) | ((unsigned long)s[7] << 5) |
              ((unsigned long)s[8] << 13) | ((unsigned long)s[9] << 21) |
              ((unsigned long)s[10] << 29) | ((unsigned long)s[11] << 37) |
              ((unsigned long)(s[12] & 0x3f) << 45);
    r->v[2] = ((unsigned long)s[12] >> 6) | ((unsigned long)s[13] << 2) |
              ((unsigned long)s[14] << 10) | ((unsigned long)s[15] << 18) |
              ((unsigned long)s[16] << 26) | ((unsigned long)s[17] << 34) |
              ((unsigned long)s[18] << 42) | ((unsigned long)(s[19] & 1) << 50);
    r->v[3] = ((unsigned long)s[19] >> 1) | ((unsigned long)s[20] << 7) |
              ((unsigned long)s[21] << 15) | ((unsigned long)s[22] << 23) |
              ((unsigned long)s[23] << 31) | ((unsigned long)s[24] << 39) |
              ((unsigned long)(s[25] & 0x0f) << 47);
    r->v[4] = ((unsigned long)s[25] >> 4) | ((unsigned long)s[26] << 4) |
              ((unsigned long)s[27] << 12) | ((unsigned long)s[28] << 20) |
              ((unsigned long)s[29] << 28) | ((unsigned long)s[30] << 36) |
              ((unsigned long)(s[31] & 0x7f) << 44);
}

static void fe_tobytes(unsigned char s[32], const fe *a)
{
    fe t = *a;
    unsigned long q;

    fe_carry(&t);
    fe_carry(&t);
    q = 19 * (t.v[4] >> 51);
    t.v[0] += q;
    fe_carry(&t);
    t.v[4] &= 0x7ffffffffffffull;
    s[0] = (unsigned char)t.v[0];
    s[1] = (unsigned char)(t.v[0] >> 8);
    s[2] = (unsigned char)(t.v[0] >> 16);
    s[3] = (unsigned char)(t.v[0] >> 24);
    s[4] = (unsigned char)(t.v[0] >> 32);
    s[5] = (unsigned char)(t.v[0] >> 40);
    s[6] = (unsigned char)((t.v[0] >> 48) | (t.v[1] << 3));
    s[7] = (unsigned char)(t.v[1] >> 5);
    s[8] = (unsigned char)(t.v[1] >> 13);
    s[9] = (unsigned char)(t.v[1] >> 21);
    s[10] = (unsigned char)(t.v[1] >> 29);
    s[11] = (unsigned char)(t.v[1] >> 37);
    s[12] = (unsigned char)((t.v[1] >> 45) | (t.v[2] << 6));
    s[13] = (unsigned char)(t.v[2] >> 2);
    s[14] = (unsigned char)(t.v[2] >> 10);
    s[15] = (unsigned char)(t.v[2] >> 18);
    s[16] = (unsigned char)(t.v[2] >> 26);
    s[17] = (unsigned char)(t.v[2] >> 34);
    s[18] = (unsigned char)(t.v[2] >> 42);
    s[19] = (unsigned char)((t.v[2] >> 50) | (t.v[3] << 1));
    s[20] = (unsigned char)(t.v[3] >> 7);
    s[21] = (unsigned char)(t.v[3] >> 15);
    s[22] = (unsigned char)(t.v[3] >> 23);
    s[23] = (unsigned char)(t.v[3] >> 31);
    s[24] = (unsigned char)(t.v[3] >> 39);
    s[25] = (unsigned char)((t.v[3] >> 47) | (t.v[4] << 4));
    s[26] = (unsigned char)(t.v[4] >> 4);
    s[27] = (unsigned char)(t.v[4] >> 12);
    s[28] = (unsigned char)(t.v[4] >> 20);
    s[29] = (unsigned char)(t.v[4] >> 28);
    s[30] = (unsigned char)(t.v[4] >> 36);
    s[31] = (unsigned char)(t.v[4] >> 44);
}

void x25519(unsigned char out[32], const unsigned char scalar[32],
            const unsigned char point[32])
{
    unsigned char k[32];
    fe x1, x2, z2, x3, z3, a, aa, b, bb, e, c, d, da, cb, t;
    unsigned long swap = 0;

    memcpy(k, scalar, 32);
    k[0] &= 248;
    k[31] &= 127;
    k[31] |= 64;
    fe_frombytes(&x1, point);
    fe_1(&x2);
    fe_0(&z2);
    x3 = x1;
    fe_1(&z3);
    for (int pos = 254; pos >= 0; pos--) {
        unsigned long bit = (k[pos / 8] >> (pos & 7)) & 1;

        swap ^= bit;
        fe_cswap(&x2, &x3, swap);
        fe_cswap(&z2, &z3, swap);
        swap = bit;
        fe_add(&a, &x2, &z2);
        fe_sq(&aa, &a);
        fe_sub(&b, &x2, &z2);
        fe_sq(&bb, &b);
        fe_sub(&e, &aa, &bb);
        fe_add(&c, &x3, &z3);
        fe_sub(&d, &x3, &z3);
        fe_mul(&da, &d, &a);
        fe_mul(&cb, &c, &b);
        fe_add(&t, &da, &cb);
        fe_sq(&x3, &t);
        fe_sub(&t, &da, &cb);
        fe_sq(&t, &t);
        fe_mul(&z3, &x1, &t);
        fe_mul(&x2, &aa, &bb);
        fe_mul_small(&t, &e, 121665);
        fe_add(&t, &aa, &t);
        fe_mul(&z2, &e, &t);
    }
    fe_cswap(&x2, &x3, swap);
    fe_cswap(&z2, &z3, swap);
    fe_invert(&z2, &z2);
    fe_mul(&x2, &x2, &z2);
    fe_tobytes(out, &x2);
}

void x25519_base(unsigned char out[32], const unsigned char scalar[32])
{
    static const unsigned char base[32] = { 9 };

    x25519(out, scalar, base);
}
