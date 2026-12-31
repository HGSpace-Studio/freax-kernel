#ifndef FREAX_TTY_H
#define FREAX_TTY_H

#include <freax/types.h>
#include <freax/wait.h>

extern struct wait_queue console_input_wait;

void console_input_wake(void);
bool console_input_pending(void);

#endif
