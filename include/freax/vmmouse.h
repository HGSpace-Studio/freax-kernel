/* SPDX-License-Identifier: Apache-2.0 */
/*
 * VMware VMMouse absolute pointer protocol.
 *
 * FREAX VMMouse input interface.
 */
#ifndef FREAX_VMMOUSE_H
#define FREAX_VMMOUSE_H

#include <freax/types.h>

struct vmmouse_event {
    s32 x;
    s32 y;
    s32 wheel;
    u8 buttons;
    bool absolute;
};

typedef void (*vmmouse_emit_fn)(const struct vmmouse_event *ev);

/*
 * Detect the VMware backdoor hypervisor through CPUID, then run the VMMouse
 * handshake over the backdoor port.  Safe to call on bare metal: no port I/O
 * is attempted unless CPUID advertises a hypervisor that can host the
 * backdoor (VMware, or QEMU's TCG/KVM hypervisor leaf), and the handshake
 * still has to echo the backdoor magic before the protocol is enabled.
 */
void vmmouse_init(void);
bool vmmouse_active(void);
bool vmmouse_faulted(void);
bool vmmouse_supported(void);

/*
 * Drain queued VMMouse packets (each 4 dwords) through the backdoor port.
 * Must only be called while vmmouse_active() is true.  Returns the number of
 * events decoded; a protocol error disables the device and marks it faulted.
 */
int vmmouse_drain(vmmouse_emit_fn emit);

/* Read-only /proc/vmmouse status line. */
usize vmmouse_proc_dump(char *buf, usize cap);

#endif
