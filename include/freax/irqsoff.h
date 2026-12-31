#ifndef FREAX_IRQSOFF_H
#define FREAX_IRQSOFF_H

#include <freax/types.h>

extern volatile u32 irqsoff_active;

void irqsoff_begin(void);
void irqsoff_end(void);
void irqsoff_start_trace(void);
void irqsoff_stop_trace(void);
u64 irqsoff_max_ns(void);
u64 irqsoff_max_addr(void);
u64 irqsoff_samples(void);
void irqsoff_reset(void);
void irqsoff_selftest(void);

#endif
