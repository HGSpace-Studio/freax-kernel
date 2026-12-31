#ifndef FREAX_FPU_H
#define FREAX_FPU_H

#include <freax/types.h>

#define FX_FPU_STATE_SIZE 832u

struct task;

void fpu_set_xsave(bool active);
bool fpu_xsave_active(void);

void fpu_init(struct task *task);
void fpu_switch(struct task *prev, struct task *next);
void fpu_clone(struct task *child, const struct task *parent);
void fpu_reset(struct task *task);
void fpu_save_current(struct task *task);
void fpu_restore_current(struct task *task);

#endif
