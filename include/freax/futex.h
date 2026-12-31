#ifndef FREAX_FUTEX_H
#define FREAX_FUTEX_H

#include <freax/types.h>

struct mm_struct;
struct task;

void futex_init(void);
int futex_wait(struct mm_struct *mm, u64 uaddr, u32 value, bool shared);
int futex_wait_timeout(struct mm_struct *mm, u64 uaddr, u32 value,
                       u64 timeout_ms, bool shared);
int futex_requeue(struct mm_struct *mm, u64 uaddr, u32 count, u64 uaddr2,
                  bool shared);
int futex_requeue_wake(struct mm_struct *mm, u64 uaddr, u32 wake_count,
                       u32 requeue_count, u64 uaddr2, bool shared);
int futex_wake(struct mm_struct *mm, u64 uaddr, u32 count, bool shared);
int futex_set_robust_list(struct task *t, u64 head);
void futex_robust_exit(struct task *t);

#endif
