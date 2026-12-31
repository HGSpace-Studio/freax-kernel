#ifndef FREAX_LIST_H
#define FREAX_LIST_H

#include <freax/types.h>

struct list_head {
    struct list_head *next;
    struct list_head *prev;
};

#define LIST_HEAD_INIT(name) { &(name), &(name) }
#define LIST_HEAD(name) struct list_head name = LIST_HEAD_INIT(name)

static inline void list_init(struct list_head *h)
{
    h->next = h;
    h->prev = h;
}

static inline void list_add(struct list_head *n, struct list_head *h)
{
    n->next = h->next;
    n->prev = h;
    h->next->prev = n;
    h->next = n;
}

static inline void list_add_tail(struct list_head *n, struct list_head *h)
{
    n->prev = h->prev;
    n->next = h;
    h->prev->next = n;
    h->prev = n;
}

static inline void list_del(struct list_head *n)
{
    n->prev->next = n->next;
    n->next->prev = n->prev;
    n->next = n->prev = NULL;
}

static inline void list_del_init(struct list_head *n)
{
    list_del(n);
    list_init(n);
}

static inline bool list_empty(const struct list_head *h)
{
    return h->next == h;
}

static inline void list_move_tail(struct list_head *n, struct list_head *h)
{
    list_del(n);
    list_add_tail(n, h);
}

#define list_entry(ptr, type, member) container_of(ptr, type, member)
#define list_first_entry(ptr, type, member) list_entry((ptr)->next, type, member)

#define list_for_each(pos, head) \
    for (pos = (head)->next; pos != (head); pos = pos->next)

#define list_for_each_safe(pos, n, head) \
    for (pos = (head)->next, n = pos->next; pos != (head); pos = n, n = pos->next)

#define list_for_each_entry(pos, head, member)                              \
    for (pos = list_entry((head)->next, __typeof__(*pos), member);          \
         &pos->member != (head);                                            \
         pos = list_entry(pos->member.next, __typeof__(*pos), member))

#endif
