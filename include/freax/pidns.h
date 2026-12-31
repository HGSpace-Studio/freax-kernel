#ifndef FREAX_PIDNS_H
#define FREAX_PIDNS_H

#include <freax/types.h>

#define PIDNS_MAX       4
#define PIDNS_MAP_SIZE  32
#define PIDNS_ROOT_ID   0

struct pid_ns_entry {
    pid_t global;
    pid_t local;
};

struct pid_ns {
    bool used;
    u32 id;
    u32 refs;
    u32 next_local;
    struct pid_ns *parent;
    struct pid_ns_entry map[PIDNS_MAP_SIZE];
};

struct pid_ns *pidns_create(struct pid_ns *parent);
void pidns_get(struct pid_ns *ns);
void pidns_put(struct pid_ns *ns);
pid_t pidns_register(struct pid_ns *ns, pid_t global);
void pidns_unregister(struct pid_ns *ns, pid_t global);
pid_t pidns_to_local(struct pid_ns *ns, pid_t global);
pid_t pidns_to_global(struct pid_ns *ns, pid_t local);
bool pidns_lookup_global(struct pid_ns *ns, pid_t local, pid_t *global);
bool pidns_contains(struct pid_ns *ns, pid_t global);

#endif
