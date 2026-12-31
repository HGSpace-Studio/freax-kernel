#ifndef FREAX_FILTER_H
#define FREAX_FILTER_H

#include <freax/types.h>
#include <uapi/freax/filter.h>

#define FX_FILTER_MAX_STEPS 4096

struct fx_filter {
    u32 count;
    struct fx_filter_insn insn[FX_FILTER_MAX_INSNS];
};

struct fx_filter *fx_filter_create(const struct fx_filter_insn *insn, u32 count);
void fx_filter_destroy(struct fx_filter *f);
int fx_filter_run(const struct fx_filter *f, const void *pkt, usize len);
long sys_filter(long handle, const void *uprog, u32 count);

#endif
