#include <freax/types.h>
#include <freax/printk.h>
#include <freax/spinlock.h>
#include <freax/tty.h>
#include <asm/io.h>
#include <asm/idt.h>

#define KBD_DATA   0x60
#define KBD_STATUS 0x64
#define KBD_CMD    0x64
#define KBD_IRQ    1

#define KBD_BUF 128

static u8 kbd_ring[KBD_BUF];
static volatile u32 kbd_head;
static volatile u32 kbd_tail;

/* Raw press/release events for GUI clients (key codes are PS/2 set-1
 * scancodes, with bit 8 set for E0-prefixed extended keys). */
#define KBD_RAW_BUF 256
struct kbd_raw_event {
    u32 code;
    u8 down;
};
static struct kbd_raw_event kbd_raw_ring[KBD_RAW_BUF];
static volatile u32 kbd_raw_head;
static volatile u32 kbd_raw_tail;
static u8 kbd_raw_state[512];

static void kbd_raw_push_locked(u32 code, int down)
{
    u32 next;

    if (code >= 0x200)
        return;
    if (down && kbd_raw_state[code])
        return;
    if (!down && !kbd_raw_state[code])
        return;
    kbd_raw_state[code] = down ? 1 : 0;
    next = (kbd_raw_head + 1) % KBD_RAW_BUF;
    if (next == kbd_raw_tail)
        return;
    kbd_raw_ring[kbd_raw_head].code = code;
    kbd_raw_ring[kbd_raw_head].down = down ? 1 : 0;
    kbd_raw_head = next;
}

void keyboard_raw_push(u32 code, int down)
{
    u64 flags = irq_save();

    kbd_raw_push_locked(code, down);
    irq_restore(flags);
}

bool keyboard_raw_has_data(void)
{
    return kbd_raw_tail != kbd_raw_head;
}

int keyboard_raw_pop(u32 *code, int *down)
{
    u64 flags = irq_save();
    struct kbd_raw_event ev;

    if (kbd_raw_tail == kbd_raw_head) {
        irq_restore(flags);
        return -1;
    }
    ev = kbd_raw_ring[kbd_raw_tail];
    kbd_raw_tail = (kbd_raw_tail + 1) % KBD_RAW_BUF;
    irq_restore(flags);
    if (code)
        *code = ev.code;
    if (down)
        *down = ev.down;
    return 0;
}

static void kbd_raw_scancode(u8 sc, bool ext)
{
    u32 code;

    if (sc == 0xE0 || sc == 0xE1)
        return;
    if (sc & 0x80) {
        code = (u32)(sc & 0x7F) | (ext ? 0x100u : 0u);
        kbd_raw_push_locked(code, 0);
    } else {
        code = (u32)sc | (ext ? 0x100u : 0u);
        kbd_raw_push_locked(code, 1);
    }
}
static bool kbd_ready;
static bool kbd_shift;
static bool kbd_caps;
static bool kbd_ctrl;
static bool kbd_gui;
static bool kbd_alt;
static bool kbd_extended;

static const char map_normal[128] = {
    0, 0x1b, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', 0, 0,
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', 0, 0,
    'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0, '\\',
    'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0, '*', 0, ' ', 0,
};

static const char map_shift[128] = {
    0, 0, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', 0, 0,
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', 0, 0,
    'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0, '|',
    'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0, '*', 0, ' ', 0,
};

static void kbd_push(u8 c)
{
    u32 next = (kbd_head + 1) % KBD_BUF;

    if (next == kbd_tail)
        return;
    kbd_ring[kbd_head] = c;
    kbd_head = next;
}

static void kbd_irq(struct pt_regs *regs, void *data)
{
    u8 sc;
    bool pushed = false;

    (void)regs;
    (void)data;
    for (;;) {
        u8 st = inb(KBD_STATUS);

        if (!(st & 0x01))
            break;
        if (st & 0x20)
            break; /* AUX (mouse) byte: leave it for IRQ12 */
        pushed = true;
        sc = inb(KBD_DATA);
        if (sc == 0xE0) {
            kbd_extended = true;
            continue;
        }
        {
            bool ext = kbd_extended;

            kbd_extended = false;
            kbd_raw_scancode(sc, ext);
            if (ext) {
            if (sc & 0x80) {
                u8 code = (u8)(sc & 0x7F);

                if (code == 0x5B || code == 0x5C)
                    kbd_gui = false;
                if (code == 0x38)
                    kbd_alt = false;
                continue;
            }
            if (sc == 0x4B) {
                if (kbd_gui) kbd_push(0xa3);
                else { kbd_push(0x1b); kbd_push('['); kbd_push('D'); }
            } else if (sc == 0x4D) {
                if (kbd_gui) kbd_push(0xa4);
                else { kbd_push(0x1b); kbd_push('['); kbd_push('C'); }
            } else if (sc == 0x48) {
                if (kbd_gui) kbd_push(0xa1);
                else { kbd_push(0x1b); kbd_push('['); kbd_push('A'); }
            } else if (sc == 0x50) {
                if (kbd_gui) kbd_push(0xa2);
                else { kbd_push(0x1b); kbd_push('['); kbd_push('B'); }
            } else if (sc == 0x47) {
                kbd_push(0x1b); kbd_push('['); kbd_push('H');
            } else if (sc == 0x4F) {
                kbd_push(0x1b); kbd_push('['); kbd_push('F');
            } else if (sc == 0x49) {
                kbd_push(0x1b); kbd_push('['); kbd_push('A');
            } else if (sc == 0x51) {
                kbd_push(0x1b); kbd_push('['); kbd_push('B');
            } else if (sc == 0x53) {
                kbd_push(0xd7); /* Delete */
            } else if (sc == 0x5D) {
                kbd_push(0x93); /* Menu */
            } else if (sc == 0x5B || sc == 0x5C) {
                kbd_gui = true;
                kbd_push(0x80);
            }
            continue;
            }
        }
        if (sc == 0x44 && kbd_shift) {
            kbd_push(0x93); /* Shift+F10: context menu */
            continue;
        }
        if (sc == 0x3C) {
            if (kbd_alt)
                kbd_push(0x8d); /* Alt+F2: KRunner */
            continue;
        }
        if (sc == 0x39 && kbd_gui) {
            kbd_push(0x8d); /* Meta+Space: KRunner */
            continue;
        }
        if (sc == 0x39 && kbd_ctrl) {
            kbd_push(0x91); /* Ctrl+Space: Chinese/English toggle */
            continue;
        }
        if (sc == 0x26 && kbd_ctrl && kbd_alt) {
            kbd_push(0x8f); /* Ctrl+Alt+L: lock screen */
            continue;
        }
        if (sc == 0x01 && kbd_ctrl && kbd_alt) {
            kbd_push(0x92); /* Ctrl+Alt+Esc: close focused window */
            continue;
        }
        if (sc == 0x38) {
            kbd_alt = true;
            continue;
        }
        if (sc == 0x3E && kbd_alt) {
            kbd_push(0x88);
            continue;
        }
        if (sc == 0x0F) {
            if (kbd_gui)
                kbd_push(0x86);
            else if (kbd_alt)
                kbd_push(kbd_shift ? 0x87 : 0x86);
            else
                kbd_push('\t');
            continue;
        }
        if (sc == 0x14 && kbd_ctrl && kbd_alt) {
            kbd_push(0x89);
            continue;
        }
        if (sc == 0xBC)
            continue;
        if (sc & 0x80) {
            u8 code = (u8)(sc & 0x7F);

            if (code == 0x2A || code == 0x36)
                kbd_shift = false;
            if (code == 0x1D)
                kbd_ctrl = false;
            if (code == 0x5B || code == 0x5C)
                kbd_gui = false;
            if (code == 0x3A)
                kbd_caps = false;
            continue;
        }
        if (sc == 0x2A || sc == 0x36) {
            kbd_shift = true;
            continue;
        }
        if (sc == 0x1D) {
            kbd_ctrl = true;
            continue;
        }
        if (sc == 0x5B || sc == 0x5C) {
            kbd_gui = true;
            kbd_push(0x80);
            continue;
        }
        if (sc == 0x3A) {
            kbd_caps = !kbd_caps;
            continue;
        }
        if (sc == 0x1C) {
            kbd_push('\n');
            continue;
        }
        if (sc == 0x0E) {
            kbd_push(0x7F);
            continue;
        }
        if (sc == 0x0F) {
            kbd_push('\t');
            continue;
        }
        if (sc < 128) {
            char c = kbd_shift ? map_shift[sc] : map_normal[sc];

            if (c >= 'a' && c <= 'z' && kbd_caps)
                c = (char)(c - 'a' + 'A');
            if (kbd_gui) {
                if (c == 'e') c = (char)0x82;
                else if (c == 'd') c = (char)0x83;
                else if (c == 'l') c = (char)0x84;
                else if (c == 'r') c = (char)0x85;
                else if (c == 'i') c = (char)0x8a;
                else if (c == 'a') c = (char)0x8b;
                else if (c == 'w' || c == 'W') c = (char)0x8e;
                else if ((c == 's' || c == 'S') && kbd_shift)
                    c = (char)0x8c;
                else if (c >= '1' && c <= '9')
                    c = (char)(0xc0 + (c - '0'));
            } else if (kbd_ctrl && kbd_alt && c == 't') {
                c = (char)0x89;
            } else if (kbd_ctrl && c >= 'a' && c <= 'z')
                c = (char)(c - 'a' + 1);
            else if (kbd_ctrl && c >= 'A' && c <= 'Z')
                c = (char)(c - 'A' + 1);
            if (c)
                kbd_push((u8)c);
        }
    }
    if (pushed)
        console_input_wake();
}

/* Feed a byte from a non-PS/2 source (e.g. USB HID) into the console path. */
void keyboard_inject_byte(u8 c)
{
    u64 flags = irq_save();

    kbd_push(c);
    irq_restore(flags);
    console_input_wake();
}

bool keyboard_has_data(void)
{
    return kbd_tail != kbd_head;
}

int keyboard_peek(void)
{
    if (kbd_tail == kbd_head)
        return -1;
    return (int)kbd_ring[kbd_tail];
}

int keyboard_getchar(void)
{
    int c;

    if (kbd_tail == kbd_head)
        return -1;
    c = kbd_ring[kbd_tail];
    kbd_tail = (kbd_tail + 1) % KBD_BUF;
    return c;
}

void keyboard_init(void)
{
    while (inb(KBD_STATUS) & 0x01)
        (void)inb(KBD_DATA);
    outb(KBD_CMD, 0xAE);
    irq_request(KBD_IRQ, kbd_irq, NULL, "kbd");
    irq_enable(KBD_IRQ);
    kbd_ready = true;
    pr_info("input: ps/2 keyboard ready\n");
}

bool keyboard_present(void)
{
    return kbd_ready;
}
