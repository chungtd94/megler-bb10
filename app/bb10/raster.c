/*
 * Megler on BlackBerry 10: how much of each pixel a shape covers, for edges that are smooth: the outline of a path, filled or stroked, through a canvas's
 * matrix. FreeType's grey rasterizer and stroker do it, which are on the phone for its letters: a pixel's coverage is its area inside the outline, in 256ths.
 *
 * The core's tests' stand-in, which draws every canvas in memory here, draws a pixel whole or not at all, and a stroke as a box along each of its straight
 * pieces; and the graphics processor's drawing filled its paths by the stencil, the same way. So an app's icons, rings and rounded pictures had steps on their
 * edges, the text beside them none.
 *
 * What comes out is spans, a row's pixels of one coverage, in no order of rows that is promised; none overlap within one outline. player_raster_mask gathers
 * them in memory, where a shape filled and stroked at once is the greater of the two.
 */
#include "raster.h"

#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include FT_STROKER_H

/* FreeType's library object is one thread's at a time: this file's own, not the one gfx.c's letters have. */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static FT_Library g_ft;
static FT_Stroker g_stroker;
static bool g_tried;

/* An outline as FreeType has it, its arrays kept from call to call (under g_lock). */
typedef struct figures {
    FT_Vector *p;
    char *tag;
    short *end;
    int n, cap, figures, figure_cap;
} figures;
static figures g_shape, g_line;

static bool room(figures *f, int points)
{
    if (f->n + points > f->cap) {
        const int cap = (f->n + points) * 2 + 256;
        FT_Vector *p = (FT_Vector *)realloc(f->p, sizeof(*p) * (size_t)cap);
        char *tag;
        if (!p) return false;
        f->p = p;
        if (!(tag = (char *)realloc(f->tag, (size_t)cap))) return false;
        f->tag = tag;
        f->cap = cap;
    }
    if (f->figures + 1 > f->figure_cap) {
        const int cap = f->figure_cap * 2 + 32;
        short *end = (short *)realloc(f->end, sizeof(*end) * (size_t)cap);
        if (!end) return false;
        f->end = end;
        f->figure_cap = cap;
    }
    return true;
}

static void outline_of(const figures *f, FT_Outline *o)
{
    memset(o, 0, sizeof(*o));
    o->n_points = (short)f->n;
    o->n_contours = (short)f->figures;
    o->points = f->p;
    o->tags = f->tag;
    o->contours = f->end;
}

/* A coordinate in FreeType's 64ths, kept where its sums have room. */
static FT_Pos pos(double v)
{
    if (!(v == v)) return 0;
    if (v > 100000.0) v = 100000.0;
    if (v < -100000.0) v = -100000.0;
    return (FT_Pos)floor(v * 64.0 + 0.5);
}

static bool point(figures *f, double x, double y, int tag)
{
    if (!room(f, 1)) return false;
    f->p[f->n].x = pos(x);
    f->p[f->n].y = pos(y);
    f->tag[f->n++] = (char)tag;
    return true;
}

static void figure_end(figures *f)
{
    if (f->n > (f->figures ? f->end[f->figures - 1] + 1 : 0)) f->end[f->figures++] = (short)(f->n - 1);
}

/* The next verb of a path as megler.h's draw_path has it: how many numbers follow it, -1 at the end or where the stream goes wrong. */
static int verb_at(const float *path, int count, int *i, int *verb)
{
    int need;
    if (*i >= count || !(path[*i] >= 0 && path[*i] <= 4)) return -1;
    *verb = (int)path[(*i)++];
    need = *verb == MEGLER_GFX_PATH_QUAD ? 4 : *verb == MEGLER_GFX_PATH_CUBIC ? 6 : *verb == MEGLER_GFX_PATH_CLOSE ? 0 : 2;
    return *i + need > count ? -1 : need;
}

#define X(k) (m[0] * path[i + (k)] + m[1] * path[i + (k) + 1] + m[2])
#define Y(k) (m[3] * path[i + (k)] + m[4] * path[i + (k) + 1] + m[5])

/* The path through the matrix as figures to fill. False where it is more than FreeType's outlines hold, or the memory is out. */
static bool fill_figures(const float *path, int count, const double *m, figures *f)
{
    int i = 0, verb = 0, need, begun = 0;
    double x0 = 0, y0 = 0;                   /* where the figure began: what follows a close goes on from there */
    f->n = f->figures = 0;
    while ((need = verb_at(path, count, &i, &verb)) >= 0) {
        if (f->n > 32000 || f->figures > 32000) return false;
        if (verb == MEGLER_GFX_PATH_CLOSE) {
            figure_end(f);
            begun = 0;
            continue;
        }
        if (verb == MEGLER_GFX_PATH_MOVE) {
            figure_end(f);
            x0 = X(0), y0 = Y(0);
            if (!point(f, x0, y0, FT_CURVE_TAG_ON)) return false;
            begun = 1;
            i += need;
            continue;
        }
        if (!begun && !point(f, x0, y0, FT_CURVE_TAG_ON)) return false;
        begun = 1;
        if (verb == MEGLER_GFX_PATH_LINE) {
            if (!point(f, X(0), Y(0), FT_CURVE_TAG_ON)) return false;
        } else if (verb == MEGLER_GFX_PATH_QUAD) {
            if (!point(f, X(0), Y(0), FT_CURVE_TAG_CONIC) || !point(f, X(2), Y(2), FT_CURVE_TAG_ON)) return false;
        } else {
            if (!point(f, X(0), Y(0), FT_CURVE_TAG_CUBIC) || !point(f, X(2), Y(2), FT_CURVE_TAG_CUBIC) || !point(f, X(4), Y(4), FT_CURVE_TAG_ON)) return false;
        }
        i += need;
    }
    figure_end(f);
    return true;
}

/* Whether a figure whose first verb is at `i` is closed by a CLOSE. */
static bool figure_closed(const float *path, int count, int i)
{
    int verb = 0, need;
    while ((need = verb_at(path, count, &i, &verb)) >= 0) {
        if (verb == MEGLER_GFX_PATH_MOVE) return false;
        if (verb == MEGLER_GFX_PATH_CLOSE) return true;
        i += need;
    }
    return false;
}

/* A dot, which a figure of no length has where its cap is not butt: a circle, or a square, turned to where the figure would go (ux, uy: a direction, of length 1). */
static bool dot(figures *f, double x, double y, double r, bool round, double ux, double uy)
{
    const double k = r * 0.5522847498;
    if (!room(f, 13)) return false;
    if (!round) {
        const double ax = r * ux, ay = r * uy, bx = -ay, by = ax;
        point(f, x - ax - bx, y - ay - by, FT_CURVE_TAG_ON), point(f, x + ax - bx, y + ay - by, FT_CURVE_TAG_ON);
        point(f, x + ax + bx, y + ay + by, FT_CURVE_TAG_ON), point(f, x - ax + bx, y - ay + by, FT_CURVE_TAG_ON);
    } else {
        point(f, x + r, y, FT_CURVE_TAG_ON), point(f, x + r, y + k, FT_CURVE_TAG_CUBIC), point(f, x + k, y + r, FT_CURVE_TAG_CUBIC);
        point(f, x, y + r, FT_CURVE_TAG_ON), point(f, x - k, y + r, FT_CURVE_TAG_CUBIC), point(f, x - r, y + k, FT_CURVE_TAG_CUBIC);
        point(f, x - r, y, FT_CURVE_TAG_ON), point(f, x - r, y - k, FT_CURVE_TAG_CUBIC), point(f, x - k, y - r, FT_CURVE_TAG_CUBIC);
        point(f, x, y - r, FT_CURVE_TAG_ON), point(f, x + k, y - r, FT_CURVE_TAG_CUBIC), point(f, x + r, y - k, FT_CURVE_TAG_CUBIC);
    }
    figure_end(f);
    return true;
}

/*
 * A figure as FreeType's stroker is given it. FreeType 2.6.1, the phone's, takes a line of no length and a curve whose points are all within a 64th of a pixel of one another
 * for nothing, and a figure of nothing else it ends with a cap on an outline without a point: that is written before the beginning of its memory (the data app's
 * shapes, dashes less than a 64th long: the heap spoilt, the app ended). So a figure is begun with the first piece of it that goes anywhere, by FreeType's own
 * count, what goes nowhere is left out, and a curve that small is a line.
 */
typedef struct pen {
    double x, y;                   /* where the figure begins, */
    double ux, uy;                 /* which way it goes from there: a direction, 0 and 0 as long as it goes nowhere at all */
    FT_Vector first, last;         /* as FreeType counts, and the last point it was given */
    bool begun, closed;
} pen;
#define CURVE_LEAST 8              /* 64ths: of three steps that come to this one is no less than three */

static long far(const FT_Vector *a, const FT_Vector *b)
{
    const long x = labs(a->x - b->x), y = labs(a->y - b->y);
    return x > y ? x : y;
}

static bool pen_down(pen *p)
{
    if (p->begun) return true;
    p->begun = true;
    return FT_Stroker_BeginSubPath(g_stroker, &p->first, p->closed ? 0 : 1) == 0;
}

static bool pen_line(pen *p, FT_Vector *to)
{
    if (!far(to, &p->last)) return true;
    if (!pen_down(p) || FT_Stroker_LineTo(g_stroker, to)) return false;
    p->last = *to;
    return true;
}

/* The figure's end: back to where it began if it is closed; a dot where it went nowhere. */
static bool figure_over(figures *f, const megler_gfx_paint *paint, pen *p, double half)
{
    if (!p->begun) return paint->cap == MEGLER_GFX_CAP_BUTT || dot(f, p->x, p->y, half, paint->cap == MEGLER_GFX_CAP_ROUND, p->ux || p->uy ? p->ux : 1, p->uy);
    /* (The side back to where it began: FreeType closes with one of its own, but looks at the last point's for its join.) */
    if (p->closed && !pen_line(p, &p->first)) return false;
    return FT_Stroker_EndSubPath(g_stroker) == 0;
}

/*
 * The path's stroke as figures to fill by the winding rule: FreeType's stroker over each of its figures, made at the matrix's own scale and then brought
 * through what the matrix does besides (it turns, or stretches one way more than the other: a round pen's line is no longer even then, as it should be).
 */
static bool stroke_figures(const float *path, int count, const float *mf, const megler_gfx_paint *paint, figures *f)
{
    const double det = fabs((double)mf[0] * mf[4] - (double)mf[1] * mf[3]);
    double wide = sqrt((double)mf[0] * mf[0] + (double)mf[3] * mf[3]), high = sqrt((double)mf[1] * mf[1] + (double)mf[4] * mf[4]), scale = wide > high ? wide : high, half;
    double m[6];
    int i = 0, k, verb = 0, need;
    bool open = false, made = false;
    pen pen = { 0, 0, 0, 0, { 0, 0 }, { 0, 0 }, false, false };
    float x0 = 0, y0 = 0;
    FT_Vector b, c;
    FT_UInt points = 0, contours = 0;
    f->n = f->figures = 0;
    if (!(scale > 1e-9) || !(det > 1e-18)) return true;
    half = paint->stroke_width > 0 ? paint->stroke_width / 2.0 * scale : 0.5 * scale / sqrt(det);
    if (half < 0.01) half = 0.01;
    if (half > 20000) half = 20000;
    m[0] = m[4] = scale, m[1] = m[2] = m[3] = m[5] = 0;
    FT_Stroker_Set(g_stroker, pos(half), paint->cap == MEGLER_GFX_CAP_ROUND ? FT_STROKER_LINECAP_ROUND : paint->cap == MEGLER_GFX_CAP_SQUARE ? FT_STROKER_LINECAP_SQUARE : FT_STROKER_LINECAP_BUTT,
                   paint->join == MEGLER_GFX_JOIN_ROUND ? FT_STROKER_LINEJOIN_ROUND : paint->join == MEGLER_GFX_JOIN_BEVEL ? FT_STROKER_LINEJOIN_BEVEL : FT_STROKER_LINEJOIN_MITER_FIXED,
                   (FT_Fixed)((paint->miter_limit > 1 ? paint->miter_limit < 1000 ? paint->miter_limit : 1000 : 1) * 65536.0));
#define AT(v, k) ((v).x = pos(X(k)), (v).y = pos(Y(k)))
    while ((need = verb_at(path, count, &i, &verb)) >= 0) {
        FT_Vector to, last;
        long most;
        if (verb == MEGLER_GFX_PATH_MOVE || verb == MEGLER_GFX_PATH_CLOSE) {
            int next = verb == MEGLER_GFX_PATH_MOVE ? i + need : i, v = 0;
            if (open && !figure_over(f, paint, &pen, half)) return false;
            made |= pen.begun;
            if (verb == MEGLER_GFX_PATH_MOVE) x0 = path[i], y0 = path[i + 1];
            i += need;
            /* (A place gone to and nothing drawn from it is no figure; what is drawn after a CLOSE begins where the figure before did.) */
            open = verb_at(path, count, &next, &v) >= 0 && v != MEGLER_GFX_PATH_MOVE && (verb == MEGLER_GFX_PATH_MOVE || v != MEGLER_GFX_PATH_CLOSE);
            memset(&pen, 0, sizeof(pen));
            pen.x = x0 * scale, pen.y = y0 * scale;
            pen.first.x = pos(pen.x), pen.first.y = pos(pen.y);
            pen.last = pen.first;
            pen.closed = open && figure_closed(path, count, i);
            continue;
        }
        if (!open) {
            i += need;
            continue;
        }
        last = pen.last;
        if (verb == MEGLER_GFX_PATH_LINE) AT(to, 0);
        else if (verb == MEGLER_GFX_PATH_QUAD) AT(b, 0), AT(to, 2);
        else AT(b, 0), AT(c, 2), AT(to, 4);
        for (k = 0; k < need && !pen.ux && !pen.uy; k += 2) {
            const double dx = X(k) - pen.x, dy = Y(k) - pen.y, len = sqrt(dx * dx + dy * dy);
            if (len > 1.0 / 4096) pen.ux = dx / len, pen.uy = dy / len;
        }
        i += need;
        most = far(&to, &last);
        if (verb != MEGLER_GFX_PATH_LINE && far(&b, &last) > most) most = far(&b, &last);
        if (verb == MEGLER_GFX_PATH_CUBIC && far(&c, &last) > most) most = far(&c, &last);
        if (verb == MEGLER_GFX_PATH_LINE || most < CURVE_LEAST) {
            if (!pen_line(&pen, &to)) return false;
        } else {
            if (!pen_down(&pen)) return false;
            if (verb == MEGLER_GFX_PATH_QUAD ? FT_Stroker_ConicTo(g_stroker, &b, &to) : FT_Stroker_CubicTo(g_stroker, &b, &c, &to)) return false;
            pen.last = to;
        }
    }
    if (open && !figure_over(f, paint, &pen, half)) return false;
    made |= pen.begun;
#undef AT
    if (made) {
        FT_Outline o;
        if (FT_Stroker_GetCounts(g_stroker, &points, &contours)) return false;
        if (points + (FT_UInt)f->n > 32000 || contours + (FT_UInt)f->figures > 32000 || !room(f, (int)points)) return false;
        while (f->figure_cap < f->figures + (int)contours) {
            const int cap = f->figures + (int)contours + 32;
            short *end = (short *)realloc(f->end, sizeof(*end) * (size_t)cap);
            if (!end) return false;
            f->end = end;
            f->figure_cap = cap;
        }
        outline_of(f, &o);
        FT_Stroker_Export(g_stroker, &o);
        f->n = o.n_points;
        f->figures = o.n_contours;
    }
    for (i = 0; i < f->n; i++) {
        const double px = f->p[i].x / 64.0 / scale, py = f->p[i].y / 64.0 / scale;
        f->p[i].x = pos(mf[0] * px + mf[1] * py + mf[2]);
        f->p[i].y = pos(mf[3] * px + mf[4] * py + mf[5]);
    }
    return true;
}
#undef X
#undef Y

typedef struct spans_to {
    player_span_fn fn;
    void *user;
} spans_to;

static void on_spans(int y, int count, const FT_Span *spans, void *user)
{
    const spans_to *t = (const spans_to *)user;
    int i;
    for (i = 0; i < count; i++) if (spans[i].coverage) t->fn(t->user, y, spans[i].x, spans[i].len, spans[i].coverage);
}

static bool draw(const figures *f, bool even_odd, const int *clip, player_span_fn fn, void *user)
{
    FT_Raster_Params p;
    FT_Outline o;
    spans_to t = { fn, user };
    if (!f->figures) return true;
    outline_of(f, &o);
    if (even_odd) o.flags |= FT_OUTLINE_EVEN_ODD_FILL;
    memset(&p, 0, sizeof(p));
    p.source = &o;
    p.flags = FT_RASTER_FLAG_AA | FT_RASTER_FLAG_DIRECT | FT_RASTER_FLAG_CLIP;
    p.gray_spans = on_spans;
    p.user = &t;
    p.clip_box.xMin = clip[0];
    p.clip_box.yMin = clip[1];
    p.clip_box.xMax = clip[2];
    p.clip_box.yMax = clip[3];
    return FT_Outline_Render(g_ft, &o, &p) == 0;
}

bool player_raster(const float *path, int count, int fill, const megler_gfx_paint *paint, const float *m, const int *clip, player_span_fn fn, void *user)
{
    const int style = paint ? paint->style : MEGLER_GFX_FILL;
    double md[6];
    bool ok = false;
    int i;
    if (!path || count <= 0 || clip[2] <= clip[0] || clip[3] <= clip[1]) return true;
    for (i = 0; i < 6; i++) if (!(fabsf(m[i]) < 1e9f)) return true;
    pthread_mutex_lock(&g_lock);
    if (!g_tried) {
        g_tried = true;
        if (FT_Init_FreeType(&g_ft) || FT_Stroker_New(g_ft, &g_stroker)) g_stroker = NULL;
    }
    if (!g_stroker) goto done;
    for (i = 0; i < 6; i++) md[i] = m[i];
    ok = true;
    if (style != MEGLER_GFX_STROKE) ok = fill_figures(path, count, md, &g_shape) && draw(&g_shape, fill == MEGLER_GFX_EVEN_ODD, clip, fn, user);
    if (ok && style != MEGLER_GFX_FILL) {
        ok = stroke_figures(path, count, m, paint, &g_line) && draw(&g_line, false, clip, fn, user);
        FT_Stroker_Rewind(g_stroker);
    }
done:
    pthread_mutex_unlock(&g_lock);
    return ok;
}

void player_raster_bounds(const float *path, int count, const megler_gfx_paint *paint, const float *m, float *box)
{
    int i = 0, verb = 0, need, k;
    float pad = 0;
    box[0] = box[1] = 1e30f;
    box[2] = box[3] = -1e30f;
    while ((need = verb_at(path, count, &i, &verb)) >= 0) {
        for (k = 0; k < need; k += 2) {
            const float x = m[0] * path[i + k] + m[1] * path[i + k + 1] + m[2], y = m[3] * path[i + k] + m[4] * path[i + k + 1] + m[5];
            if (x < box[0]) box[0] = x;
            if (y < box[1]) box[1] = y;
            if (x > box[2]) box[2] = x;
            if (y > box[3]) box[3] = y;
        }
        i += need;
    }
    if (box[2] < box[0]) {
        box[0] = box[1] = box[2] = box[3] = 0;
        return;
    }
    if (paint && paint->style != MEGLER_GFX_FILL) {
        const float wide = sqrtf(m[0] * m[0] + m[3] * m[3]), high = sqrtf(m[1] * m[1] + m[4] * m[4]);
        pad = paint->stroke_width > 0 ? paint->stroke_width / 2 * (wide > high ? wide : high) : 0.5f;
        /* (How far a corner's point can reach, and a square cap's corner.) */
        pad *= paint->join == MEGLER_GFX_JOIN_MITER && paint->miter_limit > 1.4143f ? paint->miter_limit : 1.4143f;
    }
    box[0] -= pad, box[1] -= pad, box[2] += pad, box[3] += pad;
}

typedef struct mask_to {
    uint8_t *px;
    int stride, x, y;
    bool both;
} mask_to;

static void mask_span(void *user, int y, int x, int len, uint8_t coverage)
{
    const mask_to *t = (const mask_to *)user;
    uint8_t *p = t->px + (size_t)(y - t->y) * (size_t)t->stride + (x - t->x);
    if (!t->both) {
        if (len > 8) memset(p, coverage, (size_t)len);
        else while (len--) *p++ = coverage;
        return;
    }
    for (; len--; p++) if (*p < coverage) *p = coverage;
}

bool player_raster_mask(const float *path, int count, int fill, const megler_gfx_paint *paint, const float *m, const int *box, uint8_t *px, int stride)
{
    mask_to t = { px, stride, box[0], box[1], paint && paint->style == MEGLER_GFX_FILL_AND_STROKE };
    return player_raster(path, count, fill, paint, m, box, mask_span, &t);
}
