#ifndef FREAX_KTEST_H
#define FREAX_KTEST_H

#include <freax/types.h>

void ktest_smp_prepare(const char *cmdline);
void ktest_run(const char *cmdline);
void ktest_log_stress(u32 lines);

#endif
