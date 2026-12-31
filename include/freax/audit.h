#ifndef FREAX_AUDIT_H
#define FREAX_AUDIT_H

#include <freax/types.h>

#define AUDIT_RING_SIZE 64
#define AUDIT_TEXT_MAX  120

struct audit_entry {
    u64 ns;
    u32 pid;
    u32 uid;
    char text[AUDIT_TEXT_MAX];
};

void audit_log(const char *fmt, ...);
u32 audit_count(void);
int audit_read(u32 index, struct audit_entry *out);
void audit_dump(void);

#endif
