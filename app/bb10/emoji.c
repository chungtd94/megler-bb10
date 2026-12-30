/*
 * Pictures for letters: colour emoji. Android's NotoColorEmoji.ttf (and the one an app of EmojiCompat's carries) has a PNG for each glyph, in
 * the tables CBLC (where each is) and CBDT (the pictures and their measures). The phone's FreeType 2.6.1 knows the tables and
 * is built without PNG: it finds no glyph in such a font. So the tables are read here, a picture is decoded as an app's own are
 * (images.c), scaled to the text's size once -- each pixel the average of what it covers: the font has one size, 136 x 128 -- and kept.
 */
#include "player.h"
#include "text.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

bool (*pictures_decode)(const void *png, size_t size, void *pixels, int w, int h, int stride);

/*
 * A glyph's picture: its PNG in the file (size 0: none) and its measures. Until it is first asked for (picture_of) `format` is its record's, and
 * the place and the length are the whole record's: the measures stand before each PNG, so all of them read as the font was opened were
 * 2,192 of the 2,292 pages of Android's, a whole file of 9 MB read a page at a time by whoever drew the first emoji -- half a second at best,
 * and up to 4.7 s, with the app standing still, on a phone whose flash was busy (Instagram Lite on a BlackBerry Passport, 2026-12-28).
 */
typedef struct where {
    uint32_t at, size;
    uint8_t format;                              /* of a record that has not been read: 17, 18 or 19; 0: read */
    uint8_t w, h, advance;
    int8_t left, top;
} where;

struct pictures {
    const uint8_t *font;
    size_t size;
    uint32_t cbdt, cbdt_size, hmtx, hmtx_size;
    int nhm, em, ppem, nglyphs;
    where *glyphs;
};

static uint32_t u16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t u32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

static uint32_t table(const uint8_t *f, size_t size, const char *tag, uint32_t *len)
{
    uint32_t n, i;
    if (size < 12) return 0;
    n = u16(f + 4);
    for (i = 0; i < n && 12 + 16 * (i + 1) <= size; i++) {
        const uint8_t *e = f + 12 + 16 * i;
        uint32_t at = u32(e + 8), l = u32(e + 12);
        if (memcmp(e, tag, 4) != 0) continue;
        if (at >= size || l > size - at) return 0;
        *len = l;
        return at;
    }
    return 0;
}

/*
 * FreeType 2.6.1 takes a CBLC of version 2 alone and refuses the whole font for one of version 3 (Android 10's, of the same layout). It reads
 * the font through a stream of ours, which says 2 where the font says 3.
 */
typedef struct told { FT_StreamRec stream; const uint8_t *font; size_t size, version_at; } told;

static unsigned long told_read(FT_Stream s, unsigned long at, unsigned char *to, unsigned long count)
{
    const told *t = (const told *)s->descriptor.pointer;
    if (at > t->size || count > t->size - at) return count ? 0 : 1;
    memcpy(to, t->font + at, count);
    if (count && at <= t->version_at && t->version_at < at + count) to[t->version_at - at] = 2;
    return count;
}

static void told_close(FT_Stream s) { (void)s; }

FT_Face pictures_face(FT_Library ft, const uint8_t *f, size_t size)
{
    uint32_t len, at = table(f, size, "CBLC", &len);
    FT_Open_Args args;
    FT_Face face = NULL;
    told *t;
    if (!at || len < 8 || u16(f + at) != 3 || !(t = (told *)calloc(1, sizeof(*t)))) return NULL;
    t->font = f;
    t->size = size;
    t->version_at = at + 1;
    t->stream.size = (unsigned long)size;
    t->stream.descriptor.pointer = t;
    t->stream.read = told_read;
    t->stream.close = told_close;
    memset(&args, 0, sizeof(args));
    args.flags = FT_OPEN_STREAM;
    args.stream = &t->stream;
    if (FT_Open_Face(ft, &args, 0, &face) == 0) return face;
    free(t);
    return NULL;
}

/* What stands before the PNG in a record of an image format: the measures (17: five bytes, 18: eight; 19 has them in the index) and the PNG's length. */
static uint32_t record_head(int format) { return format == 17 ? 9 : format == 18 ? 12 : 4; }

static void measures(where *g, const uint8_t *big)
{
    g->h = big[0];
    g->w = big[1];
    g->left = (int8_t)big[2];
    g->top = (int8_t)big[3];
    g->advance = big[4];
}

/* Where a glyph's record is: `at` (of the file), in the CBDT's data, `len` long, in the index's image format. Nothing of it is read. */
static void glyph_set(pictures *p, int glyph, int format, uint32_t at, uint32_t len, const uint8_t *big)
{
    where *g;
    if (glyph < 0 || glyph >= p->nglyphs || len <= record_head(format) || at < p->cbdt || at - p->cbdt > p->cbdt_size || len > p->cbdt_size - (at - p->cbdt)) return;
    if (format != 17 && format != 18 && (format != 19 || !big)) return;
    g = &p->glyphs[glyph];
    g->at = at;
    g->size = len;
    g->format = (uint8_t)format;
    if (format == 19) measures(g, big);
}

/* A glyph's picture, its record read where it has not been; NULL when it has none. */
static const where *picture_of(pictures *p, FT_UInt glyph)
{
    where *g = glyph < (FT_UInt)p->nglyphs ? &p->glyphs[glyph] : NULL;
    if (g && g->format) {
        const uint8_t *d = p->font + g->at;
        const uint32_t head = record_head(g->format), png = u32(d + head - 4);
        if (g->format != 19) measures(g, d);
        g->at += head;
        g->size = png <= g->size - head ? png : 0;
        g->format = 0;
    }
    return g && g->size ? g : NULL;
}

pictures *pictures_open(const uint8_t *f, size_t size, int *em)
{
    uint32_t cblc, cblc_size, cbdt, cbdt_size, head, len, at, sizes, i, best = 0, subs, k;
    const uint8_t *s;
    pictures *p;
    if (!(cblc = table(f, size, "CBLC", &cblc_size)) || !(cbdt = table(f, size, "CBDT", &cbdt_size)) || !(head = table(f, size, "head", &len)) || len < 20) return NULL;
    if (cblc_size < 8 + 48 || !(at = table(f, size, "maxp", &len)) || len < 6) return NULL;
    sizes = u32(f + cblc + 4);
    /* The largest of the sizes the font has. */
    for (i = 0; i < sizes && 8 + 48 * (i + 1) <= cblc_size; i++)
        if (f[cblc + 8 + 48 * i + 45] > f[cblc + 8 + 48 * best + 45]) best = i;
    s = f + cblc + 8 + 48 * best;
    p = (pictures *)calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->font = f;
    p->size = size;
    p->cbdt = cbdt;
    p->cbdt_size = cbdt_size;
    p->em = (int)u16(f + head + 18);
    p->ppem = s[45];
    p->nglyphs = (int)u16(f + at + 4);
    p->glyphs = (where *)calloc((size_t)p->nglyphs + 1, sizeof(where));
    if ((at = table(f, size, "hhea", &len)) != 0 && len >= 36) {
        p->nhm = (int)u16(f + at + 34);
        p->hmtx = table(f, size, "hmtx", &p->hmtx_size);
    }
    if (!p->glyphs || !p->em || !p->ppem) {
        free(p->glyphs);
        free(p);
        return NULL;
    }
    subs = u32(s + 8);
    at = u32(s);
    for (i = 0; i < subs; i++) {
        const uint8_t *e, *x;
        uint32_t first, last, off, index, image, data, g;
        if (at > cblc_size || 8 * (i + 1) > cblc_size - at) break;
        e = f + cblc + at + 8 * i;
        first = u16(e);
        last = u16(e + 2);
        off = u32(e + 4);
        if (last < first || off > cblc_size - at || cblc_size - at - off < 8) continue;
        x = f + cblc + at + off;
        index = u16(x);
        image = u16(x + 2);
        data = cbdt + u32(x + 4);
        len = cblc_size - at - off;                  /* what is left of the table */
        if (index == 1 && 8 + 4 * (last - first + 2) <= len) {
            for (g = first; g <= last; g++) glyph_set(p, (int)g, (int)image, data + u32(x + 8 + 4 * (g - first)), u32(x + 12 + 4 * (g - first)) - u32(x + 8 + 4 * (g - first)), NULL);
        } else if (index == 3 && 8 + 2 * (last - first + 2) <= len) {
            for (g = first; g <= last; g++) glyph_set(p, (int)g, (int)image, data + u16(x + 8 + 2 * (g - first)), u16(x + 10 + 2 * (g - first)) - u16(x + 8 + 2 * (g - first)), NULL);
        } else if (index == 2 && len >= 20) {
            for (g = first; g <= last; g++) glyph_set(p, (int)g, (int)image, data + u32(x + 8) * (g - first), u32(x + 8), x + 12);
        } else if (index == 4 && len >= 12 && 12 + 4 * (u32(x + 8) + 1) <= len) {
            for (k = 0; k < u32(x + 8); k++) glyph_set(p, (int)u16(x + 12 + 4 * k), (int)image, data + u16(x + 14 + 4 * k), u16(x + 18 + 4 * k) - u16(x + 14 + 4 * k), NULL);
        } else if (index == 5 && len >= 24 && 24 + 2 * u32(x + 20) <= len) {
            for (k = 0; k < u32(x + 20); k++) glyph_set(p, (int)u16(x + 24 + 2 * k), (int)image, data + u32(x + 8) * k, u32(x + 8), x + 12);
        }
    }
    *em = p->em;
    return p;
}

float pictures_advance(pictures *p, FT_UInt glyph)
{
    uint32_t i = (int)glyph < p->nhm ? glyph : (uint32_t)(p->nhm - 1);
    const where *g;
    if (p->hmtx && p->nhm > 0 && 4 * (i + 1) <= p->hmtx_size) return (float)u16(p->font + p->hmtx + 4 * i);
    return (g = picture_of(p, glyph)) != NULL ? (float)g->advance * (float)p->em / (float)p->ppem : 0;
}

bool pictures_box(pictures *p, FT_UInt glyph, float *left, float *top, float *w, float *h)
{
    const where *g = picture_of(p, glyph);
    if (!g || !g->w || !g->h) return false;
    *left = (float)g->left / (float)p->ppem;
    *top = (float)g->top / (float)p->ppem;
    *w = (float)g->w / (float)p->ppem;
    *h = (float)g->h / (float)p->ppem;
    return true;
}

/* ----------------------------------------------------------------------------------------- the pictures at their sizes */

#define KEPT 256
static struct {
    pictures *p;
    FT_UInt glyph;
    int w, h;
    uint32_t version;
    uint32_t used;
    uint32_t *px;
} g_kept[KEPT];
static uint32_t g_turn;

/* A glyph's whole picture, decoded; the last few are kept: the same emoji at two sizes, a big one drawn turned. */
static const uint32_t *whole(pictures *p, FT_UInt glyph, int *w, int *h)
{
    static struct { pictures *p; FT_UInt glyph; uint32_t *px; } last[4];
    static int at;
    const where *g = picture_of(p, glyph);
    int i;
    if (!g) return NULL;
    *w = g->w;
    *h = g->h;
    for (i = 0; i < 4; i++)
        if (last[i].px && last[i].p == p && last[i].glyph == glyph) return last[i].px;
    at = (at + 1) & 3;
    free(last[at].px);
    last[at].px = (uint32_t *)calloc((size_t)g->w * (size_t)g->h, 4);
    last[at].p = p;
    last[at].glyph = glyph;
    if (last[at].px && (!pictures_decode || !pictures_decode(p->font + g->at, g->size, last[at].px, g->w, g->h, g->w * 4))) {
        free(last[at].px);
        last[at].px = NULL;
    }
    return last[at].px;
}

/* Each pixel the average of what it covers of the picture; larger than the picture, between its four nearest. */
static void scale(const uint32_t *s, int sw, int sh, uint32_t *d, int w, int h)
{
    int x, y, i, j, c;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            float sum[4] = { 0, 0, 0, 0 }, x0, x1, y0, y1, area = 0;
            uint32_t v = 0;
            if (w >= sw) x0 = (x + 0.5f) * sw / w - 0.5f, x1 = x0 + 1; else x0 = (float)x * sw / w, x1 = (float)(x + 1) * sw / w;
            if (h >= sh) y0 = (y + 0.5f) * sh / h - 0.5f, y1 = y0 + 1; else y0 = (float)y * sh / h, y1 = (float)(y + 1) * sh / h;
            for (j = (int)floorf(y0); (float)j < y1; j++) {
                const float b = (j + 1 < y1 ? j + 1 : y1) - (j > y0 ? j : y0);
                for (i = (int)floorf(x0); (float)i < x1; i++) {
                    const float a = ((i + 1 < x1 ? i + 1 : x1) - (i > x0 ? i : x0)) * b;
                    if (a <= 0) continue;
                    area += a;
                    if (i < 0 || j < 0 || i >= sw || j >= sh) continue;
                    for (c = 0; c < 4; c++) sum[c] += a * (float)(s[(size_t)j * (size_t)sw + (size_t)i] >> (8 * c) & 255);
                }
            }
            if (area > 0) for (c = 0; c < 4; c++) v |= (uint32_t)(sum[c] / area + 0.5f) << (8 * c);
            d[(size_t)y * (size_t)w + (size_t)x] = v;
        }
}

const void *pictures_image(pictures *p, FT_UInt glyph, int w, int h, uint32_t *id, uint32_t *version)
{
    static uint32_t versions;
    int i, slot = 0, sw, sh;
    const uint32_t *px;
    if (!picture_of(p, glyph) || w <= 0 || h <= 0 || w > 1024 || h > 1024) return NULL;
    g_turn++;
    for (i = 0; i < KEPT; i++) {
        if (g_kept[i].px && g_kept[i].p == p && g_kept[i].glyph == glyph && g_kept[i].w == w && g_kept[i].h == h) break;
        if (!g_kept[i].px ? g_kept[slot].px != NULL : g_kept[slot].px && g_kept[i].used < g_kept[slot].used) slot = i;
    }
    if (i == KEPT) {
        uint32_t *to;
        i = slot;
        if (!(px = whole(p, glyph, &sw, &sh)) || !(to = (uint32_t *)malloc((size_t)w * (size_t)h * 4))) return NULL;
        scale(px, sw, sh, to, w, h);
        free(g_kept[i].px);
        g_kept[i].px = to;
        g_kept[i].p = p;
        g_kept[i].glyph = glyph;
        g_kept[i].w = w;
        g_kept[i].h = h;
        g_kept[i].version = ++versions;
    }
    g_kept[i].used = g_turn;
    /* (The core's bitmaps are numbered from 1.) */
    *id = 0xF0000000u + (uint32_t)i;
    *version = g_kept[i].version;
    return g_kept[i].px;
}
