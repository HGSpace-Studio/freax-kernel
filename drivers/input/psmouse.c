#include <freax/types.h>
#include <freax/printk.h>
#include <freax/usbmouse.h>
#include <freax/vmmouse.h>
#include <asm/console.h>
#include <asm/io.h>
#include <asm/idt.h>

#define PS2_DATA   0x60
#define PS2_STATUS 0x64
#define PS2_CMD    0x64
#define PS2_IRQ    12
#define PS2_QDEPTH 64

static struct usbmouse_report q[PS2_QDEPTH];
static volatile u32 q_head;
static volatile u32 q_tail;
static u8 packet[3];
static u32 phase;
static bool ready;

/* Absolute pointer state: last screen-space position and whether it exists. */
static s32 vm_last_x;
static s32 vm_last_y;
static bool vm_pos_init;

static int ps2_wait_write(void)
{
    for (int i = 0; i < 100000; i++) {
        if (!(inb(PS2_STATUS) & 0x02))
            return 0;
    }
    return -1;
}

static int ps2_wait_read(void)
{
    for (int i = 0; i < 100000; i++) {
        if (inb(PS2_STATUS) & 0x01)
            return 0;
    }
    return -1;
}

static void ps2_cmd(u8 port, u8 value)
{
    if (ps2_wait_write() == 0)
        outb(port, value);
}

static u8 ps2_aux(u8 value)
{
    ps2_cmd(PS2_CMD, 0xD4);
    ps2_cmd(PS2_DATA, value);
    if (ps2_wait_read() == 0)
        return inb(PS2_DATA);
    return 0;
}

static u32 seq;

static void push_report(s32 dx, s32 dy, s32 wheel, u32 buttons)
{
    u32 next = (q_head + 1) % PS2_QDEPTH;

    if (next == q_tail)
        return;
    q[q_head].seq = ++seq;
    q[q_head].buttons = buttons;
    q[q_head].dx = dx;
    q[q_head].dy = dy;
    q[q_head].wheel = wheel;
    q[q_head].len = wheel ? 4 : 3;
    q_head = next;
}

/*
 * Convert a VMMouse packet to the relative Freax mouse queue.  Absolute
 * coordinates are scaled from the protocol's 0..65535 range to the current
 * framebuffer and then emitted as deltas from the previous absolute point;
 * the initial reference matches the desktop/FX11 cursor start at centre.
 */
static void vmmouse_emit(const struct vmmouse_event *ev)
{
    if (ev->absolute) {
        struct fb_info *fb = console_fb();
        u32 width = (fb && fb->width > 1) ? fb->width : 1024;
        u32 height = (fb && fb->height > 1) ? fb->height : 768;
        u32 raw_x = (u32)ev->x;
        u32 raw_y = (u32)ev->y;
        s32 x, y, dx, dy;

        if (raw_x > 65535u)
            raw_x = 65535u;
        if (raw_y > 65535u)
            raw_y = 65535u;
        /*
         * QEMU's relative-emulation path leaves the vmmouse absolute axis at
         * (0,0) and only queues button/wheel updates.  Do not move the
         * pointer to the top-left corner for those packets; deliver the
         * buttons at the current relative cursor position instead.
         */
        if (!vm_pos_init && raw_x == 0 && raw_y == 0) {
            push_report(0, 0, ev->wheel, ev->buttons);
            return;
        }
        x = (s32)((u64)raw_x * (u64)(width - 1) / 65535u);
        y = (s32)((u64)raw_y * (u64)(height - 1) / 65535u);
        if (!vm_pos_init) {
            vm_last_x = (s32)(width / 2);
            vm_last_y = (s32)(height / 2);
            vm_pos_init = true;
        }
        dx = x - vm_last_x;
        dy = y - vm_last_y;
        vm_last_x = x;
        vm_last_y = y;
        if (dx || dy || ev->wheel || ev->buttons)
            push_report(dx, dy, ev->wheel, ev->buttons);
    } else {
        push_report(ev->x, -ev->y, ev->wheel, ev->buttons);
    }
}

static void ps2_decode_packet(const u8 pkt[3])
{
    if (pkt[0] & 0xC0)
        return;
    s32 dx = (s8)pkt[1];
    s32 dy = -(s32)(s8)pkt[2];
    u32 buttons = pkt[0] & 0x07;

    push_report(dx, dy, 0, buttons);
}

static void ps2_irq(struct pt_regs *regs, void *data)
{
    (void)regs;
    (void)data;
    for (;;) {
        u8 st = inb(PS2_STATUS);
        u8 b;

        if (!(st & 0x01))
            break;
        if (!(st & 0x20))
            break; /* keyboard byte: leave it for IRQ1 */
        b = inb(PS2_DATA);
        if (phase == 0 && !(b & 0x08))
            continue;
        packet[phase++] = b;
        if (phase < 3)
            continue;
        phase = 0;
        if (vmmouse_active()) {
            int n = vmmouse_drain(vmmouse_emit);

            if (n > 0)
                continue;
        }
        ps2_decode_packet(packet);
    }
}

int psmouse_poll(struct usbmouse_report *out)
{
    u64 flags = irq_save();
    int ret = 0;

    if (out && q_tail != q_head) {
        *out = q[q_tail];
        q_tail = (q_tail + 1) % PS2_QDEPTH;
        ret = 1;
    }
    irq_restore(flags);
    return ret;
}

bool psmouse_present(void)
{
    return ready;
}

void psmouse_init(void)
{
    u8 cfg = 0x47;

    for (int i = 0; i < 32 && (inb(PS2_STATUS) & 0x01); i++)
        (void)inb(PS2_DATA);
    ps2_cmd(PS2_CMD, 0xA8);
    ps2_cmd(PS2_CMD, 0x20);
    if (ps2_wait_read() == 0) {
        cfg = inb(PS2_DATA);
        if ((cfg & 0x30) == 0 || (cfg & 0x03) == 0)
            cfg = 0x47;
    }
    cfg |= 0x02;
    cfg &= (u8)~0x20;
    ps2_cmd(PS2_CMD, 0x60);
    ps2_cmd(PS2_DATA, cfg);
    for (int i = 0; i < 16 && (inb(PS2_STATUS) & 0x01); i++)
        (void)inb(PS2_DATA);
    u8 ack1 = ps2_aux(0xF6);
    u8 ack2 = ps2_aux(0xF4);
    /* Raise the reporting rate for smoother pointer tracking.  Standard
     * PS/2 mice accept 20..200 samples/s; VBox/QEMU both honour 200. */
    (void)ps2_aux(0xF3);
    (void)ps2_aux(200);
    phase = 0;
    irq_request(PS2_IRQ, ps2_irq, NULL, "ps2mouse");
    irq_enable(PS2_IRQ);
    ready = true;
    pr_info("input: ps/2 mouse ready cfg=%02x ack=%02x/%02x\n", cfg, ack1,
            ack2);
    vmmouse_init();
}
