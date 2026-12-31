#include <freax/types.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/netfilter.h>
#include <uapi/freax/syscall.h>

#define NF_MAX_RULES 16

static struct freax_netfilter_rule rules[NF_MAX_RULES];
static u32 rule_count;

int nf_add_rule(const struct freax_netfilter_rule *rule)
{
    if (!rule || rule->action > FREAX_NF_DROP || rule->proto > 255)
        return -EINVAL;
    if (rule_count >= NF_MAX_RULES)
        return -ENOSPC;
    rules[rule_count++] = *rule;
    return 0;
}

void nf_clear(void)
{
    rule_count = 0;
    memset(rules, 0, sizeof(rules));
}

u32 nf_rule_count(void)
{
    return rule_count;
}

bool nf_should_drop(u32 src, u32 dst, u8 proto)
{
    for (u32 i = 0; i < rule_count; i++) {
        const struct freax_netfilter_rule *r = &rules[i];

        if ((r->src & r->src_mask) != (src & r->src_mask))
            continue;
        if ((r->dst & r->dst_mask) != (dst & r->dst_mask))
            continue;
        if (r->proto != FREAX_NF_ANY && r->proto != proto)
            continue;
        if (r->action == FREAX_NF_DROP)
            return true;
    }
    return false;
}
