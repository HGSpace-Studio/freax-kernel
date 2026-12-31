#ifndef FREAX_RANDOM_H
#define FREAX_RANDOM_H

#include <freax/types.h>

void random_init(void);
int random_bytes(void *out, usize len);

#endif
