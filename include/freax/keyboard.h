#ifndef FREAX_KEYBOARD_H
#define FREAX_KEYBOARD_H

#include <freax/types.h>

void keyboard_init(void);
void keyboard_inject_byte(u8 c);
int keyboard_getchar(void);
bool keyboard_has_data(void);
int keyboard_peek(void);
bool keyboard_present(void);
void keyboard_raw_push(u32 code, int down);
bool keyboard_raw_has_data(void);
int keyboard_raw_pop(u32 *code, int *down);

#endif
