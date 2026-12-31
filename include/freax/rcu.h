#ifndef FREAX_RCU_H
#define FREAX_RCU_H

#include <freax/types.h>

struct rcu_head {
    struct rcu_head *next;
    void (*func)(struct rcu_head *head);
    u32 target;
};

void rcu_init(void);
void rcu_read_lock(void);
void rcu_read_unlock(void);
void rcu_note_qs(void);
void call_rcu(struct rcu_head *head, void (*func)(struct rcu_head *head));
void synchronize_rcu(void);
u32 rcu_gp_completed(void);
u64 rcu_callbacks_done(void);

#endif
