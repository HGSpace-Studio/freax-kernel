#ifndef FREAX_FXUI_H
#define FREAX_FXUI_H

#include "lib/fr2d.h"

#define FXUI_API_VERSION 1

enum fxui_result {
    FXUI_IDLE = 0,
    FXUI_HOVERED = 1,
    FXUI_ACTIVE = 2,
    FXUI_CHANGED = 4,
    FXUI_SUBMITTED = 8
};

enum fxui_key {
    FXUI_KEY_NONE = 0,
    /* Keep control keys outside the Unicode scalar range.  FX11_INPUT_KEY
     * carries a 32-bit value, so ordinary text events can be code points. */
    FXUI_KEY_ENTER = 0x110000,
    FXUI_KEY_BACKSPACE,
    FXUI_KEY_DELETE,
    FXUI_KEY_LEFT,
    FXUI_KEY_RIGHT,
    FXUI_KEY_UP,
    FXUI_KEY_DOWN,
    FXUI_KEY_HOME,
    FXUI_KEY_END,
    FXUI_KEY_TAB,
    FXUI_KEY_ESCAPE
};

struct fxui_input {
    int x;
    int y;
    int buttons;
    unsigned int key;
    int key_pressed;
};

struct fxui_theme {
    freax_u32 background;
    freax_u32 panel;
    freax_u32 elevated;
    freax_u32 text;
    freax_u32 muted;
    freax_u32 accent;
    freax_u32 border;
    freax_u32 selection;
};

struct fxui_context {
    struct fr2d_surface *surface;
    struct fxui_input input;
    struct fxui_theme theme;
    int hot;
    int active;
    int focus;
    int previous_buttons;
    int width;
    int height;
    int quit;
    int ime_active;
    int ime_len;
    int ime_sel;
    char ime_buf[64];
    char *clipboard;
    int clipboard_capacity;
    int clipboard_changed;
    int text_sel_widget;
    int text_sel_anchor;
    int text_sel_drag;
};

void fxui_init(struct fxui_context *ctx, struct fr2d_surface *surface);
void fxui_begin(struct fxui_context *ctx, const struct fxui_input *input);
void fxui_end(struct fxui_context *ctx);
void fxui_quit(struct fxui_context *ctx);
void fxui_theme_default(struct fxui_theme *theme);
void fxui_theme_refresh(struct fxui_theme *theme);
void fxui_panel(struct fxui_context *ctx, int x, int y, int w, int h);
void fxui_label(struct fxui_context *ctx, int x, int y, const char *text,
                freax_u32 color);
int fxui_button(struct fxui_context *ctx, int id, int x, int y, int w, int h,
                const char *text);
int fxui_checkbox(struct fxui_context *ctx, int id, int x, int y, const char *text,
                  int *value);
int fxui_slider(struct fxui_context *ctx, int id, int x, int y, int w, int h,
                int *value, int minimum, int maximum);
int fxui_progress(struct fxui_context *ctx, int x, int y, int w, int h,
                  int value, int maximum);
int fxui_text_field(struct fxui_context *ctx, int id, int x, int y, int w, int h,
                    char *text, int capacity, int *cursor);
int fxui_text_area(struct fxui_context *ctx, int id, int x, int y, int w, int h,
                   char *text, int capacity, int *cursor);
int fxui_tabs(struct fxui_context *ctx, int id, int x, int y, int w, int h,
              const char *const *labels, int count, int *selected);
int fxui_list(struct fxui_context *ctx, int id, int x, int y, int w, int h,
              const char *const *items, int count, int *selected);
int fxui_text_width(const char *text);
void fxui_scrollbar(struct fxui_context *ctx, int x, int y, int w, int h,
                    int scroll, int total, int visible);

/* Windows 11 Fluent-style productivity chrome shared by Freax apps. */
void fxui_fluent_header(struct fxui_context *ctx, const char *title,
                        const char *subtitle, int accent);
void fxui_fluent_tabs(struct fxui_context *ctx, int id, int x, int y, int w,
                      int h, const char *const *labels, int count,
                      int *selected);
int fxui_fluent_button(struct fxui_context *ctx, int id, int x, int y, int w,
                       int h, const char *label, int primary);
int fxui_fluent_tool(struct fxui_context *ctx, int id, int x, int y, int w,
                     int h, const char *label, const char *hint, int active);
void fxui_fluent_status(struct fxui_context *ctx, const char *left,
                        const char *right);
void fxui_fluent_sidebar_item(struct fxui_context *ctx, int x, int y, int w,
                              int h, const char *label, int selected);

#endif
