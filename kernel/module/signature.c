#include <freax/module_sig.h>
#include <freax/module.h>
#include <freax/string.h>
#include <freax/version.h>
#include <generated/module_pubkey.h>
#include <generated/sha512_k.h>

/* Big-endian SHA-384, per FIPS 180-4. No allocation or floating point. */
static u64 load64(const u8 *p)
{
    u64 v = 0;
    for (unsigned i = 0; i < 8; i++)
        v = (v << 8) | p[i];
    return v;
}

static void store64(u8 *p, u64 v)
{
    for (unsigned i = 0; i < 8; i++)
        p[i] = (u8)(v >> (56 - i * 8));
}

static u64 rotate(u64 v, unsigned shift)
{
    return (v >> shift) | (v << (64 - shift));
}

static void sha_block(u64 state[8], const u8 block[128])
{
    u64 w[80], a, b, c, d, e, f, g, h;
    for (unsigned i = 0; i < 16; i++)
        w[i] = load64(block + i * 8);
    for (unsigned i = 16; i < 80; i++) {
        u64 s0 = rotate(w[i - 15], 1) ^ rotate(w[i - 15], 8) ^ (w[i - 15] >> 7);
        u64 s1 = rotate(w[i - 2], 19) ^ rotate(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = state[0]; b = state[1]; c = state[2]; d = state[3];
    e = state[4]; f = state[5]; g = state[6]; h = state[7];
    for (unsigned i = 0; i < 80; i++) {
        u64 s1 = rotate(e, 14) ^ rotate(e, 18) ^ rotate(e, 41);
        u64 s0 = rotate(a, 28) ^ rotate(a, 34) ^ rotate(a, 39);
        u64 t1 = h + s1 + ((e & f) ^ (~e & g)) + sha512_k[i] + w[i];
        u64 t2 = s0 + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

struct sha384_ctx {
    u64 state[8];
    u8 block[128];
    usize fill;
    u64 total;
};

static void sha384_init(struct sha384_ctx *ctx)
{
    static const u64 initial[8] = {
        0xcbbb9d5dc1059ed8ULL, 0x629a292a367cd507ULL,
        0x9159015a3070dd17ULL, 0x152fecd8f70e5939ULL,
        0x67332667ffc00b31ULL, 0x8eb44a8768581511ULL,
        0xdb0c2e0d64f98fa7ULL, 0x47b5481dbefa4fa4ULL
    };
    memcpy(ctx->state, initial, sizeof(initial));
    ctx->fill = 0;
    ctx->total = 0;
}

static void sha384_update(struct sha384_ctx *ctx, const u8 *data, usize len)
{
    ctx->total += len;
    while (len) {
        usize count = sizeof(ctx->block) - ctx->fill;
        if (count > len) count = len;
        memcpy(ctx->block + ctx->fill, data, count);
        ctx->fill += count;
        data += count;
        len -= count;
        if (ctx->fill == sizeof(ctx->block)) {
            sha_block(ctx->state, ctx->block);
            ctx->fill = 0;
        }
    }
}

static void sha384_final(struct sha384_ctx *ctx, u8 digest[48])
{
    ctx->block[ctx->fill++] = 0x80;
    if (ctx->fill > 112) {
        memset(ctx->block + ctx->fill, 0, sizeof(ctx->block) - ctx->fill);
        sha_block(ctx->state, ctx->block);
        ctx->fill = 0;
    }
    memset(ctx->block + ctx->fill, 0, sizeof(ctx->block) - ctx->fill);
    store64(ctx->block + 120, ctx->total * 8);
    sha_block(ctx->state, ctx->block);
    for (unsigned i = 0; i < 6; i++)
        store64(digest + 8 * i, ctx->state[i]);
}

void module_sha384(const u8 *data, usize len, u8 digest[48])
{
    struct sha384_ctx ctx;
    sha384_init(&ctx);
    sha384_update(&ctx, data, len);
    sha384_final(&ctx, digest);
}

/* Little-endian 6-limb arithmetic, Montgomery form for P-384 and its order. */
typedef struct { u64 v[6]; } bigint;
struct modulus { bigint m, r2; u64 inv; };
typedef struct { bigint x, y, z; } point;

static const u8 prime_bytes[48] = {
    0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
    0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
    0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xfe,0xff,0xff,0xff,0xff,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xff,0xff,0xff,0xff
};
static const u8 order_bytes[48] = {
    0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
    0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
    0xc7,0x63,0x4d,0x81,0xf4,0x37,0x2d,0xdf,0x58,0x1a,0x0d,0xb2,
    0x48,0xb0,0xa7,0x7a,0xec,0xec,0x19,0x6a,0xcc,0xc5,0x29,0x73
};
static const u8 gx_bytes[48] = {
    0xaa,0x87,0xca,0x22,0xbe,0x8b,0x05,0x37,0x8e,0xb1,0xc7,0x1e,
    0xf3,0x20,0xad,0x74,0x6e,0x1d,0x3b,0x62,0x8b,0xa7,0x9b,0x98,
    0x59,0xf7,0x41,0xe0,0x82,0x54,0x2a,0x38,0x55,0x02,0xf2,0x5d,
    0xbf,0x55,0x29,0x6c,0x3a,0x54,0x5e,0x38,0x72,0x76,0x0a,0xb7
};
static const u8 gy_bytes[48] = {
    0x36,0x17,0xde,0x4a,0x96,0x26,0x2c,0x6f,0x5d,0x9e,0x98,0xbf,
    0x92,0x92,0xdc,0x29,0xf8,0xf4,0x1d,0xbd,0x28,0x9a,0x14,0x7c,
    0xe9,0xda,0x31,0x13,0xb5,0xf0,0xb8,0xc0,0x0a,0x60,0xb1,0xce,
    0x1d,0x7e,0x81,0x9d,0x7a,0x43,0x1d,0x7c,0x90,0xea,0x0e,0x5f
};
static const u8 b_bytes[48] = {
    0xb3,0x31,0x2f,0xa7,0xe2,0x3e,0xe7,0xe4,0x98,0x8e,0x05,0x6b,
    0xe3,0xf8,0x2d,0x19,0x18,0x1d,0x9c,0x6e,0xfe,0x81,0x41,0x12,
    0x03,0x14,0x08,0x8f,0x50,0x13,0x87,0x5a,0xc6,0x56,0x39,0x8d,
    0x8a,0x2e,0xd1,0x9d,0x2a,0x85,0xc8,0xed,0xd3,0xec,0x2a,0xef
};

static bigint from_bytes(const u8 *src)
{
    bigint a;
    for (unsigned i = 0; i < 6; i++)
        a.v[5 - i] = load64(src + 8 * i);
    return a;
}

static int compare(const bigint *a, const bigint *b)
{
    for (int i = 5; i >= 0; i--) {
        if (a->v[i] != b->v[i])
            return a->v[i] > b->v[i] ? 1 : -1;
    }
    return 0;
}

static bool zero(const bigint *a)
{
    u64 v = 0;
    for (unsigned i = 0; i < 6; i++) v |= a->v[i];
    return !v;
}

static u64 sub_raw(bigint *out, const bigint *a, const bigint *b)
{
    u64 borrow = 0;
    for (unsigned i = 0; i < 6; i++) {
        u64 x = a->v[i] - b->v[i];
        u64 first = a->v[i] < b->v[i];
        out->v[i] = x - borrow;
        borrow = first | (x < borrow);
    }
    return borrow;
}

static bigint add(const bigint *a, const bigint *b, const struct modulus *mod)
{
    bigint out;
    u64 carry = 0;
    for (unsigned i = 0; i < 6; i++) {
        __uint128_t sum = (__uint128_t)a->v[i] + b->v[i] + carry;
        out.v[i] = (u64)sum;
        carry = (u64)(sum >> 64);
    }
    if (carry || compare(&out, &mod->m) >= 0)
        sub_raw(&out, &out, &mod->m);
    return out;
}

static bigint sub(const bigint *a, const bigint *b, const struct modulus *mod)
{
    bigint out;
    u64 borrow = sub_raw(&out, a, b);
    if (borrow) {
        u64 carry = 0;
        for (unsigned i = 0; i < 6; i++) {
            __uint128_t sum = (__uint128_t)out.v[i] + mod->m.v[i] + carry;
            out.v[i] = (u64)sum;
            carry = (u64)(sum >> 64);
        }
    }
    return out;
}

static bigint mul(const bigint *a, const bigint *b, const struct modulus *mod)
{
    u64 t[13] = {0};
    bigint out;
    for (unsigned i = 0; i < 6; i++) {
        u64 carry = 0;
        for (unsigned j = 0; j < 6; j++) {
            __uint128_t x = (__uint128_t)a->v[j] * b->v[i] + t[i+j] + carry;
            t[i+j] = (u64)x;
            carry = (u64)(x >> 64);
        }
        for (unsigned j = i + 6; carry; j++) {
            __uint128_t x = (__uint128_t)t[j] + carry;
            t[j] = (u64)x;
            carry = (u64)(x >> 64);
        }
    }
    for (unsigned i = 0; i < 6; i++) {
        u64 factor = t[i] * mod->inv;
        u64 carry = 0;
        for (unsigned j = 0; j < 6; j++) {
            __uint128_t x = (__uint128_t)factor * mod->m.v[j] + t[i+j] + carry;
            t[i+j] = (u64)x;
            carry = (u64)(x >> 64);
        }
        for (unsigned j = i + 6; carry; j++) {
            __uint128_t x = (__uint128_t)t[j] + carry;
            t[j] = (u64)x;
            carry = (u64)(x >> 64);
        }
    }
    for (unsigned i = 0; i < 6; i++) out.v[i] = t[6+i];
    if (t[12] || compare(&out, &mod->m) >= 0)
        sub_raw(&out, &out, &mod->m);
    return out;
}

static void init_mod(struct modulus *mod, const u8 bytes[48])
{
    bigint one = {{1}}, r = one;
    u64 inverse = 1;
    mod->m = from_bytes(bytes);
    for (unsigned i = 0; i < 6; i++)
        inverse *= 2 - mod->m.v[0] * inverse;
    mod->inv = -inverse;
    for (unsigned i = 0; i < 768; i++)
        r = add(&r, &r, mod);
    mod->r2 = r;
}

static bigint mont(const bigint *a, const struct modulus *mod)
{
    return mul(a, &mod->r2, mod);
}

static bigint normal(const bigint *a, const struct modulus *mod)
{
    bigint one = {{1}};
    return mul(a, &one, mod);
}

static bigint square(const bigint *a, const struct modulus *mod)
{
    return mul(a, a, mod);
}

static bigint power(const bigint *a, const bigint *exponent,
                    const struct modulus *mod)
{
    bigint one = {{1}}, out = mont(&one, mod);
    for (int i = 383; i >= 0; i--) {
        out = square(&out, mod);
        if ((exponent->v[i / 64] >> (i % 64)) & 1)
            out = mul(&out, a, mod);
    }
    return out;
}

static bigint invert(const bigint *a, const struct modulus *mod)
{
    bigint exponent = mod->m;
    exponent.v[0] -= 2;
    return power(a, &exponent, mod);
}

static bigint twice(const bigint *a, const struct modulus *mod)
{
    return add(a, a, mod);
}

/* Short Weierstrass Jacobian formulas, a = -3; infinity has z = 0. */
static void point_double(point *p, const struct modulus *field)
{
    bigint xx, yy, yyyy, zz, m, s, temp, x, y, z, three;
    if (zero(&p->z) || zero(&p->y)) {
        memset(p, 0, sizeof(*p));
        return;
    }
    xx = square(&p->x, field);
    yy = square(&p->y, field);
    yyyy = square(&yy, field);
    zz = square(&p->z, field);
    temp = square(&zz, field);
    m = sub(&xx, &temp, field);
    three = twice(&m, field);
    m = add(&three, &m, field);
    s = mul(&p->x, &yy, field);
    s = twice(&s, field);
    s = twice(&s, field);
    temp = square(&m, field);
    three = twice(&s, field);
    x = sub(&temp, &three, field);
    temp = sub(&s, &x, field);
    y = mul(&m, &temp, field);
    temp = twice(&yyyy, field);
    temp = twice(&temp, field);
    temp = twice(&temp, field);
    y = sub(&y, &temp, field);
    z = mul(&p->y, &p->z, field);
    z = twice(&z, field);
    p->x = x; p->y = y; p->z = z;
}

static void point_add(point *p, const bigint *qx, const bigint *qy,
                      const struct modulus *field)
{
    bigint z2, u, v, h, r, h2, h3, x, y, z, temp;
    if (zero(&p->z)) {
        bigint one = {{1}};
        p->x = *qx; p->y = *qy; p->z = mont(&one, field);
        return;
    }
    z2 = square(&p->z, field);
    u = mul(qx, &z2, field);
    temp = mul(&z2, &p->z, field);
    v = mul(qy, &temp, field);
    h = sub(&u, &p->x, field);
    r = sub(&v, &p->y, field);
    if (zero(&h)) {
        if (zero(&r)) point_double(p, field);
        else memset(p, 0, sizeof(*p));
        return;
    }
    h2 = square(&h, field);
    h3 = mul(&h2, &h, field);
    temp = mul(&p->x, &h2, field);
    x = square(&r, field);
    x = sub(&x, &h3, field);
    h2 = twice(&temp, field);
    x = sub(&x, &h2, field);
    temp = sub(&temp, &x, field);
    y = mul(&r, &temp, field);
    temp = mul(&p->y, &h3, field);
    y = sub(&y, &temp, field);
    z = mul(&p->z, &h, field);
    p->x = x; p->y = y; p->z = z;
}

static bool on_curve(const bigint *x, const bigint *y,
                     const struct modulus *field)
{
    bigint one = {{1}}, three, b, rhs, lhs;
    three = mont(&one, field);
    lhs = twice(&three, field);
    three = add(&three, &lhs, field);
    b = from_bytes(b_bytes);
    b = mont(&b, field);
    rhs = square(x, field);
    rhs = mul(&rhs, x, field);
    lhs = mul(&three, x, field);
    rhs = sub(&rhs, &lhs, field);
    rhs = add(&rhs, &b, field);
    lhs = square(y, field);
    return compare(&rhs, &lhs) == 0;
}

bool module_ecdsa_verify_digest(const u8 digest[48], const u8 public_key[96],
                                const u8 signature[96])
{
    struct modulus field, order;
    bigint qx, qy, gx, gy, r, s, e, w, u, v, z, x;
    point p = {0};
    init_mod(&field, prime_bytes);
    init_mod(&order, order_bytes);
    qx = from_bytes(public_key);
    qy = from_bytes(public_key + 48);
    r = from_bytes(signature);
    s = from_bytes(signature + 48);
    if (zero(&r) || zero(&s) || compare(&r, &order.m) >= 0 ||
        compare(&s, &order.m) >= 0 || compare(&qx, &field.m) >= 0 ||
        compare(&qy, &field.m) >= 0)
        return false;
    qx = mont(&qx, &field);
    qy = mont(&qy, &field);
    if (!on_curve(&qx, &qy, &field))
        return false;
    gx = from_bytes(gx_bytes); gy = from_bytes(gy_bytes);
    gx = mont(&gx, &field); gy = mont(&gy, &field);
    s = mont(&s, &order);
    w = invert(&s, &order);
    e = from_bytes(digest);
    if (compare(&e, &order.m) >= 0)
        sub_raw(&e, &e, &order.m);
    e = mont(&e, &order);
    r = mont(&r, &order);
    u = mul(&e, &w, &order);
    u = normal(&u, &order);
    v = mul(&r, &w, &order);
    v = normal(&v, &order);
    for (int i = 383; i >= 0; i--) {
        point_double(&p, &field);
        if ((u.v[i / 64] >> (i % 64)) & 1) point_add(&p, &gx, &gy, &field);
        if ((v.v[i / 64] >> (i % 64)) & 1) point_add(&p, &qx, &qy, &field);
    }
    if (zero(&p.z)) return false;
    z = invert(&p.z, &field);
    z = square(&z, &field);
    x = mul(&p.x, &z, &field);
    x = normal(&x, &field);
    if (compare(&x, &order.m) >= 0)
        sub_raw(&x, &x, &order.m);
    r = normal(&r, &order);
    return compare(&x, &r) == 0;
}

static u32 load32le(const u8 *p)
{
    return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}

static bool signature_reject(const char **reason, const char *message)
{
    if (reason) *reason = message;
    return false;
}

bool module_verify_signature(const u8 *image, usize len, const char *name,
                             const char **reason)
{
    static const u8 magic[8] = {'F','X','M','O','D','S','G','2'};
    const u8 *header;
    usize name_len;
    u8 digest[48];
    struct sha384_ctx ctx;

    if (!image || !name || len < MODULE_SIG_SIZE)
        return signature_reject(reason, "missing or truncated");
    header = image + len - MODULE_SIG_SIZE;
    name_len = strnlen(name, MODULE_NAME_MAX);
    if (!name_len || name_len >= MODULE_NAME_MAX ||
        memcmp(header, magic, sizeof(magic)) ||
        load32le(header + 8) != MODULE_SIG_FORMAT)
        return signature_reject(reason, "missing or wrong format");
    if (load32le(header + 12) != FREAX_ABI_VERSION)
        return signature_reject(reason, "ABI mismatch");
    if (memcmp(header + 16, name, name_len) || header[16 + name_len] != 0)
        return signature_reject(reason, "name mismatch");
    for (usize i = name_len + 1; i < MODULE_NAME_MAX; i++)
        if (header[16 + i])
            return signature_reject(reason, "noncanonical name");
    sha384_init(&ctx);
    sha384_update(&ctx, image, len - MODULE_SIG_SIZE);
    sha384_update(&ctx, header, MODULE_SIG_HEADER_SIZE);
    sha384_final(&ctx, digest);
    if (!module_ecdsa_verify_digest(digest, module_public_key,
                                    header + MODULE_SIG_HEADER_SIZE))
        return signature_reject(reason, "invalid ECDSA-P384/SHA-384");
    if (reason) *reason = "valid";
    return true;
}
