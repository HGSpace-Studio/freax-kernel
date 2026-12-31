#ifndef FREAX_LOWLEVEL_H
#define FREAX_LOWLEVEL_H

#include <freax/types.h>

typedef void (*fxlow_out)(const char *text, usize len);

void fxlow_shell_help(fxlow_out out);
int fxlow_shell_command(const char *cmd, const char *arg, fxlow_out out);

#endif