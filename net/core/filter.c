#include <freax/types.h>
#include <freax/string.h>
#include <freax/mm.h>
#include <freax/errno.h>
#include <freax/filter.h>

struct fx_filter *fx_filter_create(const struct fx_filter_insn *insn, u32 count)
{
    struct fx_filter *f;

    if (!insn || count == 0 || count > FX_FILTER_MAX_INSNS)
        return NULL;
    f = kzalloc(sizeof(*f));
    if (!f)
        return NULL;
    memcpy(f->insn, insn, (usize)count * sizeof(f->insn[0]));
    f->count = count;
    return f;
}

void fx_filter_destroy(struct fx_filter *f)
{
    if (f)
        kfree(f);
}

static u32 load_be(const u8 *pkt, usize len, usize off, u32 width)
{
    u32 v = 0;

    if (width == 0 || off + width > len)
        return 0;
    for (u32 i = 0; i < width; i++)
        v = (v << 8) | pkt[off + i];
    return v;
}

int fx_filter_run(const struct fx_filter *f, const void *pkt, usize len)
{
    const u8 *p = pkt;
    u32 a = 0;
    u32 x = 0;
    u32 pc = 0;
    u32 steps = 0;

    if (!f || !f->count)
        return (int)len;
    while (pc < f->count && steps++ < FX_FILTER_MAX_STEPS) {
        const struct fx_filter_insn *in = &f->insn[pc];
        u32 cls = in->code & 0x07u;
        u32 size = in->code & 0x18u;
        u32 mode = in->code & 0xE0u;

        pc++;
        if (cls == FX_BPF_LD) {
            u32 width = size == FX_BPF_B ? 1u : (size == FX_BPF_H ? 2u : 4u);

            if (mode == FX_BPF_ABS)
                a = load_be(p, len, in->k, width);
            else if (mode == FX_BPF_IMM)
                a = in->k;
            else
                return 0;
            continue;
        }
        if (cls == FX_BPF_LDX) {
            u32 width = size == FX_BPF_B ? 1u : (size == FX_BPF_H ? 2u : 4u);

            if (mode == FX_BPF_ABS)
                x = load_be(p, len, in->k, width);
            else if (mode == FX_BPF_IMM)
                x = in->k;
            else
                return 0;
            continue;
        }
        if (cls == FX_BPF_ALU) {
            u32 src = mode == FX_BPF_X ? x : in->k;
            u32 op = in->code & 0xF0u;

            if (op == FX_BPF_ADD)
                a += src;
            else if (op == FX_BPF_SUB)
                a -= src;
            else if (op == FX_BPF_AND)
                a &= src;
            else if (op == FX_BPF_OR)
                a |= src;
            else
                return 0;
            continue;
        }
        if (cls == FX_BPF_JMP) {
            u32 src = mode == FX_BPF_X ? x : in->k;
            u32 op = in->code & 0xF0u;
            bool taken;

            if (op == FX_BPF_JA) {
                pc += in->k;
                continue;
            }
            if (op == FX_BPF_JEQ)
                taken = a == src;
            else if (op == FX_BPF_JGT)
                taken = a > src;
            else if (op == FX_BPF_JGE)
                taken = a >= src;
            else
                return 0;
            pc += taken ? in->jt : in->jf;
            continue;
        }
        if (cls == FX_BPF_RET) {
            u32 v = mode == 0x00 ? in->k : a;

            if (v == 0)
                return 0;
            return v > len ? (int)len : (int)v;
        }
        if (cls == FX_BPF_MISC) {
            if ((in->code & 0xF8u) == 0x80u) {
                x = a;
                continue;
            }
            return 0;
        }
        return 0;
    }
    return 0;
}
