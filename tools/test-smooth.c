/* tools/test-smooth.py's: the player's canvases in memory (app/bb10/smooth.c over core/tests/mg_gfx_standin.c) behind functions that ctypes calls. */
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "smooth.h"
#include "../core/tests/mg_gfx_standin.h"

/* (The core's, all the stand-in wants of it here.) */
void *mg_alloc(size_t n) { return calloc(1, n ? n : 1); }
void *mg_realloc(void *p, size_t n) { return realloc(p, n ? n : 1); }
bool mg_file_write_all(const char *path, const void *data, size_t size) { (void)path; (void)data; (void)size; return false; }

static megler_gfx_host H;

static void paint_of(megler_gfx_paint *p, uint32_t color, int style, float width, int cap, int join, float miter, int blend)
{
    memset(p, 0, sizeof(*p));
    p->color = color;
    p->style = style;
    p->stroke_width = width;
    p->cap = cap;
    p->join = join;
    p->miter_limit = miter;
    p->blend = blend;
    p->filter_mode = -1;
    p->flags = MEGLER_GFX_ANTI_ALIAS | MEGLER_GFX_FILTER_BITMAP;
}

void t_init(int smooth)
{
    H = *mg_gfx_standin();
    mg_gfx_standin_smooth_clips(NULL);
    if (smooth) player_smooth_host(&H);
}
void *t_canvas(void *px, int w, int h) { return H.canvas_new(NULL, px, w, h, w * 4); }
void t_flush(void *c) { H.flush(NULL, c); }
void t_free(void *c) { H.canvas_free(NULL, c); }
void t_save(void *c) { H.save(NULL, c); }
void t_layer(void *c, int alpha, int blend) { H.save_layer(NULL, c, NULL, alpha, blend); }
void t_restore(void *c) { H.restore(NULL, c); }
void t_matrix(void *c, const float *m) { H.set_matrix(NULL, c, m); }
void t_clip(void *c, const float *path, int n, int fill, int op) { H.clip_path(NULL, c, path, n, fill, op); }
void t_clip_rect(void *c, float l, float t, float r, float b, int op) { H.clip_rect(NULL, c, l, t, r, b, op); }
void t_path(void *c, const float *path, int n, int fill, uint32_t color, int style, float width, int cap, int join, float miter, int blend)
{
    megler_gfx_paint p;
    paint_of(&p, color, style, width, cap, join, miter, blend);
    H.draw_path(NULL, c, path, n, fill, &p, NULL);
}
void t_round(void *c, float l, float t, float r, float b, float rx, float ry, uint32_t color, int style, float width, int blend)
{
    megler_gfx_paint p;
    paint_of(&p, color, style, width, 0, 0, 4, blend);
    if (rx < 0) H.draw_oval(NULL, c, l, t, r, b, &p, NULL);
    else if (rx == 0) H.draw_rect(NULL, c, l, t, r, b, &p, NULL);
    else H.draw_round_rect(NULL, c, l, t, r, b, rx, ry, &p, NULL);
}
void t_bitmap(void *c, const void *px, int w, int h, const float *src, const float *dst, uint32_t color, int blend)
{
    megler_gfx_image im;
    megler_gfx_paint p;
    memset(&im, 0, sizeof(im));
    im.pixels = px;
    im.width = w;
    im.height = h;
    im.stride = w * 4;
    paint_of(&p, color, 0, 0, 0, 0, 4, blend);
    H.draw_bitmap(NULL, c, &im, src, dst, &p);
}
