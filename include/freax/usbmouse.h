#ifndef FREAX_USBMOUSE_H
#define FREAX_USBMOUSE_H

#include <freax/types.h>

/*
 * A decoded HID boot mouse report.  This is the event record exposed by the
 * USB HID driver: every accepted 3/4-byte report is appended to a small
 * bounded queue that in-kernel users can drain with usbmouse_poll().
 */
struct usbmouse_report {
    u32 seq;        /* monotonic report sequence, starts at 1 */
    u32 buttons;    /* bit0 left, bit1 right, bit2 middle */
    s32 dx;         /* signed relative X motion */
    s32 dy;         /* signed relative Y motion */
    s32 wheel;      /* signed vertical wheel (0 if report has no wheel byte) */
    u32 len;        /* decoded report length (3 or 4 bytes) */
};

/* Cumulative state of the last attached USB HID mouse. */
struct usbmouse_state {
    bool present;   /* an interrupt-IN endpoint is configured and armed */
    u32 slot;
    u32 reports;    /* reports decoded on this device */
    u32 seq;        /* last sequence number queued */
    u32 dropped;    /* reports lost because the record queue was full */
    u32 buttons;
    s32 x;
    s32 y;
    s32 wheel;
};

bool usbmouse_present(void);
int psmouse_poll(struct usbmouse_report *out);
bool psmouse_present(void);
void psmouse_init(void);
int usbmouse_poll(struct usbmouse_report *out);
void usbmouse_summary(struct usbmouse_state *out);

#endif
