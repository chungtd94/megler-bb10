/*
 * tools/test-gpu.py's: the player's drawing on the graphics processor (app/bb10/gpu.c, whole) on a PC, by its OpenGL ES (Mesa's, in software too), the window a surface that
 * nobody sees; and the same calls to its canvases in memory (smooth.c), to compare the two. What of the player is not here does nothing.
 */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "player.h"
#include "smooth.h"
#include "video.h"
#include "../core/tests/mg_gfx_standin.h"

void *mg_alloc(size_t n) { return calloc(1, n ? n : 1); }
void *mg_realloc(void *p, size_t n) { return realloc(p, n ? n : 1); }
bool mg_file_write_all(const char *path, const void *data, size_t size) { (void)path; (void)data; (void)size; return false; }
bool mg_mcodec_render(const megler_codec_picture *p, void *bgra, int32_t width, int32_t height, int32_t stride) { (void)p; (void)bgra; (void)width; (void)height; (void)stride; return false; }

player g_player;
static char g_said[4096];
void player_log(const char *fmt, ...)
{
    va_list a;
    const size_t n = strlen(g_said);
    va_start(a, fmt);
    if (n + 200 < sizeof(g_said)) vsnprintf(g_said + n, sizeof(g_said) - n - 2, fmt, a), strcat(g_said, "\n");
    va_end(a);
}
const char *t_said(void) { return g_said; }
void player_turn_shown(void) { }
void player_window_covered(void) { }
void *mg_java_webview_context(void) { return NULL; }
void *mg_java_webview_fence(int id) { (void)id; return NULL; }
bool player_shot_wanted(void) { return false; }
void player_shot_pixels(const void *p, int w, int h, int s, bool b, bool r) { (void)p; (void)w; (void)h; (void)s; (void)b; (void)r; }
player_vframe *player_video_newest(int texture_id) { (void)texture_id; return NULL; }
void player_video_forget(int texture_id) { (void)texture_id; }
bool player_video_under(int texture_id, const int *place) { (void)texture_id; (void)place; return false; }
bool player_video_placed(int texture_id) { (void)texture_id; return false; }
void player_video_not_under(int texture_id, bool but_newest) { (void)texture_id; (void)but_newest; }
void player_video_settle(void (*del)(unsigned tex)) { (void)del; }
void player_video_release(player_vframe *f) { (void)f; }
void player_video_read(player_vframe *f, megler_codec_picture *out) { (void)f; (void)out; }
bool player_gfx_text_masks(const uint16_t *text, int count, float x, float y, const megler_gfx_paint *paint, void *tf, const float *m, player_glyph_fn fn, player_picture_fn pictures, void *user)
{ (void)text; (void)count; (void)x; (void)y; (void)paint; (void)tf; (void)m; (void)fn; (void)pictures; (void)user; return false; }

int screen_create_window_type(screen_window_t *w, screen_context_t c, int type) { (void)c; (void)type; *w = (void *)1; return 0; }
int screen_create_window_buffers(screen_window_t w, int n) { (void)w; (void)n; return 0; }
int screen_destroy_window_buffers(screen_window_t w) { (void)w; return 0; }
int screen_join_window_group(screen_window_t w, const char *name) { (void)w; (void)name; return 0; }
int screen_set_window_property_iv(screen_window_t w, int name, const int *value) { (void)w; (void)name; (void)value; return 0; }
static int g_w, g_h;
bool player_window_shape(screen_window_t win, const int size[2]) { (void)win; g_w = size[0]; g_h = size[1]; return true; }

/* EGL with no window to draw into: a surface in memory for it. */
static EGLDisplay my_display(EGLNativeDisplayType d)
{
    PFNEGLGETPLATFORMDISPLAYEXTPROC get = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    (void)d;
    return get ? get(0x31DD /* EGL_PLATFORM_SURFACELESS_MESA */, NULL, NULL) : eglGetDisplay(EGL_DEFAULT_DISPLAY);
}
static EGLBoolean my_choose(EGLDisplay d, const EGLint *a, EGLConfig *c, EGLint size, EGLint *n)
{
    static const EGLint mine[] = { EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE };
    (void)a;
    return eglChooseConfig(d, mine, c, size, n);
}
static EGLSurface my_surface(EGLDisplay d, EGLConfig c, EGLNativeWindowType w, const EGLint *a)
{
    const EGLint size[] = { EGL_WIDTH, g_w, EGL_HEIGHT, g_h, EGL_NONE };
    (void)w;
    (void)a;
    return eglCreatePbufferSurface(d, c, size);
}
void *player_egl_resolve(const char *name)
{
    void *p;
    if (!strcmp(name, "eglGetDisplay")) return (void *)my_display;
    if (!strcmp(name, "eglChooseConfig")) return (void *)my_choose;
    if (!strcmp(name, "eglCreateWindowSurface")) return (void *)my_surface;
    if (strstr(name, "QCOM") || strstr(name, "EGLImage")) return NULL;
    p = dlsym(RTLD_DEFAULT, name);
    return p ? p : (void *)eglGetProcAddress(name);
}

static megler_gfx_host H[2];
megler_gfx_host player_gpu_host(megler_gfx_host base);
void player_shaders_host(megler_gfx_host *h);

void t_init(void)
{
    H[0] = *mg_gfx_standin();
    player_smooth_host(&H[0]);
    player_shaders_host(&H[0]);
    H[1] = player_gpu_host(H[0]);
}
static void paint_of(megler_gfx_paint *p, uint32_t color, int style, float width, int cap, int join, int blend, int filter)
{
    memset(p, 0, sizeof(*p));
    p->color = color;
    p->style = style;
    p->stroke_width = width;
    p->cap = cap;
    p->join = join;
    p->miter_limit = 4;
    p->blend = blend;
    p->filter_mode = filter & 1 ? MEGLER_GFX_BLEND_SRC_IN : -1;
    p->filter_color = 0xFF2080C0u;
    p->flags = MEGLER_GFX_ANTI_ALIAS | MEGLER_GFX_FILTER_BITMAP;
}
/* `gpu`: 0 in memory, 1 on the graphics processor: shown once, which moves it there, its picture then what the memory held. False: it did not go. */
void *t_canvas(int gpu, void *px, int w, int h)
{
    void *c = H[gpu].canvas_new(NULL, px, w, h, w * 4);
    if (gpu && !H[1].present(NULL, c, 0, 0, 0, 0)) return NULL;
    return c;
}
/* As an app out of sight gives its pictures back (hidden.c), the canvas the window's: the thread that draws is this one. */
static bool g_out_of_sight;
bool player_is_hidden(void) { return g_out_of_sight; }
bool megler_between_frames(void (MEGLER_CB *fn)(void *user), void *user) { fn(user); return true; }
bool player_gpu_give(void);
void t_give(void)
{
    g_out_of_sight = true;
    player_gpu_give();
    g_out_of_sight = false;
}
int t_discard(void *p, size_t n, int how) { (void)how; memset(p, 0, n); return 0; }
void t_end(int gpu, void *c) { H[gpu].flush(NULL, c); H[gpu].canvas_free(NULL, c); }
void t_save(int g, void *c) { H[g].save(NULL, c); }
void t_layer(int g, void *c, int alpha, int blend) { H[g].save_layer(NULL, c, NULL, alpha, blend); }
void t_layer_blur(int g, void *c, const float *bounds, int alpha, float rx, float ry, int clamp) { H[g].save_layer_blur(NULL, c, bounds, alpha, rx, ry, clamp != 0); }
void t_restore(int g, void *c) { H[g].restore(NULL, c); }
void t_matrix(int g, void *c, const float *m) { H[g].set_matrix(NULL, c, m); }
void t_clip(int g, void *c, const float *path, int n, int fill, int op) { H[g].clip_path(NULL, c, path, n, fill, op); }
void t_color(int g, void *c, uint32_t color, int blend) { H[g].draw_color(NULL, c, color, blend); }
void t_path(int g, void *c, const float *path, int n, int fill, uint32_t color, int style, float width, int cap, int join)
{
    megler_gfx_paint p;
    paint_of(&p, color, style, width, cap, join, 3, 0);
    H[g].draw_path(NULL, c, path, n, fill, &p, NULL);
}
void t_round(int g, void *c, float l, float t, float r, float b, float q, uint32_t color, int style, float width, int blend, int gradient)
{
    static const uint32_t colors[2] = { 0xFFFF4020u, 0xFF2040FFu };
    void *sh = gradient ? H[g].shader_linear(NULL, l, t, r, b, colors, NULL, 2, MEGLER_GFX_TILE_CLAMP) : NULL;
    megler_gfx_paint p;
    paint_of(&p, color, style, width, 0, 0, blend, 0);
    if (q < 0) H[g].draw_oval(NULL, c, l, t, r, b, &p, sh);
    else if (q == 0) H[g].draw_rect(NULL, c, l, t, r, b, &p, sh);
    else H[g].draw_round_rect(NULL, c, l, t, r, b, q, q, &p, sh);
    if (sh) H[g].shader_free(NULL, sh);
}
/* A shape filled with a picture (Android's BitmapShader), by its tile and its matrix: a rectangle (q 0), a round one, an oval (q < 0); or, `path`, the round one as a path. */
void t_pattern(int g, void *c, float l, float t, float r, float b, float q, int path, const void *px, int w, int h, unsigned id, int tile, const float *m, uint32_t color, int filter)
{
    megler_gfx_image im;
    megler_gfx_paint p;
    void *sh;
    memset(&im, 0, sizeof(im));
    im.pixels = px;
    im.width = w;
    im.height = h;
    im.stride = w * 4;
    im.id = id;
    im.version = 1;
    sh = H[g].shader_bitmap(NULL, &im, tile);
    if (m) H[g].shader_matrix(NULL, sh, m);
    paint_of(&p, color, 0, 0, 0, 0, 3, filter);
    if (path) {
        float o[PLAYER_ROUND_FLOATS];
        H[g].draw_path(NULL, c, o, player_smooth_round(o, l, t, r, b, q < 0 ? (r - l) / 2 : q, q < 0 ? (b - t) / 2 : q), MEGLER_GFX_WINDING, &p, sh);
    } else if (q < 0) {
        H[g].draw_oval(NULL, c, l, t, r, b, &p, sh);
    } else if (q == 0) {
        H[g].draw_rect(NULL, c, l, t, r, b, &p, sh);
    } else {
        H[g].draw_round_rect(NULL, c, l, t, r, b, q, q, &p, sh);
    }
    H[g].shader_free(NULL, sh);
}
void t_bitmap(int g, void *c, const void *px, int w, int h, unsigned id, const float *src, const float *dst, uint32_t color, int filter)
{
    megler_gfx_image im;
    megler_gfx_paint p;
    memset(&im, 0, sizeof(im));
    im.pixels = px;
    im.width = w;
    im.height = h;
    im.stride = w * 4;
    im.id = id;
    im.version = 1;
    paint_of(&p, color, 0, 0, 0, 0, 3, filter);
    /* (2: with a shadow.) */
    if (filter & 2) {
        p.shadow_radius = 3;
        p.shadow_dx = 1;
        p.shadow_dy = 2;
        p.shadow_color = 0xC0000000u;
    }
    H[g].draw_bitmap(NULL, c, &im, src, dst, &p);
}
int t_round_path(float *o, float l, float t, float r, float b, float q) { return player_smooth_round(o, l, t, r, b, q, q); }
