#ifndef FREAX_MODULE_H
#define FREAX_MODULE_H

#include <freax/types.h>

#define MODULE_NAME_MAX  32
#define MODULE_MAX       8
#define MODULE_IMAGE_MAX (4u * 1024u * 1024u)

enum module_state {
    MODULE_EMPTY,
    MODULE_LOADING,
    MODULE_LIVE,
    MODULE_GOING,
    MODULE_FAILED,
};

struct module {
    char name[MODULE_NAME_MAX];
    void *base;
    usize size;
    struct page *pages;
    u32 order;
    int (*init)(void);
    void (*exit)(void);
    enum module_state state;
    u32 active_entries;
    bool unload_safe;
};

int module_load(const char *name, const void *image, usize len);
int module_unload(const char *name);
usize module_list(char *buf, usize cap);

#endif
