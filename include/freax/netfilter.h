#ifndef FREAX_NETFILTER_H
#define FREAX_NETFILTER_H

#include <freax/types.h>

struct freax_netfilter_rule;

int nf_add_rule(const struct freax_netfilter_rule *rule);
void nf_clear(void);
u32 nf_rule_count(void);
bool nf_should_drop(u32 src, u32 dst, u8 proto);

#endif
