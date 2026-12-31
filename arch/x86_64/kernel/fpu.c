#include <freax/fpu.h>
#include <freax/sched.h>
#include <freax/string.h>

#define FPU_LEGACY_SIZE 512
#define FPU_DEFAULT_CW 0x37f
#define FPU_DEFAULT_MXCSR 0x1f80

_Static_assert(offsetof(struct task, fpu_state) % 64 == 0,
               "fpu_state must be 64-byte aligned");
_Static_assert(FX_FPU_STATE_SIZE >= 832,
               "fpu_state must hold legacy + xsave header + YMM state");

static bool xsave_active;

void fpu_set_xsave(bool active)
{
    xsave_active = active;
}

bool fpu_xsave_active(void)
{
    return xsave_active;
}

static void fpu_save_area(u8 *area)
{
    u8 tmp[FX_FPU_STATE_SIZE] __attribute__((aligned(64)));

    /* XSAVE leaves bits for disabled xstate components untouched; clear the
     * whole buffer (including the XSAVE header) so XRSTOR sees a valid
     * XSTATE_BV/XCOMP_BV on every CPU. */
    memset(tmp, 0, sizeof(tmp));
    if (xsave_active) {
        __asm__ volatile("xsave64 %0" : "=m"(*(u8 (*)[FX_FPU_STATE_SIZE])tmp)
                         : "a"(7u), "d"(0u) : "memory");
    } else {
        __asm__ volatile("fxsave64 %0" : "=m"(*(u8 (*)[FX_FPU_STATE_SIZE])tmp)
                         : : "memory");
    }
    memcpy(area, tmp, FX_FPU_STATE_SIZE);
}

static void fpu_load_area(const u8 *area)
{
    u8 tmp[FX_FPU_STATE_SIZE] __attribute__((aligned(64)));

    memcpy(tmp, area, FX_FPU_STATE_SIZE);
    if (xsave_active) {
        __asm__ volatile("xrstor64 %0" : : "m"(*(const u8 (*)[FX_FPU_STATE_SIZE])tmp),
                         "a"(7u), "d"(0u) : "memory");
    } else {
        __asm__ volatile("fxrstor64 %0" : : "m"(*(const u8 (*)[FX_FPU_STATE_SIZE])tmp)
                         : "memory");
    }
}

void fpu_init(struct task *task)
{
    u16 control = FPU_DEFAULT_CW;
    u32 mxcsr = FPU_DEFAULT_MXCSR;

    if (!task)
        return;
    memset(task->fpu_state, 0, sizeof(task->fpu_state));
    memcpy(task->fpu_state, &control, sizeof(control));
    memcpy(task->fpu_state + 24, &mxcsr, sizeof(mxcsr));
    task->fpu_initialized = true;
}

void fpu_switch(struct task *prev, struct task *next)
{
    if (!next || prev == next)
        return;
    if (prev) {
        fpu_save_area(prev->fpu_state);
        prev->fpu_initialized = true;
    }
    if (!next->fpu_initialized)
        fpu_init(next);
    fpu_load_area(next->fpu_state);
}

void fpu_clone(struct task *child, const struct task *parent)
{
    if (!child || !parent)
        return;
    memcpy(child->fpu_state, parent->fpu_state, sizeof(child->fpu_state));
    child->fpu_initialized = parent->fpu_initialized;
}

void fpu_reset(struct task *task)
{
    if (!task)
        return;
    fpu_init(task);
    if (task == sched_current())
        fpu_load_area(task->fpu_state);
}

void fpu_save_current(struct task *task)
{
    if (task)
        fpu_save_area(task->fpu_state);
}

void fpu_restore_current(struct task *task)
{
    if (task)
        fpu_load_area(task->fpu_state);
}
