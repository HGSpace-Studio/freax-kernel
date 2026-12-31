#ifndef ASM_CONSOLE_H
#define ASM_CONSOLE_H

#include <freax/types.h>

struct fb_info {
    u64 addr;
    u64 size;
    u32 width;
    u32 height;
    u32 pitch;
    u8 bpp;
    u8 red_pos;
    u8 red_size;
    u8 green_pos;
    u8 green_size;
    u8 blue_pos;
    u8 blue_size;
    u8 type;
};

void early_console_init(void);
void console_putc(char c);
void console_puts(const char *s);
void console_write(const char *buf, usize len);
void console_set_colors(u32 fg, u32 bg);
bool console_brand_banner(void);
bool console_boot_splash_start(void);
void console_boot_splash_spin(void);
bool console_boot_splash_active(void);
void console_clear(void);
void console_stop_page(const char *code, const char *title, const char *reason,
                       const char *info);
bool console_have_fb(void);
int console_adopt_fb(u64 phys, u32 width, u32 height, u32 pitch);
void console_set_fb_hold(bool on);
bool console_fb_is_held(void);
struct fb_info *console_fb(void);
u32 console_text_cols(void);
u32 console_text_rows(void);
void console_flush(void);
int console_blit(u32 x, u32 y, u32 w, u32 h, const u32 *rgb);
int console_blit_user(u32 x, u32 y, u32 w, u32 h, const void *user);
u32 console_vga_clears(void);

#endif
