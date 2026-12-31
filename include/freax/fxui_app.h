#ifndef FREAX_FXUI_APP_H
#define FREAX_FXUI_APP_H

#include "freax/fxui.h"
#include "lib/fx11_proto.h"

typedef void (*fxui_app_frame)(struct fxui_context *ctx, void *user);

struct fxui_mouse {
    int x;
    int y;
    int buttons;
};

struct fxui_app {
    int fd;
    int width;
    int height;
    int closed;
    int close_requested;
    int sent;
    int frames;
    int trace_frames;
    int idle_ms;
    char clipboard[256];
    struct fr2d_surface front;
    struct fr2d_surface back;
    struct fxui_context ui;
    unsigned char rx[sizeof(struct fx11_msg)];
    int rx_used;
    unsigned int keys[64];
    int key_head;
    int key_tail;
    int key_count;
    struct fxui_mouse mice[64];
    int mouse_head;
    int mouse_tail;
    int mouse_count;
    int escape_state;
    long escape_sec;
    long escape_nsec;
};

int fxui_app_open(struct fxui_app *app, const char *title, int width, int height);
int fxui_app_step(struct fxui_app *app, fxui_app_frame frame, void *user);
int fxui_app_run(struct fxui_app *app, fxui_app_frame frame, void *user);
void fxui_app_close(struct fxui_app *app);
const char *fxui_app_clipboard(struct fxui_app *app);
void fxui_app_set_clipboard(struct fxui_app *app, const char *text);

#endif
