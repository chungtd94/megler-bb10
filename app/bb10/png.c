/*
 * Megler on BlackBerry 10: PNG, read and written (megler_gfx_host's image_size, image_decode, image_encode: BitmapFactory, an app's icons and nine
 * patches, Bitmap.compress). Until 2026-12-28 the core's tests' stand-in did both: a byte at a time, three copies of the picture in memory, two
 * divisions a pixel of numbers no register holds, and no interlaced picture at all.
 *
 * Reading: the file's IDAT chunks are inflated where they are, some rows at a time (ROWS_BYTES), each row's filter undone in place and the row put
 * straight where it goes in the app's bitmap: 32-bit 0xAARRGGBB, premultiplied as Skia rounds it. A picture asked for smaller (inSampleSize) has
 * the pixels in the middle of what each stands for, as Android's decoder takes them. A file that breaks off gives what came of it, the rest clear,
 * as Android's does; checksums are not looked at. A picture of 16 bits a sample is read by its upper eight.
 *
 * Writing: a row at a time, by the filter that leaves the smallest differences (libpng's own rule), deflated and handed over 32 KB at a time; a
 * picture without a see-through pixel has no alpha in the file, as Android's.
 *
 * Nothing here is BlackBerry's: tools/test-pictures.sh builds it on a PC, for its processor and for ARM, and compares it with another decoder.
 */
#include "png.h"

#include <stdlib.h>
#include <string.h>

#include "zlib.h"

#if defined(__ARM_NEON__) || defined(__ARM_NEON)
#include <arm_neon.h>
#define NEON 1
#else
#define NEON 0
#endif

#define ROWS_BYTES (128 * 1024)          /* inflated at a time: zlib keeps a window of 32 KB of what it gave, copied at each call */
#define SLACK 32                         /* bytes past a row's end the wide loads may read */

static const uint8_t k_signature[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v; }

/* A colour times its alpha, rounded as Skia rounds it (SkMulDiv255Round). */
static inline uint32_t times(uint32_t c, uint32_t a)
{
    const uint32_t p = c * a + 128;
    return (p + (p >> 8)) >> 8;
}
static inline uint32_t pixel(uint32_t r, uint32_t g, uint32_t b, uint32_t a)
{
    if (a != 255) r = times(r, a), g = times(g, a), b = times(b, a);
    return a << 24 | r << 16 | g << 8 | b;
}

/* ---------------------------------------------------------------------------------------------------------- reading */

typedef struct png {
    uint32_t w, h;
    int depth, type, channels, step;     /* step: whole bytes from a pixel to the next, 1 where there is less than one */
    bool interlaced;
    bool keyed;                          /* a colour that stands for clear, in pictures with neither alpha nor palette */
    uint32_t key[3];
    uint32_t table[256];                 /* a palette's or up to 8 bits of grey's pixels, ready made */
    const uint8_t *at, *end;             /* the next chunk, the file's end */
    int head;                            /* bytes of zlib's own header still to be gone over (2 at first) */
    z_stream z;
    bool over;                           /* nothing more comes of the stream */
} png;

static bool header(const uint8_t *d, size_t n, png *p)
{
    static const uint8_t channels[7] = { 1, 0, 3, 1, 2, 0, 4 };
    memset(p, 0, sizeof(*p));
    if (!d || n < 33 || memcmp(d, k_signature, 8) || be32(d + 8) != 13 || memcmp(d + 12, "IHDR", 4)) return false;
    p->w = be32(d + 16);
    p->h = be32(d + 20);
    p->depth = d[24];
    p->type = d[25];
    p->interlaced = d[28] == 1;
    if (d[26] || d[27] || d[28] > 1 || p->type > 6 || !channels[p->type]) return false;
    if (p->depth != 8 && p->depth != 16 && !((p->type == 0 || p->type == 3) && (p->depth == 1 || p->depth == 2 || p->depth == 4))) return false;
    if (p->type == 3 && p->depth == 16) return false;
    /* (No count of bytes below outgrows 32 bits: a row of the widest is 256 KB, and the picture never in memory whole but where it is asked for so.) */
    if (!p->w || !p->h || p->w > 32767 || p->h > 32767) return false;
    p->channels = channels[p->type];
    p->step = p->channels * p->depth / 8;
    if (!p->step) p->step = 1;
    p->at = d + 33;
    p->end = d + n;
    return true;
}

bool player_png_is(const uint8_t *d, size_t n) { return n > 8 && !memcmp(d, k_signature, 8); }

bool player_png_size(const uint8_t *d, size_t n, int *w, int *h)
{
    png p;
    if (!header(d, n, &p)) return false;
    *w = (int)p.w;
    *h = (int)p.h;
    return true;
}

/* To the first IDAT: the palette and what is clear on the way, and the table of pixels made of them. */
static bool prologue(png *p)
{
    const uint8_t *palette = NULL, *clear = NULL;
    uint32_t colours = 0, nclear = 0, i;
    for (;;) {
        const uint8_t *type = p->at + 4, *data = p->at + 8;
        uint32_t len;
        if (p->end - p->at <= 8) return false;
        if (!memcmp(type, "IDAT", 4)) break;
        len = be32(p->at);
        if ((size_t)(p->end - p->at) < 12 + (unsigned long long)len || !memcmp(type, "IEND", 4)) return false;
        if (!memcmp(type, "PLTE", 4)) palette = data, colours = len / 3 > 256 ? 256 : len / 3;
        else if (!memcmp(type, "tRNS", 4)) clear = data, nclear = len;
        p->at += 12 + (size_t)len;
    }
    if (p->type == 3) {
        if (!colours) return false;
        /* (An index past the palette's end is opaque black, as libpng leaves it.) */
        for (i = 0; i < 256; i++) p->table[i] = 0xFF000000u;
        for (i = 0; i < colours; i++) p->table[i] = pixel(palette[3 * i], palette[3 * i + 1], palette[3 * i + 2], i < nclear ? clear[i] : 255);
    } else if (p->type == 0) {
        if (clear && nclear >= 2) p->keyed = true, p->key[0] = (uint32_t)clear[0] << 8 | clear[1];
        if (p->depth <= 8) {
            const uint32_t most = (1u << p->depth) - 1;
            for (i = 0; i <= most; i++) {
                const uint32_t grey = i * 255 / most;
                p->table[i] = p->keyed && i == (p->key[0] & most) ? 0 : 0xFF000000u | grey << 16 | grey << 8 | grey;
            }
        }
    } else if (p->type == 2 && clear && nclear >= 6) {
        p->keyed = true;
        for (i = 0; i < 3; i++) p->key[i] = ((uint32_t)clear[2 * i] << 8 | clear[2 * i + 1]) & ((1u << p->depth) - 1);
    }
    return true;
}

/* The next IDAT chunk to the stream; false where there is none. The two bytes of zlib's header are gone over: the stream is read without its sum. */
static bool feed(png *p)
{
    while (!p->z.avail_in) {
        uint32_t len;
        if (p->end - p->at <= 8 || memcmp(p->at + 4, "IDAT", 4)) return false;
        len = be32(p->at);
        /* (A file cut short in its picture: what there is of it.) */
        if (len > (size_t)(p->end - p->at) - 8) len = (uint32_t)(p->end - p->at) - 8;
        p->z.next_in = (Bytef *)(uintptr_t)(p->at + 8);
        p->z.avail_in = len;
        p->at = (size_t)(p->end - p->at) - 8 - len >= 4 ? p->at + 12 + len : p->end;
        while (p->head && p->z.avail_in) p->head--, p->z.next_in++, p->z.avail_in--;
    }
    return true;
}

/* `want` bytes of the stream into `to`; how many came. */
static size_t inflated(png *p, uint8_t *to, size_t want)
{
    p->z.next_out = to;
    p->z.avail_out = (uInt)want;
    while (p->z.avail_out && !p->over) {
        int r;
        if (!feed(p)) break;
        r = inflate(&p->z, Z_NO_FLUSH);
        if (r != Z_OK) p->over = true;
    }
    return want - p->z.avail_out;
}

#if NEON
static inline uint8x8_t load4(const uint8_t *p) { return vreinterpret_u8_u32(vld1_lane_u32((const uint32_t *)(const void *)p, vdup_n_u32(0), 0)); }
static inline void store4(uint8_t *p, uint8x8_t v) { vst1_lane_u32((uint32_t *)(void *)p, vreinterpret_u32_u8(v), 0); }
static inline void store3(uint8_t *p, uint8x8_t v)
{
    vst1_lane_u16((uint16_t *)(void *)p, vreinterpret_u16_u8(v), 0);
    vst1_lane_u8(p + 2, v, 2);
}
static inline uint8x8_t nearest(uint8x8_t a, uint8x8_t b, uint8x8_t c)
{
    const uint16x8_t pa = vabdl_u8(b, c), pb = vabdl_u8(a, c), pc = vabdq_u16(vaddl_u8(a, b), vaddl_u8(c, c));
    const uint16x8_t is_a = vandq_u16(vcleq_u16(pa, pb), vcleq_u16(pa, pc)), is_b = vcleq_u16(pb, pc);
    return vbsl_u8(vmovn_u16(is_a), a, vbsl_u8(vmovn_u16(is_b), b, c));
}
#endif

static inline int paeth(int a, int b, int c)
{
    const int pa = abs(b - c), pb = abs(a - c), pc = abs(a + b - 2 * c);
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

/* A row was stored as its difference from what is to its left and above, in one of five ways: `n` bytes of it made what they were. */
static void unfilter(uint8_t *row, const uint8_t *up, size_t n, size_t step, int how)
{
    size_t i = 0;
    if (how == 1) {
#if NEON
        if (step == 4) {
            const uint8x16_t none = vdupq_n_u8(0);
            uint8x16_t left = none;
            for (; i + 16 <= n; i += 16) {
                uint8x16_t v = vld1q_u8(row + i);
                v = vaddq_u8(v, vextq_u8(none, v, 12));
                v = vaddq_u8(v, vextq_u8(none, v, 8));
                v = vaddq_u8(v, left);
                vst1q_u8(row + i, v);
                left = vreinterpretq_u8_u32(vdupq_lane_u32(vget_high_u32(vreinterpretq_u32_u8(v)), 1));
            }
        } else if (step == 3) {
            uint8x8_t left = vdup_n_u8(0);
            for (; i + 4 <= n; i += 3) {
                left = vadd_u8(left, load4(row + i));
                store3(row + i, left);
            }
        }
#endif
        for (i = i < step ? step : i; i < n; i++) row[i] = (uint8_t)(row[i] + row[i - step]);
    } else if (how == 2) {
#if NEON
        for (; i + 16 <= n; i += 16) vst1q_u8(row + i, vaddq_u8(vld1q_u8(row + i), vld1q_u8(up + i)));
#endif
        for (; i < n; i++) row[i] = (uint8_t)(row[i] + up[i]);
    } else if (how == 3) {
#if NEON
        if (step == 4 || step == 3) {
            uint8x8_t left = vdup_n_u8(0);
            for (; i + 4 <= n; i += step) {
                left = vadd_u8(vhadd_u8(left, load4(up + i)), load4(row + i));
                if (step == 4) store4(row + i, left);
                else store3(row + i, left);
            }
        }
#endif
        for (; i < step && i < n; i++) row[i] = (uint8_t)(row[i] + up[i] / 2);
        for (; i < n; i++) row[i] = (uint8_t)(row[i] + (row[i - step] + up[i]) / 2);
    } else if (how == 4) {
#if NEON
        if (step == 4 || step == 3) {
            uint8x8_t a = vdup_n_u8(0), c = a;
            for (; i + 4 <= n; i += step) {
                const uint8x8_t b = load4(up + i);
                a = vadd_u8(nearest(a, b, c), load4(row + i));
                if (step == 4) store4(row + i, a);
                else store3(row + i, a);
                c = b;
            }
        }
#endif
        for (; i < step && i < n; i++) row[i] = (uint8_t)(row[i] + up[i]);
        for (; i < n; i++) row[i] = (uint8_t)(row[i] + paeth(row[i - step], up[i], up[i - step]));
    }
}

/* A row of the file's samples as `n` pixels. */
static void convert(const png *p, const uint8_t *in, uint32_t *out, uint32_t n)
{
    uint32_t i = 0;
    if (p->type == 3 || (p->type == 0 && p->depth <= 8)) {
        const uint32_t *t = p->table;
        if (p->depth == 8) for (; i < n; i++) out[i] = t[in[i]];
        else {
            const int depth = p->depth, most = (1 << depth) - 1;
            for (; i < n; i++) {
                const uint32_t bit = i * (uint32_t)depth;
                out[i] = t[(in[bit >> 3] >> (8 - depth - (int)(bit & 7))) & most];
            }
        }
    } else if (p->depth == 8 && p->type == 6) {
#if NEON
        for (; i + 8 <= n; i += 8) {
            const uint8x8x4_t v = vld4_u8(in + 4 * i);
            const uint16x8_t r = vmull_u8(v.val[0], v.val[3]), g = vmull_u8(v.val[1], v.val[3]), b = vmull_u8(v.val[2], v.val[3]);
            uint8x8x4_t o;
            o.val[0] = vraddhn_u16(b, vrshrq_n_u16(b, 8));
            o.val[1] = vraddhn_u16(g, vrshrq_n_u16(g, 8));
            o.val[2] = vraddhn_u16(r, vrshrq_n_u16(r, 8));
            o.val[3] = v.val[3];
            vst4_u8((uint8_t *)(out + i), o);
        }
#endif
        for (; i < n; i++) out[i] = pixel(in[4 * i], in[4 * i + 1], in[4 * i + 2], in[4 * i + 3]);
    } else if (p->depth == 8 && p->type == 2 && !p->keyed) {
#if NEON
        for (; i + 8 <= n; i += 8) {
            const uint8x8x3_t v = vld3_u8(in + 3 * i);
            uint8x8x4_t o;
            o.val[0] = v.val[2];
            o.val[1] = v.val[1];
            o.val[2] = v.val[0];
            o.val[3] = vdup_n_u8(255);
            vst4_u8((uint8_t *)(out + i), o);
        }
#endif
        for (; i < n; i++) out[i] = 0xFF000000u | (uint32_t)in[3 * i] << 16 | (uint32_t)in[3 * i + 1] << 8 | in[3 * i + 2];
    } else if (p->depth == 8 && p->type == 4) {
        for (; i < n; i++) out[i] = pixel(in[2 * i], in[2 * i], in[2 * i], in[2 * i + 1]);
    } else {
        /* (16 bits a sample, or a colour that stands for clear.) */
        const int wide = p->depth == 16, ch = p->channels;
        for (; i < n; i++) {
            uint32_t v[4] = { 0, 0, 0, 0 }, a = 255;
            int k;
            for (k = 0; k < ch; k++, in += 1 + wide) v[k] = wide ? (uint32_t)in[0] << 8 | in[1] : in[0];
            if (p->type == 0) {
                if (p->keyed && v[0] == p->key[0]) a = 0;
                v[1] = v[2] = v[0];
            } else if (p->type == 4) {
                a = v[1] >> (8 * wide);
                v[1] = v[2] = v[0];
            } else if (p->type == 6) a = v[3] >> (8 * wide);
            else if (p->keyed && v[0] == p->key[0] && v[1] == p->key[1] && v[2] == p->key[2]) a = 0;
            out[i] = pixel(v[0] >> (8 * wide), v[1] >> (8 * wide), v[2] >> (8 * wide), a);
        }
    }
}

/* Where the rows go: the bitmap asked for, or an interlaced picture's own size. */
typedef struct target {
    uint8_t *pixels;
    size_t stride;
    uint32_t w, h, from_w, from_h;       /* the size asked for, and the picture's */
    uint32_t next;                       /* its next row to be put */
    uint32_t *line, *map;                /* a row whole and the pixels taken of it, where the widths are not the same */
    int x0, dx, y0, dy;                  /* an interlaced pass's */
} target;

static uint32_t middle(uint32_t i, uint32_t of, uint32_t from) { return (uint32_t)((2ull * i + 1) * from / (2ull * of)); }

static void put_row(const png *p, target *t, const uint8_t *row, uint32_t n, uint32_t y)
{
    uint32_t i;
    if (p->interlaced) {
        uint32_t *out = (uint32_t *)(void *)(t->pixels + (size_t)((uint32_t)t->y0 + y * (uint32_t)t->dy) * t->stride) + t->x0;
        convert(p, row, t->line, n);
        for (i = 0; i < n; i++, out += t->dx) *out = t->line[i];
        return;
    }
    while (t->next < t->h && middle(t->next, t->h, t->from_h) == y) {
        uint32_t *out = (uint32_t *)(void *)(t->pixels + (size_t)t->next * t->stride);
        if (!t->map) convert(p, row, out, n);
        else {
            convert(p, row, t->line, n);
            for (i = 0; i < t->w; i++) out[i] = t->line[t->map[i]];
        }
        t->next++;
    }
}

/* The picture's rows, or those of one pass of an interlaced one, each put as it is ready; false where the stream or the memory ended before the last. */
static bool rows(png *p, target *t, uint32_t w, uint32_t h)
{
    const size_t line = ((size_t)w * (size_t)p->channels * (size_t)p->depth + 7) / 8 + 1;
    uint32_t many = (uint32_t)(ROWS_BYTES / line), y = 0;
    uint8_t *buf;
    bool ok = true;
    if (!many) many = 1;
    if (many > h) many = h;
    /* The row before the first of them stands before it, all zeroes at first. */
    buf = (uint8_t *)malloc(line * ((size_t)many + 1) + SLACK);
    if (!buf) return false;
    memset(buf, 0, line);
    while (ok && y < h) {
        const uint32_t now = h - y < many ? h - y : many;
        const size_t got = inflated(p, buf + line, line * now);
        const uint32_t whole = (uint32_t)(got / line);
        uint32_t k;
        for (k = 0; k < whole; k++, y++) {
            uint8_t *row = buf + line * ((size_t)k + 1);
            if (row[0] > 4) break;
            unfilter(row + 1, row + 1 - line, line - 1, (size_t)p->step, row[0]);
            put_row(p, t, row + 1, w, y);
        }
        ok = k == now;
        if (k) memcpy(buf, buf + line * k, line);
    }
    free(buf);
    return ok;
}

bool player_png_decode(const uint8_t *d, size_t n, void *pixels, int width, int height, int stride)
{
    static const uint8_t x0[7] = { 0, 4, 0, 2, 0, 1, 0 }, y0[7] = { 0, 0, 4, 0, 2, 0, 1 }, dx[7] = { 8, 8, 4, 4, 2, 2, 1 }, dy[7] = { 8, 8, 8, 4, 4, 2, 2 };
    png p;
    target t;
    uint8_t *whole = NULL;
    bool any = false;
    uint32_t i;
    if (!pixels || width <= 0 || height <= 0 || !header(d, n, &p) || !prologue(&p)) return false;
    memset(&t, 0, sizeof(t));
    t.pixels = (uint8_t *)pixels;
    t.stride = (size_t)stride;
    t.w = (uint32_t)width;
    t.h = (uint32_t)height;
    t.from_w = p.w;
    t.from_h = p.h;
    p.head = 2;
    if (inflateInit2(&p.z, -15) != Z_OK) return false;
    if (t.w != p.w || p.interlaced) {
        t.line = (uint32_t *)malloc((size_t)p.w * 4 + SLACK);
        t.map = (uint32_t *)malloc((size_t)t.w * 4);
        if (!t.line || !t.map) goto done;
        for (i = 0; i < t.w; i++) t.map[i] = middle(i, t.w, p.w);
    }
    if (!p.interlaced) {
        rows(&p, &t, p.w, p.h);
        any = t.next > 0;
        for (i = t.next; i < t.h; i++) memset(t.pixels + (size_t)i * t.stride, 0, (size_t)t.w * 4);
    } else {
        /* (Its seven passes put at the picture's own size, in the bitmap where that is the one asked for.) */
        const bool own = t.w == p.w && t.h == p.h;
        int pass;
        if (!own) {
            if (!(whole = (uint8_t *)calloc((size_t)p.w * p.h, 4))) goto done;
            t.pixels = whole;
            t.stride = (size_t)p.w * 4;
        } else for (i = 0; i < t.h; i++) memset(t.pixels + (size_t)i * t.stride, 0, (size_t)t.w * 4);
        for (pass = 0; pass < 7; pass++) {
            const uint32_t pw = p.w > x0[pass] ? (p.w - x0[pass] + dx[pass] - 1) / dx[pass] : 0, ph = p.h > y0[pass] ? (p.h - y0[pass] + dy[pass] - 1) / dy[pass] : 0;
            if (!pw || !ph) continue;
            t.x0 = x0[pass], t.dx = dx[pass], t.y0 = y0[pass], t.dy = dy[pass];
            if (!rows(&p, &t, pw, ph)) break;
            any = true;
        }
        if (!own && any)
            for (i = 0; i < t.h; i++) {
                const uint32_t *from = (const uint32_t *)(const void *)(whole + (size_t)middle(i, t.h, p.h) * p.w * 4);
                uint32_t *out = (uint32_t *)(void *)((uint8_t *)pixels + (size_t)i * (size_t)stride), x;
                for (x = 0; x < t.w; x++) out[x] = from[t.map[x]];
            }
    }
done:
    inflateEnd(&p.z);
    free(t.line);
    free(t.map);
    free(whole);
    return any;
}

/* ---------------------------------------------------------------------------------------------------------- writing */

#define OUT_BYTES (32 * 1024)

typedef struct png_out {
    megler_gfx_write write;
    void *sink;
    z_stream z;
    uint8_t buf[OUT_BYTES + 12];         /* a chunk: its length and name before what it holds, its sum after */
} png_out;

/* A chunk whose `n` bytes stand at `c` + 8, with room for its sum after them. */
static bool chunk(png_out *o, uint8_t *c, const char *type, uint32_t n)
{
    put32(c, n);
    memcpy(c + 4, type, 4);
    put32(c + 8 + n, (uint32_t)crc32(crc32(0, NULL, 0), c + 4, n + 4));
    return o->write(o->sink, c, (size_t)n + 12);
}

static bool deflated(png_out *o, const uint8_t *data, size_t n, int flush)
{
    o->z.next_in = (Bytef *)(uintptr_t)data;
    o->z.avail_in = (uInt)n;
    for (;;) {
        const int r = deflate(&o->z, flush);
        if (r == Z_STREAM_ERROR) return false;
        if (!o->z.avail_out || (r == Z_STREAM_END && o->z.avail_out < OUT_BYTES)) {
            if (!chunk(o, o->buf, "IDAT", OUT_BYTES - o->z.avail_out)) return false;
            o->z.next_out = o->buf + 8;
            o->z.avail_out = OUT_BYTES;
        }
        if (flush == Z_FINISH ? r == Z_STREAM_END : !o->z.avail_in) return true;
    }
}

/* `n` bytes of the row by one of the filters into `out`, and how far they are from nothing: the sum of their sizes as signed bytes. */
static uint32_t filter(uint8_t *out, const uint8_t *row, const uint8_t *up, size_t n, size_t step, int how)
{
    uint32_t sum = 0;
    size_t i = 0;
    for (; i < step && i < n; i++) {
        out[i] = (uint8_t)(how == 2 || how == 4 ? row[i] - up[i] : row[i]);
        sum += (uint32_t)abs((int8_t)out[i]);
    }
#if NEON
    {
        uint32x4_t far = vdupq_n_u32(0);
        for (; i + 8 <= n; i += 8) {
            const uint8x8_t v = vld1_u8(row + i);
            uint8x8_t o = v;
            if (how == 1) o = vsub_u8(v, vld1_u8(row + i - step));
            else if (how == 2) o = vsub_u8(v, vld1_u8(up + i));
            else if (how == 4) o = vsub_u8(v, nearest(vld1_u8(row + i - step), vld1_u8(up + i), vld1_u8(up + i - step)));
            vst1_u8(out + i, o);
            far = vpadalq_u16(far, vmovl_u8(vreinterpret_u8_s8(vabs_s8(vreinterpret_s8_u8(o)))));
        }
        sum += vgetq_lane_u32(far, 0) + vgetq_lane_u32(far, 1) + vgetq_lane_u32(far, 2) + vgetq_lane_u32(far, 3);
    }
#endif
    for (; i < n; i++) {
        out[i] = (uint8_t)(how == 1 ? row[i] - row[i - step] : how == 2 ? row[i] - up[i] : how == 4 ? row[i] - paeth(row[i - step], up[i], up[i - step]) : row[i]);
        sum += (uint32_t)abs((int8_t)out[i]);
    }
    return sum;
}

/* `n` pixels as the file has them: red, green, blue, and the alpha where there is any, the colours no longer multiplied by it. */
static void samples(const uint8_t *in, uint8_t *out, int n, bool opaque, const uint32_t *whole)
{
    int i = 0;
#if NEON
    for (; opaque && i + 8 <= n; i += 8) {
        const uint8x8x4_t v = vld4_u8(in + 4 * (size_t)i);
        uint8x8x3_t o;
        o.val[0] = v.val[2];
        o.val[1] = v.val[1];
        o.val[2] = v.val[0];
        vst3_u8(out + 3 * (size_t)i, o);
    }
#endif
    in += 4 * (size_t)i;
    out += (opaque ? 3 : 4) * (size_t)i;
    for (; i < n; i++, in += 4) {
        const uint32_t a = in[3];
        if (opaque || a == 255) out[0] = in[2], out[1] = in[1], out[2] = in[0];
        else {
            /* (A colour above its alpha, which no premultiplied pixel has, is the most there is.) */
            const uint32_t s = whole[a], r = (in[2] * s + (1u << 23)) >> 24, g = (in[1] * s + (1u << 23)) >> 24, b = (in[0] * s + (1u << 23)) >> 24;
            out[0] = in[2] > a ? 255 : (uint8_t)r, out[1] = in[1] > a ? 255 : (uint8_t)g, out[2] = in[0] > a ? 255 : (uint8_t)b;
        }
        if (opaque) out += 3;
        else out[3] = (uint8_t)a, out += 4;
    }
}

static bool all_opaque(const uint8_t *p, int w, int h, int stride)
{
    int x, y;
    for (y = 0; y < h; y++, p += stride) {
        const uint32_t *row = (const uint32_t *)(const void *)p;
        uint32_t all = 0xFFFFFFFFu;
        for (x = 0; x < w; x++) all &= row[x];
        if (all >> 24 != 255) return false;
    }
    return true;
}

bool player_png_encode(const void *pixels, int width, int height, int stride, megler_gfx_write write, void *sink)
{
    const uint8_t *in = (const uint8_t *)pixels;
    const bool opaque = pixels && width > 0 && height > 0 && all_opaque(in, width, height, stride);
    const size_t step = opaque ? 3 : 4, line = (size_t)(width > 0 ? width : 0) * step;
    static const uint8_t ways[4] = { 0, 1, 2, 4 };
    uint8_t head[33 + 25], *mem = NULL, *row, *up, *best, *other;
    uint32_t whole[256];
    png_out *o = NULL;
    bool ok = false;
    int y, k;
    if (!pixels || width <= 0 || height <= 0 || !write) return false;
    for (whole[0] = 0, k = 1; k < 256; k++) whole[k] = ((255u << 24) + (uint32_t)k / 2) / (uint32_t)k;
    o = (png_out *)calloc(1, sizeof(*o));
    mem = (uint8_t *)calloc(1, 4 * (line + 1 + SLACK));
    if (!o || !mem) goto done;
    o->write = write;
    o->sink = sink;
    /* (Four: a photograph and a page of text each within a few percent of six's size, in half its time.) */
    if (deflateInit2(&o->z, 4, Z_DEFLATED, 15, 8, Z_DEFAULT_STRATEGY) != Z_OK) goto done;
    o->z.next_out = o->buf + 8;
    o->z.avail_out = OUT_BYTES;
    memcpy(head, k_signature, 8);
    put32(head + 16, (uint32_t)width);
    put32(head + 20, (uint32_t)height);
    head[24] = 8;
    head[25] = opaque ? 2 : 6;
    head[26] = head[27] = head[28] = 0;
    ok = write(sink, head, 8) && chunk(o, head + 8, "IHDR", 13);
    row = mem + 1;
    up = row + line + 1 + SLACK;
    best = up + line + 1 + SLACK;
    other = best + line + 1 + SLACK;
    for (y = 0; ok && y < height; y++, in += stride) {
        uint32_t least = 0xFFFFFFFFu;
        uint8_t *was;
        samples(in, row, width, opaque, whole);
        for (k = 0; k < 4; k++) {
            const uint32_t sum = filter(other, row, up, line, step, ways[k]);
            if (sum >= least) continue;
            least = sum;
            other[-1] = ways[k];
            was = best, best = other, other = was;
        }
        ok = deflated(o, best - 1, line + 1, Z_NO_FLUSH);
        was = up, up = row, row = was;
    }
    ok = ok && deflated(o, NULL, 0, Z_FINISH) && chunk(o, o->buf, "IEND", 0);
    deflateEnd(&o->z);
done:
    free(mem);
    free(o);
    return ok;
}
