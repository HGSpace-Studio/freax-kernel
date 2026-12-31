/* SPDX-License-Identifier: Apache-2.0 */
/*
 * VMware VMMouse absolute pointer protocol.
 *
 * FREAX VMMouse input driver.
 *
 * The protocol uses the VMware backdoor I/O port 0x5658:
 *   - CPUID leaf 1 ECX bit 31 advertises a hypervisor, and leaf 0x40000000
 *     reports the hypervisor vendor string.
 *   - GETVERSION (10) must echo the backdoor magic (0x564d5868) in EBX.
 *   - POINTER_COMMAND (41) READ_ID enables the device and queues the
 *     version word read through POINTER_DATA (39).
 *   - POINTER_RESTRICT (86) and POINTER_COMMAND REQUEST_ABSOLUTE switch the
 *     device to absolute reporting.
 *   - Each notification arrives as a PS/2 AUX packet; the real event is
 *     read from the backdoor queue (status words are multiples of 4).
 *
 * Bare metal never touches the backdoor port: the CPUID vendor gate only
 * allows VMware and QEMU's TCG/KVM hypervisor leaves, and the GETVERSION
 * magic echo is still required before any pointer command is issued.
 */
#include <freax/types.h>
#include <freax/printk.h>
#include <freax/string.h>
#include <freax/vmmouse.h>
#include <asm/cpu.h>
#include <asm/io.h>
#include <asm/console.h>

#define VM_MAGIC            0x564d5868u
#define VM_PORT             0x5658u

#define VM_GET_VERSION      10u
#define VM_POINTER_DATA     39u
#define VM_POINTER_STATUS   40u
#define VM_POINTER_COMMAND  41u
#define VM_POINTER_RESTRICT 86u

#define VM_ENABLE           0x45414552u /* command READ_ID / enable */
#define VM_DISABLE          0x000000f5u
#define VM_REQUEST_ABSOLUTE 0x53424152u
#define VM_VERSION_ID       0x3442554au
#define VM_RELATIVE_PACKET  0x00010000u
#define VM_ERROR            0xffff0000u

#define VM_LEFT_BUTTON      0x20u
#define VM_RIGHT_BUTTON     0x10u
#define VM_MIDDLE_BUTTON    0x08u

#define VM_MAX_WORDS        1024u
#define VM_MAX_PACKETS      (VM_MAX_WORDS / 4u)

/* CPUID hypervisor vendor signatures (EBX, ECX, EDX little-endian). */
#define HV_VMWARE_EBX       0x61774d56u /* "VMwa" */
#define HV_VMWARE_ECX       0x4d566572u /* "reVM" */
#define HV_VMWARE_EDX       0x65726177u /* "ware" */
#define HV_TCG_EBX          0x54474354u /* "TCGT" */
#define HV_TCG_ECX          0x43544743u /* "CGTC" */
#define HV_TCG_EDX          0x47435447u /* "GTCG" */
#define HV_KVM_EBX          0x4b4d564bu /* "KVMK" */
#define HV_KVM_ECX          0x564b4d56u /* "VMKV" */
#define HV_KVM_EDX          0x0000004du /* "M\0\0\0" */

struct vmmouse_state {
    bool probed;
    bool supported;
    bool active;
    bool faulted;
    const char *hypervisor;
    u32 version;
    volatile u32 events;
    volatile u32 absolute_events;
    volatile u32 relative_events;
    volatile u32 errors;
};

static struct vmmouse_state vm = {
    .hypervisor = "none",
};

static u32 vm_backdoor_call(u32 command, u32 input, u32 *out_b, u32 *out_c,
                            u32 *out_d)
{
    u32 eax = VM_MAGIC;
    u32 ebx = input;
    u32 ecx = command;
    u32 edx = VM_PORT;
    u32 esi = 0;
    u32 edi = 0;

    __asm__ volatile("inl %%dx, %%eax"
                     : "+a"(eax), "+b"(ebx), "+c"(ecx), "+d"(edx), "+S"(esi),
                       "+D"(edi)
                     :
                     : "memory", "cc");
    if (out_b)
        *out_b = ebx;
    if (out_c)
        *out_c = ecx;
    if (out_d)
        *out_d = edx;
    return eax;
}

/* Check CPUID for a hypervisor that can provide the VMware backdoor port. */
static bool vm_cpuid_gate(void)
{
    struct cpuid_regs r;

    cpuid(1, 0, &r);
    if (!(r.ecx & (1u << 31))) {
        vm.hypervisor = "none";
        return false;
    }
    cpuid(0x40000000u, 0, &r);
    if (r.eax < 0x40000000u) {
        vm.hypervisor = "unknown";
        return false;
    }
    if (r.ebx == HV_VMWARE_EBX && r.ecx == HV_VMWARE_ECX &&
        r.edx == HV_VMWARE_EDX) {
        vm.hypervisor = "vmware";
        return true;
    }
    /*
     * QEMU exposes the same vmport/vmmouse backdoor device on q35, but its
     * CPUID vendor leaf reports TCG or KVM rather than VMware.  The magic
     * echo in vm_initialize() still verifies that the backdoor is really
     * present before any pointer command is sent.
     */
    if (r.ebx == HV_TCG_EBX && r.ecx == HV_TCG_ECX && r.edx == HV_TCG_EDX) {
        vm.hypervisor = "qemu-tcg";
        return true;
    }
    if (r.ebx == HV_KVM_EBX && r.ecx == HV_KVM_ECX && r.edx == HV_KVM_EDX) {
        vm.hypervisor = "kvm";
        return true;
    }
    vm.hypervisor = "other";
    return false;
}

static void vm_disable_raw(bool faulted)
{
    (void)vm_backdoor_call(VM_POINTER_COMMAND, VM_DISABLE, NULL, NULL, NULL);
    vm.active = false;
    vm.faulted = faulted;
}

static bool vm_initialize(void)
{
    u32 echoed_magic = 0;
    u32 version;
    u32 queued_words;
    u32 version_id;

    version = vm_backdoor_call(VM_GET_VERSION, ~VM_MAGIC, &echoed_magic, NULL,
                               NULL);
    vm.version = version;
    if (echoed_magic != VM_MAGIC || version == 0xffffffffu) {
        vm.errors++;
        return false;
    }

    (void)vm_backdoor_call(VM_POINTER_COMMAND, VM_ENABLE, NULL, NULL, NULL);
    queued_words = vm_backdoor_call(VM_POINTER_STATUS, 0, NULL, NULL, NULL);
    if ((queued_words & VM_ERROR) == VM_ERROR ||
        (queued_words & 0xffffu) == 0) {
        vm_disable_raw(false);
        vm.errors++;
        return false;
    }

    version_id = vm_backdoor_call(VM_POINTER_DATA, 1, NULL, NULL, NULL);
    if (version_id != VM_VERSION_ID) {
        vm_disable_raw(false);
        vm.errors++;
        return false;
    }

    (void)vm_backdoor_call(VM_POINTER_RESTRICT, 1, NULL, NULL, NULL);
    (void)vm_backdoor_call(VM_POINTER_COMMAND, VM_REQUEST_ABSOLUTE, NULL, NULL,
                           NULL);
    return true;
}

void vmmouse_init(void)
{
    if (vm.probed)
        return;
    vm.probed = true;
    vm.supported = vm_cpuid_gate();
    if (vm.supported)
        vm.active = vm_initialize();
    pr_info("[input] vmmouse hypervisor=%s supported=%u active=%u version=0x%08x\n",
            vm.hypervisor, vm.supported ? 1u : 0u, vm.active ? 1u : 0u,
            vm.version);
}

bool vmmouse_active(void)
{
    return vm.active;
}

bool vmmouse_faulted(void)
{
    return vm.faulted;
}

bool vmmouse_supported(void)
{
    return vm.supported;
}

int vmmouse_drain(vmmouse_emit_fn emit)
{
    int decoded = 0;

    if (!vm.active)
        return 0;
    for (u32 packet = 0; packet < VM_MAX_PACKETS; packet++) {
        u32 status = vm_backdoor_call(VM_POINTER_STATUS, 0, NULL, NULL, NULL);
        u32 queued_words;
        u32 raw_x = 0, raw_y = 0, raw_wheel = 0;
        u32 button_flags;
        struct vmmouse_event ev;

        if ((status & VM_ERROR) == VM_ERROR) {
            vm.errors++;
            vm_disable_raw(true);
            return decoded;
        }
        queued_words = status & 0xffffu;
        if (!queued_words)
            return decoded;
        if (queued_words > VM_MAX_WORDS || (queued_words & 3u)) {
            vm.errors++;
            vm_disable_raw(true);
            return decoded;
        }

        button_flags = vm_backdoor_call(VM_POINTER_DATA, 4, &raw_x, &raw_y,
                                        &raw_wheel);
        ev.absolute = !(button_flags & VM_RELATIVE_PACKET);
        ev.x = (s32)raw_x;
        ev.y = (s32)raw_y;
        ev.wheel = -(s32)(s8)(raw_wheel & 0xffu);
        ev.buttons = (u8)(((button_flags & VM_LEFT_BUTTON) ? 1u : 0u) |
                          ((button_flags & VM_RIGHT_BUTTON) ? 2u : 0u) |
                          ((button_flags & VM_MIDDLE_BUTTON) ? 4u : 0u));
        vm.events++;
        if (ev.absolute)
            vm.absolute_events++;
        else
            vm.relative_events++;
        if (emit)
            emit(&ev);
        decoded++;
    }
    return decoded;
}

usize vmmouse_proc_dump(char *buf, usize cap)
{
    struct fb_info *fb = console_fb();
    u32 width = fb ? fb->width : 0;
    u32 height = fb ? fb->height : 0;
    int n;

    if (!buf || !cap)
        return 0;
    n = snprintf(buf, cap,
                 "active=%u supported=%u faulted=%u hypervisor=%s version=0x%08x "
                 "framebuffer=%ux%u events=%u absolute=%u relative=%u errors=%u\n",
                 vm.active ? 1u : 0u, vm.supported ? 1u : 0u,
                 vm.faulted ? 1u : 0u, vm.hypervisor, vm.version, width,
                 height, (u32)vm.events, (u32)vm.absolute_events,
                 (u32)vm.relative_events, (u32)vm.errors);
    return n > 0 ? (usize)n : 0;
}
