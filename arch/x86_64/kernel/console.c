#include <freax/types.h>
#include <freax/string.h>
#include <freax/compiler.h>
#include <freax/generated/font8x16.h>
#include <freax/generated/font_cjk.h>
#include <freax/generated/font_aa2.h>
#include <asm/console.h>
#include <asm/io.h>
#include <asm/pgtable.h>
#include <asm/serial.h>
#include <asm/boot.h>
#include <boot.h>
#include <freax/mm.h>
#include <freax/errno.h>
#include <freax/spinlock.h>
#include <freax/hgspace_logo.h>
#include <freax/splash_ring.h>

#define VGA_BASE      0xB8000
#define VGA_COLS      80
#define VGA_ROWS      25
#define VGA_ATTR      0x0F
#define VGA_ATTR_BAR  0x1F

#define FB_DEFAULT_FG 0x00E8EDF2u
#define FB_DEFAULT_BG 0x00101418u

#define FONT_W 8
#define FONT_H 16

static struct fb_info fb;
static struct spinlock console_lock = SPINLOCK_INITIALIZER("console");
static bool fb_ready;
static bool vga_ready;

static u32 fb_fg = FB_DEFAULT_FG;
static u32 fb_bg = FB_DEFAULT_BG;
static u32 fb_def_fg = FB_DEFAULT_FG;
static u32 fb_def_bg = FB_DEFAULT_BG;

static u32 fb_cols;
static u32 fb_rows;
static u32 fb_scale = 1;
static bool fb_hold;
static bool boot_splash;
static int splash_frame;
static int splash_ring_cx;
static int splash_ring_cy;
static int splash_ring_r;
static u32 fb_cx;
static u32 fb_cy;
static u32 fb_scroll_px;

static u32 vga_cx;
static u32 vga_cy;
static u32 vga_clear_count;

static void fb_scroll_to_cursor(void);
static void fb_scroll(void);

static inline u32 fb_pack(struct fb_info *f, u32 rgb)
{
    u32 r = (rgb >> 16) & 0xFF;
    u32 g = (rgb >> 8) & 0xFF;
    u32 b = rgb & 0xFF;
    u32 v = 0;

    if (f->red_size)
        v |= ((r >> (8 - f->red_size)) & ((1u << f->red_size) - 1)) << f->red_pos;
    if (f->green_size)
        v |= ((g >> (8 - f->green_size)) & ((1u << f->green_size) - 1)) << f->green_pos;
    if (f->blue_size)
        v |= ((b >> (8 - f->blue_size)) & ((1u << f->blue_size) - 1)) << f->blue_pos;
    return v;
}

static void fb_fill_rect(u32 x, u32 y, u32 w, u32 h, u32 color)
{
    u8 *base = __va(fb.addr);
    u32 packed = fb_pack(&fb, color);

    for (u32 row = 0; row < h; row++) {
        u8 *line = base + (u64)(y + row) * fb.pitch + (u64)x * (fb.bpp / 8);
        for (u32 col = 0; col < w; col++) {
            if (fb.bpp == 32)
                ((u32 *)line)[col] = packed;
            else if (fb.bpp == 24) {
                line[col * 3 + 0] = packed & 0xFF;
                line[col * 3 + 1] = (packed >> 8) & 0xFF;
                line[col * 3 + 2] = (packed >> 16) & 0xFF;
            } else if (fb.bpp == 16)
                ((u16 *)line)[col] = (u16)packed;
        }
    }
}

static void fb_draw_glyph_scale(u32 cx, u32 cy, char ch, u32 fg, u32 bg, u32 scale)
{
    u8 *base = __va(fb.addr);
    u32 fgv = fb_pack(&fb, fg);
    u32 bgv = fb_pack(&fb, bg);
    u32 idx = (u8)ch - FONT8X16_FIRST;

    if ((u8)ch < FONT8X16_FIRST || (u8)ch > FONT8X16_LAST)
        idx = '?' - FONT8X16_FIRST;

    for (u32 row = 0; row < FONT_H; row++) {
        u8 bits = font8x16[idx][row];
        for (u32 col = 0; col < FONT_W; col++) {
            u32 v = (bits & (0x80 >> col)) ? fgv : bgv;
            for (u32 sy = 0; sy < scale; sy++) {
                u32 y = cy + row * scale + sy;
                u8 *line = base + (u64)y * fb.pitch;
                if (y >= fb.height)
                    continue;
                for (u32 sx = 0; sx < scale; sx++) {
                    u32 x = cx + col * scale + sx;
                    if (x >= fb.width)
                        continue;
                    if (fb.bpp == 32)
                        ((u32 *)line)[x] = v;
                    else if (fb.bpp == 24) {
                        line[x * 3 + 0] = v & 0xFF;
                        line[x * 3 + 1] = (v >> 8) & 0xFF;
                        line[x * 3 + 2] = (v >> 16) & 0xFF;
                    } else if (fb.bpp == 16)
                        ((u16 *)line)[x] = (u16)v;
                }
            }
        }
    }
}

/* Antialiased 16x32 console glyphs for 2x framebuffer scale.  Each glyph is
 * composited into an opaque cell so scrolling/backspace always erase the
 * previous glyph completely, while edge pixels keep grayscale coverage. */
static void fb_draw_glyph_aa2(u32 cx, u32 cy, char ch, u32 fg, u32 bg)
{
    u8 *base = __va(fb.addr);
    u32 idx = (u8)ch - FONT_AA2_FIRST;
    const u8 *mask;
    u32 fr = (fg >> 16) & 0xFF, fg8 = (fg >> 8) & 0xFF, fbv = fg & 0xFF;
    u32 br = (bg >> 16) & 0xFF, bg8 = (bg >> 8) & 0xFF, bbv = bg & 0xFF;
    u32 packed_fg = fb_pack(&fb, fg);

    if ((u8)ch < FONT_AA2_FIRST || (u8)ch > FONT_AA2_LAST)
        idx = '?' - FONT_AA2_FIRST;
    mask = font_aa2_bitmap[idx];
    for (u32 row = 0; row < FONT_AA2_CELL_H; row++) {
        u32 y = cy + row;

        if (y >= fb.height)
            continue;
        for (u32 col = 0; col < FONT_AA2_CELL_W; col++) {
            u32 x = cx + col;
            u32 a = mask[row * FONT_AA2_CELL_W + col];
            u32 v;

            if (x >= fb.width)
                continue;
            if (a >= 255) {
                v = packed_fg;
            } else if (!a) {
                v = fb_pack(&fb, bg);
            } else {
                u32 r = (fr * a + br * (255 - a)) / 255;
                u32 g = (fg8 * a + bg8 * (255 - a)) / 255;
                u32 b = (fbv * a + bbv * (255 - a)) / 255;

                v = fb_pack(&fb, (r << 16) | (g << 8) | b);
            }
            if (fb.bpp == 32) {
                ((u32 *)(base + (u64)y * fb.pitch))[x] = v;
            } else if (fb.bpp == 24) {
                u8 *line = base + (u64)y * fb.pitch + (u64)x * 3;

                line[0] = v & 0xFF;
                line[1] = (v >> 8) & 0xFF;
                line[2] = (v >> 16) & 0xFF;
            } else if (fb.bpp == 16) {
                ((u16 *)(base + (u64)y * fb.pitch))[x] = (u16)v;
            }
        }
    }
}

static void fb_draw_glyph(u32 cx, u32 cy, char ch, u32 fg, u32 bg)
{
    if (fb_scale == 2) {
        fb_draw_glyph_aa2(cx, cy, ch, fg, bg);
        return;
    }
    fb_draw_glyph_scale(cx, cy, ch, fg, bg, fb_scale);
}

#define BRAND_IVORY 0x00F3E8D0u
#define BRAND_INK   0x00171A1Fu
#define BRAND_RED   0x00C63C2Fu
#define BRAND_BRASS_LIT 0x00D9B579u

static void fb_hline(s32 x, s32 y, s32 w, u32 color)
{
    u8 *base = __va(fb.addr);
    u32 packed = fb_pack(&fb, color);

    if (y < 0 || (u32)y >= fb.height)
        return;
    if (x < 0) {
        w += x;
        x = 0;
    }
    if ((u32)x >= fb.width || w <= 0)
        return;
    if (x + w > (s32)fb.width)
        w = (s32)fb.width - x;
    {
        u8 *line = base + (u64)y * fb.pitch;

        for (s32 i = 0; i < w; i++) {
            s32 px = x + i;

            if (fb.bpp == 32)
                ((u32 *)line)[px] = packed;
            else if (fb.bpp == 24) {
                line[px * 3 + 0] = packed & 0xFF;
                line[px * 3 + 1] = (packed >> 8) & 0xFF;
                line[px * 3 + 2] = (packed >> 16) & 0xFF;
            } else if (fb.bpp == 16)
                ((u16 *)line)[px] = (u16)packed;
        }
    }
}

static s32 brand_isqrt(u64 v)
{
    u64 r = 0;
    u64 bit = 1ull << 46;

    if (!v)
        return 0;
    while (bit > v)
        bit >>= 2;
    while (bit) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return (s32)r;
}

static void fb_disk(s32 cx, s32 cy, s32 r, u32 color)
{
    if (r <= 0)
        return;
    for (s32 dy = -r; dy <= r; dy++) {
        s32 dx = brand_isqrt((u64)r * (u64)r - (u64)dy * (u64)dy);

        fb_hline(cx - dx, cy + dy, dx * 2 + 1, color);
    }
}

struct brand_pt {
    s32 x;
    s32 y;
};

static void fb_poly(const struct brand_pt *pts, u32 n, u32 color)
{
    s32 ymin = pts[0].y, ymax = pts[0].y;

    for (u32 i = 1; i < n; i++) {
        if (pts[i].y < ymin)
            ymin = pts[i].y;
        if (pts[i].y > ymax)
            ymax = pts[i].y;
    }
    for (s32 y = ymin; y <= ymax; y++) {
        s32 xs[12];
        u32 nx = 0;

        for (u32 i = 0; i < n && nx + 1 < 12; i++) {
            const struct brand_pt *a = &pts[i];
            const struct brand_pt *b = &pts[(i + 1) % n];
            s32 lo = a->y < b->y ? a->y : b->y;
            s32 hi = a->y < b->y ? b->y : a->y;

            if (y < lo || y > hi || a->y == b->y)
                continue;
            xs[nx++] = a->x + (b->x - a->x) * (y - a->y) / (b->y - a->y);
        }
        for (u32 i = 0; i < nx; i++) {
            for (u32 j = i + 1; j < nx; j++) {
                if (xs[j] < xs[i]) {
                    s32 t = xs[i];

                    xs[i] = xs[j];
                    xs[j] = t;
                }
            }
        }
        for (u32 i = 0; i + 1 < nx; i += 2)
            fb_hline(xs[i], y, xs[i + 1] - xs[i] + 1, color);
    }
}

static s32 brand_sx(s32 ox, s32 v, u32 d)
{
    return ox + (s32)(((s64)v - 256) * (s64)d / 512);
}

static void fb_text_scaled(u32 x, u32 y, const char *s, u32 fg, u32 bg, u32 scale, u32 gap)
{
    for (u32 i = 0; s[i]; i++)
        fb_draw_glyph_scale(x + i * (FONT_W * scale + gap), y, s[i], fg, bg, scale);
}

bool console_brand_banner(void)
{
    static const struct brand_pt f_stem[] = {
        { 176, 150 }, { 238, 150 }, { 238, 358 }, { 176, 358 },
    };
    static const struct brand_pt f_top[] = {
        { 238, 150 }, { 358, 150 }, { 336, 208 }, { 238, 208 },
    };
    static const struct brand_pt f_mid[] = {
        { 238, 238 }, { 324, 238 }, { 302, 296 }, { 238, 296 },
    };
    struct brand_pt pts[4];
    u32 cell, d, x0, y0, ox, oy;
    u32 ink;
    u32 word_scale;
    u32 fs;
    u32 tx;

    if (!fb_ready)
        return false;

    cell = FONT_H * fb_scale;
    d = cell * 7;
    if (d > fb.width / 3)
        d = fb.width / 3;
    if (d > fb.height / 2)
        d = fb.height / 2;
    if (d < cell * 3)
        return false;

    x0 = cell / 2;
    y0 = fb_cy * cell;
    if (y0 + d + cell * 2 > fb.height) {
        fb_fill_rect(0, 0, fb.width, fb.height, fb_bg);
        fb_cx = 0;
        fb_cy = 0;
        y0 = 0;
    }

    ox = x0 + d / 2;
    oy = y0 + d / 2;
    ink = (u32)((u64)d * 247 / 512);

    fb_disk(ox, oy, (s32)ink, BRAND_INK);
    fb_disk(ox, oy, (s32)((u64)d * 238 / 512), BRAND_IVORY);
    fb_disk(ox, oy, (s32)((u64)d * 206 / 512), BRAND_RED);
    fb_disk(ox, oy, (s32)((u64)d * 191 / 512), BRAND_IVORY);
    fb_disk(ox, oy, (s32)((u64)d * 188 / 512), BRAND_RED);

    for (u32 i = 0; i < 4; i++) {
        pts[i].x = brand_sx(ox, f_stem[i].x, d);
        pts[i].y = brand_sx(oy, f_stem[i].y, d);
    }
    fb_poly(pts, 4, BRAND_IVORY);
    for (u32 i = 0; i < 4; i++) {
        pts[i].x = brand_sx(ox, f_top[i].x, d);
        pts[i].y = brand_sx(oy, f_top[i].y, d);
    }
    fb_poly(pts, 4, BRAND_IVORY);
    for (u32 i = 0; i < 4; i++) {
        pts[i].x = brand_sx(ox, f_mid[i].x, d);
        pts[i].y = brand_sx(oy, f_mid[i].y, d);
    }
    fb_poly(pts, 4, BRAND_IVORY);

    word_scale = d / 38;
    if (word_scale < 3)
        word_scale = 3;
    fs = d / 100;
    if (fs < fb_scale)
        fs = fb_scale;
    tx = x0 + d + d / 6;
    {
        u32 rule_w = FONT_W * word_scale * 6;
        s32 wy = (s32)y0 + (s32)(d / 8);
        s32 ry = wy + (s32)(FONT_H * word_scale) + (s32)(d / 24);
        s32 ty = ry + (s32)(d / 24);

        if (tx + rule_w > fb.width)
            rule_w = fb.width > tx ? fb.width - tx : 0;
        if (ty + (s32)(FONT_H * fs) > (s32)(y0 + d))
            ty = (s32)(y0 + d) - (s32)(FONT_H * fs);
        fb_text_scaled(tx, (u32)wy, "FREAX", BRAND_IVORY, fb_bg, word_scale,
                       word_scale * 2);
        for (u32 t = 0; t < (d / 112 + 1); t++)
            fb_hline((s32)tx, ry + (s32)t, (s32)rule_w, BRAND_RED);
        fb_text_scaled(tx, (u32)ty, "FREE + FREAK", BRAND_BRASS_LIT, fb_bg, fs,
                       fs);
    }

    fb_cx = 0;
    fb_cy = (y0 + d + cell - 1) / cell;
    fb_scroll_to_cursor();
    return true;
}

static u32 splash_blend(u32 fg, u32 bg, u32 a)
{
    u32 fr = (fg >> 16) & 0xFF, fg8 = (fg >> 8) & 0xFF, fb8 = fg & 0xFF;
    u32 br = (bg >> 16) & 0xFF, bg8 = (bg >> 8) & 0xFF, bb = bg & 0xFF;
    u32 r = (fr * a + br * (255 - a)) / 255;
    u32 g = (fg8 * a + bg8 * (255 - a)) / 255;
    u32 b = (fb8 * a + bb * (255 - a)) / 255;

    return (r << 16) | (g << 8) | b;
}

static void fb_text_scaled_clear(u32 x, u32 y, const char *s, u32 fg,
                                 u32 scale, u32 gap)
{
    for (u32 i = 0; s[i]; i++) {
        u8 ch = (u8)s[i];
        u32 idx = ch - FONT8X16_FIRST;

        if (ch < FONT8X16_FIRST || ch > FONT8X16_LAST)
            idx = '?' - FONT8X16_FIRST;
        for (u32 row = 0; row < FONT_H; row++) {
            u8 bits = font8x16[idx][row];

            for (u32 col = 0; col < FONT_W; col++) {
                if (bits & (0x80 >> col))
                    fb_fill_rect(x + i * (FONT_W * scale + gap) + col * scale,
                                 y + row * scale, scale, scale, fg);
            }
        }
    }
}

static void fb_draw_glyph_aa2_scaled(u32 cx, u32 cy, char ch, u32 fg,
                                     u32 scale)
{
    u32 idx = (u8)ch - FONT_AA2_FIRST;
    const u8 *mask;

    if ((u8)ch < FONT_AA2_FIRST || (u8)ch > FONT_AA2_LAST)
        idx = '?' - FONT_AA2_FIRST;
    mask = font_aa2_bitmap[idx];
    for (u32 row = 0; row < FONT_AA2_CELL_H; row++) {
        u32 y = cy + row * scale;

        for (u32 col = 0; col < FONT_AA2_CELL_W; col++) {
            u32 a = mask[row * FONT_AA2_CELL_W + col];
            u32 color;

            if (!a)
                continue;
            color = a >= 255 ? fg : splash_blend(fg, 0, a);
            fb_fill_rect(cx + col * scale, y, scale, scale, color);
        }
    }
}

static void splash_hgs_logo(u32 cx, u32 y, u32 scale)
{
    int x0 = (int)cx - (int)(HGS_LOGO_W * scale / 2);

    for (u32 row = 0; row < HGS_LOGO_H; row++) {
        u32 col = 0;

        while (col < HGS_LOGO_W) {
            u32 px = hgs_logo_pixels[row * HGS_LOGO_W + col];
            u32 a = px >> 24;
            u32 color;
            u32 run = 1;

            if (!a) {
                col++;
                continue;
            }
            color = splash_blend(px & 0xFFFFFFu, 0, a);
            while (col + run < HGS_LOGO_W) {
                u32 np = hgs_logo_pixels[row * HGS_LOGO_W + col + run];
                u32 na = np >> 24;
                u32 nc;

                if (!na)
                    break;
                nc = splash_blend(np & 0xFFFFFFu, 0, na);
                if (nc != color)
                    break;
                run++;
            }
            fb_fill_rect((u32)(x0 + (int)(col * scale)),
                         y + row * scale, run * scale, scale, color);
            col += run;
        }
    }
}

static void splash_ring_draw(int frame)
{
    static const u32 tail[4] = {
        0x00C8D0DAu, 0x008792A0u, 0x004A5360u, 0x0020252Cu
    };
    int head;

    if (splash_ring_r <= 0)
        return;
    head = (frame * 2) % SPLASH_RING_N;
    for (int i = 0; i < SPLASH_RING_N; i++) {
        int x = splash_ring_cx + splash_ring_r * splash_ring_x[i] / 1024;
        int y = splash_ring_cy + splash_ring_r * splash_ring_y[i] / 1024;

        fb_fill_rect((u32)(x - 5), (u32)(y - 5), 10, 10, 0);
    }
    for (int i = 0; i < SPLASH_RING_N; i++) {
        int dist = (head - i + SPLASH_RING_N * 2) % SPLASH_RING_N;
        int x, y;
        u32 color;

        if (dist >= 20)
            continue;
        x = splash_ring_cx + splash_ring_r * splash_ring_x[i] / 1024;
        y = splash_ring_cy + splash_ring_r * splash_ring_y[i] / 1024;
        color = dist == 0 ? 0x00FFFFFFu :
                tail[dist < 4 ? 0 : dist < 9 ? 1 : dist < 15 ? 2 : 3];
        fb_disk(x, y, dist == 0 ? 4 : 3, color);
    }
}

bool console_boot_splash_start(void)
{
    static const struct brand_pt f_stem[] = {
        { 176, 150 }, { 238, 150 }, { 238, 358 }, { 176, 358 },
    };
    static const struct brand_pt f_top[] = {
        { 238, 150 }, { 358, 150 }, { 336, 208 }, { 238, 208 },
    };
    static const struct brand_pt f_mid[] = {
        { 238, 238 }, { 324, 238 }, { 302, 296 }, { 238, 296 },
    };
    struct brand_pt pts[4];
    u32 w, h, d, title_scale, title_h, sub_scale, sub_h, hgs_h, total, y;
    u32 x, tw, title_gap, title_cw;
    const char *title = "FREAX";
    const char *starting = "Starting Freax...";
    s32 ox, oy, ink;

    if (!fb_ready)
        return false;
    w = fb.width;
    h = fb.height;
    d = w / 6;
    if (h / 5 < d)
        d = h / 5;
    if (d < 96)
        d = 96;
    if (d > 240)
        d = 240;
    title_scale = d >= 180 ? 2 : 1;
    title_cw = FONT_AA2_CELL_W * title_scale;
    title_gap = title_scale * 5;
    title_h = FONT_AA2_CELL_H * title_scale;
    sub_scale = d >= 180 ? 2 : 1;
    sub_h = FONT_H * sub_scale;
    hgs_h = HGS_LOGO_H * 2;
    total = d + 34 + title_h + 18 + hgs_h + 28 + sub_h;
    fb_fill_rect(0, 0, w, h, 0);
    y = total < h ? (h - total) / 2 : 8;
    if (y < 8)
        y = 8;
    ox = (s32)(w / 2);
    oy = (s32)(y + d / 2);
    ink = (s32)((u64)d * 247 / 512);
    fb_disk(ox, oy, ink, BRAND_INK);
    fb_disk(ox, oy, (s32)((u64)d * 238 / 512), BRAND_IVORY);
    fb_disk(ox, oy, (s32)((u64)d * 206 / 512), BRAND_RED);
    fb_disk(ox, oy, (s32)((u64)d * 191 / 512), BRAND_IVORY);
    fb_disk(ox, oy, (s32)((u64)d * 188 / 512), BRAND_RED);
    for (u32 i = 0; i < 4; i++) {
        pts[i].x = brand_sx(ox, f_stem[i].x, d);
        pts[i].y = brand_sx(oy, f_stem[i].y, d);
    }
    fb_poly(pts, 4, BRAND_IVORY);
    for (u32 i = 0; i < 4; i++) {
        pts[i].x = brand_sx(ox, f_top[i].x, d);
        pts[i].y = brand_sx(oy, f_top[i].y, d);
    }
    fb_poly(pts, 4, BRAND_IVORY);
    for (u32 i = 0; i < 4; i++) {
        pts[i].x = brand_sx(ox, f_mid[i].x, d);
        pts[i].y = brand_sx(oy, f_mid[i].y, d);
    }
    fb_poly(pts, 4, BRAND_IVORY);
    splash_ring_cx = (int)(w / 2);
    splash_ring_cy = (int)(y + d / 2);
    splash_ring_r = (int)(d / 2 + 20);
    splash_frame = 0;
    splash_ring_draw(0);
    y += d + 34;
    tw = (u32)5 * title_cw + (u32)4 * title_gap;
    x = tw < w ? (w - tw) / 2 : 0;
    for (u32 i = 0; i < 5; i++)
        fb_draw_glyph_aa2_scaled(x + i * (title_cw + title_gap), y,
                                 title[i], BRAND_IVORY, title_scale);
    y += title_h + 18;
    splash_hgs_logo(w / 2, y, 2);
    y += hgs_h + 28;
    tw = (u32)18 * (FONT_W * sub_scale + sub_scale) - sub_scale;
    x = tw < w ? (w - tw) / 2 : 0;
    fb_text_scaled_clear(x, y, starting, 0x00A7B4C4u, sub_scale, sub_scale);
    boot_splash = true;
    return true;
}

void console_boot_splash_spin(void)
{
    u64 flags;

    if (!boot_splash || fb_hold)
        return;
    flags = spin_lock_irqsave(&console_lock);
    if (boot_splash && !fb_hold) {
        splash_frame++;
        splash_ring_draw(splash_frame);
    }
    spin_unlock_irqrestore(&console_lock, flags);
}

bool console_boot_splash_active(void)
{
    return boot_splash && !fb_hold;
}

static const char status_tag[] = " Freax ";

static void vga_status(void)
{
    volatile u16 *vga = (volatile u16 *)__va(VGA_BASE);
    u32 row = VGA_ROWS - 1;

    for (u32 i = 0; i < VGA_COLS; i++) {
        char c = (i < sizeof(status_tag) - 1) ? status_tag[i] : ' ';

        vga[row * VGA_COLS + i] = (u16)(0x1F << 8) | (u8)c;
    }
}

static void fb_scroll(void)
{
    u8 *base = __va(fb.addr);
    u64 line_bytes = (u64)fb.pitch * FONT_H * fb_scale;
    u64 total = (u64)fb.pitch * fb.height;

    memmove(base, base + line_bytes, total - line_bytes);
    fb_fill_rect(0, fb.height - FONT_H * fb_scale, fb.width, FONT_H * fb_scale, fb_bg);
}

static void fb_draw_cjk(u32 cx, u32 cy, u32 cp, u32 fg, u32 bg)
{
    u8 *base = __va(fb.addr);
    u32 fgv = fb_pack(&fb, fg);
    u32 bgv = fb_pack(&fb, bg);
    const struct cjk_glyph *g = NULL;

    for (u32 i = 0; i < CJK_GLYPH_COUNT; i++) {
        if (cjk_glyphs[i].codepoint == cp) {
            g = &cjk_glyphs[i];
            break;
        }
    }
    for (u32 row = 0; row < FONT_H; row++) {
        u16 bits = g ? g->rows[row] : 0x7E7E;

        for (u32 col = 0; col < 16; col++) {
            u32 v = (bits & (0x8000 >> col)) ? fgv : bgv;
            for (u32 sy = 0; sy < fb_scale; sy++) {
                u32 y = cy * FONT_H * fb_scale + row * fb_scale + sy;
                u8 *line = base + (u64)y * fb.pitch;
                if (y >= fb.height)
                    continue;
                for (u32 sx = 0; sx < fb_scale; sx++) {
                    u32 x = cx * FONT_W * fb_scale + col * fb_scale + sx;
                    if (x >= fb.width)
                        continue;
                    if (fb.bpp == 32)
                        ((u32 *)line)[x] = v;
                    else if (fb.bpp == 24) {
                        line[x * 3 + 0] = v & 0xFF;
                        line[x * 3 + 1] = (v >> 8) & 0xFF;
                        line[x * 3 + 2] = (v >> 16) & 0xFF;
                    } else if (fb.bpp == 16)
                        ((u16 *)line)[x] = (u16)v;
                }
            }
        }
    }
}

static void fb_scroll_to_cursor(void)
{
    while (fb_cy >= fb_rows) {
        fb_scroll();
        fb_cy--;
    }
}

/* ---- Framebuffer TTY escape/colour engine --------------------------- */
/* The kernel console understands the SGR subset used by modern CLI tools:
 * 16-colour, 256-colour and 24-bit foreground/background, reset, cursor
 * movement, erase-display/line and save/restore cursor.  Unsupported
 * sequences are consumed cleanly instead of being printed as glyphs. */
#define ANSI_MAX_ARGS 8
static int ansi_state;       /* 0 text, 1 ESC, 2 CSI, 3 OSC */
static int ansi_esc_pending; /* saw ESC inside OSC (possible ST) */
static int ansi_n;
static int ansi_args[ANSI_MAX_ARGS];
static int ansi_cur;
static int ansi_have;
static int ansi_private;
static u32 ansi_saved_cx;
static u32 ansi_saved_cy;

static const u32 ansi_palette[16] = {
    0x0012141Au, 0x00D9483Bu, 0x0037B24Au, 0x00D6A243u,
    0x003E7BD6u, 0x00B45BD6u, 0x002DB8B8u, 0x00D0D4D8u,
    0x00707882u, 0x00FF6B5Eu, 0x004FE06Au, 0x00FFD166u,
    0x005EA8FFu, 0x00D98BFFu, 0x0058E1E1u, 0x00FFFFFFu,
};

static u32 ansi_color256(int v)
{
    static const u8 levels[6] = { 0, 95, 135, 175, 215, 255 };

    if (v < 0)
        v = 0;
    if (v < 16)
        return ansi_palette[v];
    if (v < 232) {
        int n = v - 16;
        u32 r = levels[n / 36];
        u32 g = levels[(n / 6) % 6];
        u32 b = levels[n % 6];

        return (r << 16) | (g << 8) | b;
    }
    if (v > 255)
        v = 255;
    {
        u32 g = (u32)(8 + (v - 232) * 10);

        return (g << 16) | (g << 8) | g;
    }
}

static void fb_fill_cells(u32 c0, u32 r0, u32 c1, u32 r1)
{
    u32 cw = FONT_W * fb_scale;
    u32 ch = FONT_H * fb_scale;
    u32 px0;
    u32 py0;
    u32 px1;
    u32 py1;

    if (c1 > fb_cols)
        c1 = fb_cols;
    if (r1 > fb_rows)
        r1 = fb_rows;
    if (c0 >= c1 || r0 >= r1)
        return;
    px0 = c0 * cw;
    py0 = r0 * ch;
    px1 = c1 * cw;
    py1 = r1 * ch;
    if (px1 > fb.width)
        px1 = fb.width;
    if (py1 > fb.height)
        py1 = fb.height;
    if (px1 > px0 && py1 > py0)
        fb_fill_rect(px0, py0, px1 - px0, py1 - py0, fb_bg);
}

static void fb_ansi_sgr(void)
{
    int i = 0;

    if (ansi_n == 0) {
        fb_fg = fb_def_fg;
        fb_bg = fb_def_bg;
        return;
    }
    while (i < ansi_n) {
        int v = ansi_args[i++];

        if (v == 0) {
            fb_fg = fb_def_fg;
            fb_bg = fb_def_bg;
        } else if (v == 39) {
            fb_fg = fb_def_fg;
        } else if (v == 49) {
            fb_bg = fb_def_bg;
        } else if (v >= 30 && v <= 37) {
            fb_fg = ansi_palette[v - 30];
        } else if (v >= 90 && v <= 97) {
            fb_fg = ansi_palette[8 + v - 90];
        } else if (v >= 40 && v <= 47) {
            fb_bg = ansi_palette[v - 40];
        } else if (v >= 100 && v <= 107) {
            fb_bg = ansi_palette[8 + v - 100];
        } else if ((v == 38 || v == 48) && i < ansi_n) {
            u32 color = 0;
            int mode = ansi_args[i++];

            if (mode == 5 && i < ansi_n) {
                color = ansi_color256(ansi_args[i++]);
            } else if (mode == 2 && i + 2 < ansi_n) {
                int r = ansi_args[i++];
                int g = ansi_args[i++];
                int b = ansi_args[i++];

                if (r < 0) r = 0;
                if (r > 255) r = 255;
                if (g < 0) g = 0;
                if (g > 255) g = 255;
                if (b < 0) b = 0;
                if (b > 255) b = 255;
                color = ((u32)r << 16) | ((u32)g << 8) | (u32)b;
            } else {
                continue;
            }
            if (v == 38)
                fb_fg = color;
            else
                fb_bg = color;
        } else if (v == 7) {
            u32 t = fb_fg;

            fb_fg = fb_bg;
            fb_bg = t;
        }
    }
}

static int ansi_arg(int index, int fallback)
{
    if (index >= ansi_n)
        return fallback;
    return ansi_args[index];
}

static void fb_ansi_exec(char final)
{
    int a = ansi_arg(0, 0);
    int rows = (int)fb_rows;
    int cols = (int)fb_cols;

    if (rows < 1) rows = 1;
    if (cols < 1) cols = 1;
    fb_scroll_to_cursor();
    switch (final) {
    case 'm':
        fb_ansi_sgr();
        break;
    case 'J':
        if (a == 2 || a == 3) {
            fb_fill_rect(0, 0, fb.width, fb.height, fb_bg);
            fb_cx = 0;
            fb_cy = 0;
        } else if (a == 0) {
            fb_fill_cells(fb_cx, fb_cy, fb_cols, fb_cy + 1);
            fb_fill_cells(0, fb_cy + 1, fb_cols, fb_rows);
        } else if (a == 1) {
            fb_fill_cells(0, 0, fb_cols, fb_cy);
            fb_fill_cells(0, fb_cy, fb_cx + 1, fb_cy + 1);
        }
        break;
    case 'K':
        if (a == 2) {
            fb_fill_cells(0, fb_cy, fb_cols, fb_cy + 1);
        } else if (a == 0) {
            fb_fill_cells(fb_cx, fb_cy, fb_cols, fb_cy + 1);
        } else if (a == 1) {
            fb_fill_cells(0, fb_cy, fb_cx + 1, fb_cy + 1);
        }
        break;
    case 'H':
    case 'f': {
        int row = ansi_n > 0 ? ansi_arg(0, 1) : 1;
        int col = ansi_n > 1 ? ansi_arg(1, 1) : 1;

        if (row < 1) row = 1;
        if (col < 1) col = 1;
        if (row > rows) row = rows;
        if (col > cols) col = cols;
        fb_cy = (u32)(row - 1);
        fb_cx = (u32)(col - 1);
        break;
    }
    case 'A':
        if (a < 1) a = 1;
        fb_cy = fb_cy > (u32)a ? fb_cy - (u32)a : 0;
        break;
    case 'B':
        if (a < 1) a = 1;
        fb_cy += (u32)a;
        if (fb_cy >= fb_rows) fb_cy = fb_rows ? fb_rows - 1 : 0;
        break;
    case 'C':
        if (a < 1) a = 1;
        fb_cx += (u32)a;
        if (fb_cx >= fb_cols) fb_cx = fb_cols ? fb_cols - 1 : 0;
        break;
    case 'D':
        if (a < 1) a = 1;
        fb_cx = fb_cx > (u32)a ? fb_cx - (u32)a : 0;
        break;
    case 'G':
        if (a < 1) a = 1;
        if (a > cols) a = cols;
        fb_cx = (u32)(a - 1);
        break;
    case 'd':
        if (a < 1) a = 1;
        if (a > rows) a = rows;
        fb_cy = (u32)(a - 1);
        break;
    case 's':
        ansi_saved_cx = fb_cx;
        ansi_saved_cy = fb_cy;
        break;
    case 'u':
        fb_cx = ansi_saved_cx;
        fb_cy = ansi_saved_cy;
        break;
    default:
        break;
    }
}

static void ansi_reset(void)
{
    ansi_state = 0;
    ansi_esc_pending = 0;
    ansi_n = 0;
    ansi_cur = 0;
    ansi_have = 0;
    ansi_private = 0;
}

/* Returns 1 when the byte belongs to an escape sequence. */
static int fb_ansi_byte(u8 b)
{
    if (ansi_state == 0) {
        if (b == 0x1b) {
            ansi_state = 1;
            return 1;
        }
        return 0;
    }
    if (ansi_state == 1) {
        if (b == '[') {
            ansi_state = 2;
            ansi_n = 0;
            ansi_cur = 0;
            ansi_have = 0;
            ansi_private = 0;
        } else if (b == ']') {
            ansi_state = 3;
            ansi_esc_pending = 0;
        } else if (b == 0x1b) {
            ansi_state = 1;
        } else {
            ansi_reset();
        }
        return 1;
    }
    if (ansi_state == 3) {
        if (b == 0x07) {
            ansi_reset();
        } else if (b == 0x1b) {
            ansi_esc_pending = 1;
        } else if (ansi_esc_pending && b == '\\') {
            ansi_reset();
        } else {
            ansi_esc_pending = 0;
        }
        return 1;
    }
    /* CSI parameter bytes */
    if (b >= '0' && b <= '9') {
        if (ansi_cur < 100000)
            ansi_cur = ansi_cur * 10 + (int)(b - '0');
        ansi_have = 1;
        return 1;
    }
    if (b == '?') {
        ansi_private = 1;
        return 1;
    }
    if (b == ';' || b == ':') {
        if (ansi_n < ANSI_MAX_ARGS)
            ansi_args[ansi_n++] = ansi_have ? ansi_cur : 0;
        ansi_cur = 0;
        ansi_have = 0;
        return 1;
    }
    if (b >= 0x40 && b <= 0x7e) {
        if ((ansi_have || ansi_n > 0) && ansi_n < ANSI_MAX_ARGS)
            ansi_args[ansi_n++] = ansi_have ? ansi_cur : 0;
        if (!ansi_private)
            fb_ansi_exec((char)b);
        ansi_reset();
        return 1;
    }
    if (b == 0x1b) {
        ansi_reset();
        ansi_state = 1;
        return 1;
    }
    return 1;
}

static void fb_putc_raw(char c)
{
    if (!fb_ready)
        return;
    fb_scroll_to_cursor();
    if (c == '\b') {
        if (fb_cx > 0) {
            fb_cx--;
        } else if (fb_cy > 0) {
            fb_cy--;
            fb_cx = fb_cols ? fb_cols - 1 : 0;
        }
        fb_draw_glyph(fb_cx * FONT_W * fb_scale, fb_cy * FONT_H * fb_scale,
                      ' ', fb_fg, fb_bg);
        return;
    }
    if (c == '\n') {
        fb_cx = 0;
        fb_cy++;
    } else if (c == '\r') {
        fb_cx = 0;
    } else if (c == '\t') {
        fb_cx = (fb_cx + 8) & ~7u;
    } else {
        fb_draw_glyph(fb_cx * FONT_W * fb_scale, fb_cy * FONT_H * fb_scale, c, fb_fg, fb_bg);
        fb_cx++;
    }
    if (fb_cx >= fb_cols) {
        fb_cx = 0;
        fb_cy++;
    }
    fb_scroll_to_cursor();
    (void)fb_scroll_px;
}

void console_set_fb_hold(bool on)
{
    fb_hold = on;
    if (on)
        boot_splash = false;
}

bool console_fb_is_held(void)
{
    return fb_hold;
}

static void fb_putc(char c)
{
    static u32 cp;
    static u32 need;

    u8 b = (u8)c;

    if (fb_hold || boot_splash)
        return;
    if (fb_ansi_byte(b))
        return;
    if (need == 0) {
        if (b < 0x80) {
            fb_putc_raw(c);
            return;
        }
        if ((b & 0xE0) == 0xC0) {
            cp = b & 0x1F;
            need = 1;
        } else if ((b & 0xF0) == 0xE0) {
            cp = b & 0x0F;
            need = 2;
        } else if ((b & 0xF8) == 0xF0) {
            cp = b & 0x07;
            need = 3;
        } else {
            fb_putc_raw('?');
        }
        return;
    }
    cp = (cp << 6) | (b & 0x3F);
    need--;
    if (need == 0) {
        if (fb_ready && cp >= 0x80) {
            if (fb_cx + 2 >= fb_cols) {
                fb_cx = 0;
                fb_cy++;
            }
            fb_scroll_to_cursor();
            fb_draw_cjk(fb_cx, fb_cy, cp, fb_fg, fb_bg);
            fb_cx += 2;
            fb_scroll_to_cursor();
        } else {
            fb_putc_raw((char)cp);
        }
    }
}

static void vga_putc(char c)
{
    volatile u16 *vga = (volatile u16 *)__va(VGA_BASE);

    if (!vga_ready)
        return;
    if ((u8)c >= 0x80)
        return;
    if (c == '\n') {
        vga_cx = 0;
        vga_cy++;
    } else if (c == '\r') {
        vga_cx = 0;
    } else if (c == '\t') {
        vga_cx = (vga_cx + 8) & ~7u;
    } else {
        vga[vga_cy * VGA_COLS + vga_cx] = (u16)(VGA_ATTR << 8) | (u8)c;
        vga_cx++;
    }
    if (vga_cx >= VGA_COLS) {
        vga_cx = 0;
        vga_cy++;
    }
    if (vga_cy >= VGA_ROWS - 1) {
        for (u32 i = 0; i < (VGA_ROWS - 2) * VGA_COLS; i++)
            vga[i] = vga[i + VGA_COLS];
        for (u32 i = 0; i < VGA_COLS; i++)
            vga[(VGA_ROWS - 1) * VGA_COLS + i] = (u16)(VGA_ATTR << 8) | ' ';
        vga_cy = VGA_ROWS - 2;
        vga_status();
    }
}

static void stop_line(u32 x, u32 y, const char *s, u32 color, u32 scale,
                      u32 max_chars)
{
    char line[192];
    u32 n = 0;

    while (s[n] && s[n] != '\n' && s[n] != '\r' &&
           n < max_chars && n + 1 < sizeof(line)) {
        line[n] = s[n];
        n++;
    }
    line[n] = 0;
    fb_text_scaled(x, y, line, color, 0x00090c10, scale, 1);
}

void console_stop_page(const char *code, const char *title, const char *reason,
                       const char *info)
{
    u32 body = fb.width >= 1600 ? 2 : 1;
    u32 title_scale = fb.width >= 1600 ? 3 : 2;
    u32 code_scale = fb.width >= 1600 ? 5 : 3;
    u32 x = 48;
    u32 y = 48;

    if (!fb_ready)
        return;

    fb_fill_rect(0, 0, fb.width, fb.height, 0x00090c10);
    fb_fill_rect(0, 0, 8, fb.height, 0x00d9483b);
    fb_fill_rect(x, y + 8, fb.width - x - 48, 2, 0x0026303b);
    stop_line(x, y, "FREAX", 0x00e8eef5, body, 20);
    stop_line(x + 92, y, "STOP", 0x00d9483b, body, 8);
    y += 56 * body / 2;
    stop_line(x, y, code ? code : "FX-PANIC-9999", 0x00e2574a, code_scale, 32);
    y += 44 * code_scale / 3;
    stop_line(x, y, title ? title : "Kernel stopped", 0x00e8eef5,
              title_scale, 40);
    y += 34 * title_scale / 2;
    stop_line(x, y, reason ? reason : "Unrecoverable kernel error", 0x00aab4c0,
              body, 100);
    y += 24 * body;
    if (info) {
        const char *p = info;
        while (*p && y + 20 * body < fb.height - 80) {
            u32 n = 0;
            while (p[n] && p[n] != '\n' && n < 130)
                n++;
            stop_line(x, y, p, 0x00aab4c0, body, 130);
            y += 20 * body;
            p += n;
            if (*p == '\n')
                p++;
        }
    }
    fb_fill_rect(x, fb.height - 64, fb.width - x - 48, 2, 0x0026303b);
    stop_line(x, fb.height - 72,
              "System halted. Restart the machine to recover.",
              0x00d8dde3, body, 90);
    stop_line(x, fb.height - 40,
              "Full report is available on the serial console.",
              0x007f8a96, body, 90);
}

void console_clear(void)
{
    if (boot_splash)
        return;
    if (fb_ready) {
        fb_fill_rect(0, 0, fb.width, fb.height, fb_bg);
        fb_cx = 0;
        fb_cy = 0;
        ansi_reset();
    }
    if (vga_ready) {
        volatile u16 *vga = (volatile u16 *)__va(VGA_BASE);
        for (u32 i = 0; i < VGA_COLS * VGA_ROWS; i++)
            vga[i] = (u16)(VGA_ATTR << 8) | ' ';
        vga_cx = 0;
        vga_cy = 0;
        vga_clear_count++;
        vga_status();
    }
}

u32 console_vga_clears(void)
{
    return vga_clear_count;
}

static void console_emit(char c)
{
    fb_putc(c);
    vga_putc(c);
}

void console_putc(char c)
{
    u64 flags = spin_lock_irqsave(&console_lock);

    console_emit(c);
    spin_unlock_irqrestore(&console_lock, flags);
}

void console_puts(const char *s)
{
    u64 flags = spin_lock_irqsave(&console_lock);

    while (*s)
        console_emit(*s++);
    spin_unlock_irqrestore(&console_lock, flags);
}

/* Write a buffer as one atomic console transaction so concurrent user
 * processes and kernel log writes cannot corrupt each other's cursor row. */
void console_write(const char *buf, usize len)
{
    u64 flags = spin_lock_irqsave(&console_lock);

    for (usize i = 0; i < len; i++)
        console_emit(buf[i]);
    spin_unlock_irqrestore(&console_lock, flags);
}

void console_flush(void)
{
}

int console_blit_user(u32 x, u32 y, u32 w, u32 h, const void *user)
{
    u8 *base;

    if (!fb_ready || !user || !w || !h)
        return -EINVAL;
    if (x + w > fb.width || y + h > fb.height)
        return -EINVAL;
    if (!(fb.bpp == 32 && fb.red_size == 8 && fb.red_pos == 16 &&
          fb.green_size == 8 && fb.green_pos == 8 &&
          fb.blue_size == 8 && fb.blue_pos == 0))
        return -ENOTSUP;
    base = __va(fb.addr);
    for (u32 row = 0; row < h; row++) {
        if (copy_from_user(base + (u64)(y + row) * fb.pitch + (u64)x * 4,
                           (const u8 *)user + (u64)row * w * 4,
                           (u64)w * 4) != 0)
            return -EFAULT;
    }
    return 0;
}

int console_blit(u32 x, u32 y, u32 w, u32 h, const u32 *rgb)
{
    u8 *base;

    if (!fb_ready || !rgb || !w || !h)
        return -1;
    if (x + w > fb.width || y + h > fb.height)
        return -1;
    base = __va(fb.addr);
    /* The desktop blits millions of pixels per frame.  Per-pixel channel
     * repacking was the main rendering bottleneck; for the common 32bpp
     * XRGB layout the source is already in framebuffer order. */
    if (fb.bpp == 32 && fb.red_size == 8 && fb.red_pos == 16 &&
        fb.green_size == 8 && fb.green_pos == 8 &&
        fb.blue_size == 8 && fb.blue_pos == 0) {
        for (u32 row = 0; row < h; row++)
            memcpy(base + (u64)(y + row) * fb.pitch + (u64)x * 4,
                   rgb + (u64)row * w, (u64)w * 4);
        return 0;
    }
    for (u32 row = 0; row < h; row++) {
        u8 *line = base + (u64)(y + row) * fb.pitch + (u64)x * (fb.bpp / 8);

        for (u32 col = 0; col < w; col++) {
            u32 v = fb_pack(&fb, rgb[row * w + col]);

            if (fb.bpp == 32) {
                ((u32 *)line)[col] = v;
            } else if (fb.bpp == 24) {
                line[col * 3] = (u8)v;
                line[col * 3 + 1] = (u8)(v >> 8);
                line[col * 3 + 2] = (u8)(v >> 16);
            } else if (fb.bpp == 16) {
                ((u16 *)line)[col] = (u16)v;
            }
        }
    }
    return 0;
}

bool console_have_fb(void)
{
    return fb_ready;
}

/* Hand the active display over to a driver-owned 32bpp XRGB framebuffer. */
int console_adopt_fb(u64 phys, u32 width, u32 height, u32 pitch)
{
    if (!fb_ready || fb.bpp != 32)
        return -ENOTSUP;
    if (!phys || !width || !height || pitch < (u64)width * 4 ||
        pitch > 0x100000u)
        return -EINVAL;
    fb.addr = phys;
    fb.size = (u64)pitch * height;
    fb.width = width;
    fb.height = height;
    fb.pitch = pitch;
    fb.bpp = 32;
    fb.red_pos = 16;
    fb.red_size = 8;
    fb.green_pos = 8;
    fb.green_size = 8;
    fb.blue_pos = 0;
    fb.blue_size = 8;
    fb_scroll_px = 0;
    fb_cx = 0;
    fb_cy = 0;
    fb_scale = height / 540;
    if (width < 1200 || fb_scale < 1)
        fb_scale = 1;
    if (fb_scale > 4)
        fb_scale = 4;
    fb_cols = width / (FONT_W * fb_scale);
    fb_rows = height / (FONT_H * fb_scale);
    return 0;
}

struct fb_info *console_fb(void)
{
    return fb_ready ? &fb : NULL;
}

u32 console_text_cols(void)
{
    return fb_ready ? fb_cols : VGA_COLS;
}

u32 console_text_rows(void)
{
    return fb_ready ? fb_rows : VGA_ROWS;
}

void console_set_colors(u32 fg, u32 bg)
{
    fb_fg = fg;
    fb_bg = bg;
    fb_def_fg = fg;
    fb_def_bg = bg;
}

void early_console_init(void)
{
    const struct freax_tag_framebuffer *tag = boot_find_tag(FREAX_TAG_FRAMEBUFFER);

    vga_ready = true;

    if (tag && tag->fb.addr && tag->fb.type == 0) {
        fb.addr = tag->fb.addr;
        fb.size = tag->fb.size;
        fb.width = tag->fb.width;
        fb.height = tag->fb.height;
        fb.pitch = tag->fb.pitch;
        fb.bpp = tag->fb.bpp;
        fb.red_pos = tag->fb.red_pos;
        fb.red_size = tag->fb.red_size;
        fb.green_pos = tag->fb.green_pos;
        fb.green_size = tag->fb.green_size;
        fb.blue_pos = tag->fb.blue_pos;
        fb.blue_size = tag->fb.blue_size;
        fb.type = tag->fb.type;
        if (fb.width >= FONT_W && fb.height >= FONT_H && fb.pitch >= fb.width * (fb.bpp / 8)) {
            fb_scale = fb.height / 540;
            if (fb.width < 1200 || fb_scale < 1)
                fb_scale = 1;
            if (fb_scale > 4)
                fb_scale = 4;
            fb_cols = fb.width / (FONT_W * fb_scale);
            fb_rows = fb.height / (FONT_H * fb_scale);


            fb_cx = 0;
            fb_cy = 0;
            fb_ready = true;
            }
    }
    console_clear();
}
