/*
 * Megler on BlackBerry 10: JPEG by libjpeg-turbo with its NEON (libjpeg-turbo/, README.megler), read and written (images.c). Until 2026-12-18
 * the player read none at all -- the camera's photo came to the app as a picture of 0x0 --, and until 2026-12-28 it wrote none:
 * Bitmap.compress made a PNG of everything. The phone's own libjpeg takes twice as long to read and seven times as long to write.
 *
 * Reading: at the libjpeg scale (1/1, 1/2, 1/4, 1/8) nearest above the size asked for, a row at a time, and each row and pixel taken where the
 * size asked for falls. Which pixel that is is worked out once a picture, not once a pixel: a division of 64 bits for each cost more than all
 * of libjpeg's work.
 *
 * Nothing here is BlackBerry's but the library: tools/test-pictures.sh builds it on a PC with another libjpeg.
 */
#include "jpeg.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <jpeglib.h>

#if defined(__ARM_NEON__) || defined(__ARM_NEON)
#include <arm_neon.h>
#define NEON 1
#else
#define NEON 0
#endif

typedef struct jerr {
    struct jpeg_error_mgr mgr;
    jmp_buf jump;
} jerr;

static void j_error_exit(j_common_ptr c)
{
    jerr *e = (jerr *)c->err;
    longjmp(e->jump, 1);
}

static void j_quiet(j_common_ptr c, int level) { (void)c, (void)level; }

/* ---------------------------------------------------------------------------------------------------------- reading */

/* The bytes as libjpeg's source: jpeg_mem_src's, but that a file cut short ends in peace. */
static void j_init(j_decompress_ptr c) { (void)c; }
static boolean j_fill(j_decompress_ptr c)
{
    static const JOCTET eoi[2] = { 0xFF, JPEG_EOI };
    /* (a file cut short: an end marker, as libjpeg's own sources give, and the rest is grey) */
    c->src->next_input_byte = eoi;
    c->src->bytes_in_buffer = 2;
    return TRUE;
}
static void j_skip(j_decompress_ptr c, long n)
{
    if (n <= 0) return;
    if ((size_t)n > c->src->bytes_in_buffer) {
        j_fill(c);
        return;
    }
    c->src->next_input_byte += n;
    c->src->bytes_in_buffer -= (size_t)n;
}
static void j_term(j_decompress_ptr c) { (void)c; }

static void j_source(j_decompress_ptr c, struct jpeg_source_mgr *src, const uint8_t *d, size_t n)
{
    src->init_source = j_init;
    src->fill_input_buffer = j_fill;
    src->skip_input_data = j_skip;
    src->resync_to_restart = jpeg_resync_to_restart;
    src->term_source = j_term;
    src->next_input_byte = d;
    src->bytes_in_buffer = n;
    c->src = src;
}

bool player_jpeg_is(const uint8_t *d, size_t n) { return n > 4 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF; }

bool player_jpeg_size(const uint8_t *d, size_t n, int *w, int *h)
{
    struct jpeg_decompress_struct c;
    struct jpeg_source_mgr src;
    jerr e;
    memset(&c, 0, sizeof(c));
    c.err = jpeg_std_error(&e.mgr);
    e.mgr.error_exit = j_error_exit;
    e.mgr.emit_message = j_quiet;
    if (setjmp(e.jump)) {
        jpeg_destroy_decompress(&c);
        return false;
    }
    jpeg_create_decompress(&c);
    j_source(&c, &src, d, n);
    jpeg_read_header(&c, TRUE);
    *w = (int)c.image_width;
    *h = (int)c.image_height;
    jpeg_destroy_decompress(&c);
    return *w > 0 && *h > 0;
}

/* `n` pixels of libjpeg's row into the bitmap's: every one, or those `map` names (the byte each begins at). */
static void row_out(uint32_t *out, const JSAMPLE *in, int n, const uint32_t *map, int comps, bool cmyk, bool inverted)
{
    int x = 0;
    if (comps == 3 && !map) {
#if NEON
        for (; x + 8 <= n; x += 8) {
            const uint8x8x3_t v = vld3_u8(in + 3 * x);
            uint8x8x4_t o;
            o.val[0] = v.val[2];
            o.val[1] = v.val[1];
            o.val[2] = v.val[0];
            o.val[3] = vdup_n_u8(255);
            vst4_u8((uint8_t *)(out + x), o);
        }
#endif
        for (; x < n; x++) out[x] = 0xFF000000u | (uint32_t)in[3 * x] << 16 | (uint32_t)in[3 * x + 1] << 8 | in[3 * x + 2];
        return;
    }
    for (; x < n; x++) {
        const JSAMPLE *p = in + (map ? map[x] : (uint32_t)(x * comps));
        if (cmyk) {
            unsigned c = p[0], m = p[1], y = p[2], k = p[3];
            if (!inverted) c = 255 - c, m = 255 - m, y = 255 - y, k = 255 - k;
            out[x] = 0xFF000000u | (c * k / 255) << 16 | (m * k / 255) << 8 | y * k / 255;
        } else if (comps == 1) out[x] = 0xFF000000u | p[0] * 0x010101u;
        else out[x] = 0xFF000000u | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
    }
}

/*
 * The picture, or (`part`: left, top, right, bottom in its own pixels) a part of it, at w x h: libjpeg gives the rows from the
 * top, each into the same row's memory, so a map's or a comic's page of 100 MP costs no more of it than its width; those above
 * the part are gone over, those below never read.
 */
bool player_jpeg_decode(const uint8_t *d, size_t n, const int *part, void *pixels, int w, int h, int stride)
{
    struct jpeg_decompress_struct c;
    struct jpeg_source_mgr src;
    jerr e;
    JSAMPLE *volatile row = NULL;
    uint32_t *volatile map = NULL;
    volatile int y = 0;
    int denom, at[4];
    memset(&c, 0, sizeof(c));
    c.err = jpeg_std_error(&e.mgr);
    e.mgr.error_exit = j_error_exit;
    e.mgr.emit_message = j_quiet;
    if (setjmp(e.jump)) {
        jpeg_destroy_decompress(&c);
        free(row);
        free(map);
        /* (what was decoded before the fault stays: a picture cut short shows its top, as Android's does) */
        return y > 0;
    }
    jpeg_create_decompress(&c);
    j_source(&c, &src, d, n);
    jpeg_read_header(&c, TRUE);
    if (part) {
        if (part[0] < 0 || part[1] < 0 || part[2] > (int)c.image_width || part[3] > (int)c.image_height || part[2] <= part[0] || part[3] <= part[1]) longjmp(e.jump, 1);
        memcpy(at, part, sizeof(at));
    } else {
        at[0] = at[1] = 0, at[2] = (int)c.image_width, at[3] = (int)c.image_height;
    }
    /* The smallest of libjpeg's scales still at least the size asked: an 8 MP photo for a thumbnail costs an eighth. */
    for (denom = 8; denom > 1; denom /= 2)
        if ((at[2] - at[0] + denom - 1) / denom >= w && (at[3] - at[1] + denom - 1) / denom >= h) break;
    c.scale_num = 1;
    c.scale_denom = (unsigned)denom;
    c.out_color_space = c.jpeg_color_space == JCS_CMYK || c.jpeg_color_space == JCS_YCCK ? JCS_CMYK : JCS_RGB;
    c.dct_method = JDCT_IFAST;
    c.do_fancy_upsampling = denom > 1 ? FALSE : TRUE;
    jpeg_start_decompress(&c);
    row = (JSAMPLE *)malloc((size_t)c.output_width * (size_t)c.output_components + 32);
    if (!row) longjmp(e.jump, 1);
    {
        const long long sw = c.output_width, sh = c.output_height, iw = c.image_width, ih = c.image_height, pw = at[2] - at[0], ph = at[3] - at[1];
        const int comps = c.output_components;
        const bool cmyk = c.out_color_space == JCS_CMYK, inverted = cmyk && c.saw_Adobe_marker;
        int sy = 0, x;
        if (part || sw != w) {
            map = (uint32_t *)malloc((size_t)w * sizeof(*map));
            if (!map) longjmp(e.jump, 1);
            for (x = 0; x < w; x++) map[x] = (uint32_t)((2LL * at[0] * w + (2LL * x + 1) * pw) * sw / (2LL * w * iw)) * (uint32_t)comps;
        }
        for (y = 0; y < h; y++) {
            const int want = (int)((2LL * at[1] * h + (2LL * y + 1) * ph) * sh / (2LL * h * ih));
            while (sy <= want) {
                JSAMPROW r = row;
                jpeg_read_scanlines(&c, &r, 1);
                sy++;
            }
            row_out((uint32_t *)(void *)((uint8_t *)pixels + (size_t)y * (size_t)stride), row, w, map, comps, cmyk, inverted);
        }
    }
    jpeg_abort_decompress(&c);
    jpeg_destroy_decompress(&c);
    free(row);
    free(map);
    return true;
}

/* ---------------------------------------------------------------------------------------------------------- writing */

typedef struct jdest {
    struct jpeg_destination_mgr mgr;
    megler_gfx_write write;
    void *sink;
    JOCTET buf[32 * 1024];
} jdest;

static void d_init(j_compress_ptr c)
{
    jdest *o = (jdest *)c->dest;
    o->mgr.next_output_byte = o->buf;
    o->mgr.free_in_buffer = sizeof(o->buf);
}
static boolean d_empty(j_compress_ptr c)
{
    jdest *o = (jdest *)c->dest;
    if (!o->write(o->sink, o->buf, sizeof(o->buf))) j_error_exit((j_common_ptr)c);
    d_init(c);
    return TRUE;
}
static void d_term(j_compress_ptr c)
{
    jdest *o = (jdest *)c->dest;
    const size_t n = sizeof(o->buf) - o->mgr.free_in_buffer;
    if (n && !o->write(o->sink, o->buf, n)) j_error_exit((j_common_ptr)c);
}

static void row_in(JSAMPLE *out, const uint8_t *in, int n)
{
    int x = 0;
#if NEON
    for (; x + 8 <= n; x += 8) {
        const uint8x8x4_t v = vld4_u8(in + 4 * x);
        uint8x8x3_t o;
        o.val[0] = v.val[2];
        o.val[1] = v.val[1];
        o.val[2] = v.val[0];
        vst3_u8(out + 3 * x, o);
    }
#endif
    for (; x < n; x++) out[3 * x] = in[4 * x + 2], out[3 * x + 1] = in[4 * x + 1], out[3 * x + 2] = in[4 * x];
}

bool player_jpeg_encode(const void *pixels, int w, int h, int stride, int quality, megler_gfx_write write, void *sink)
{
    struct jpeg_compress_struct c;
    jerr e;
    jdest *volatile out = NULL;
    JSAMPLE *volatile row = NULL;
    volatile bool ok = false;
    if (!pixels || w <= 0 || h <= 0 || w > JPEG_MAX_DIMENSION || h > JPEG_MAX_DIMENSION || !write) return false;
    memset(&c, 0, sizeof(c));
    c.err = jpeg_std_error(&e.mgr);
    e.mgr.error_exit = j_error_exit;
    e.mgr.emit_message = j_quiet;
    if (!setjmp(e.jump)) {
        jpeg_create_compress(&c);
        out = (jdest *)calloc(1, sizeof(*out));
        row = (JSAMPLE *)malloc((size_t)w * 3 + 32);
        if (!out || !row) longjmp(e.jump, 1);
        out->mgr.init_destination = d_init;
        out->mgr.empty_output_buffer = d_empty;
        out->mgr.term_destination = d_term;
        out->write = write;
        out->sink = sink;
        c.dest = &out->mgr;
        c.image_width = (JDIMENSION)w;
        c.image_height = (JDIMENSION)h;
        c.input_components = 3;
        c.in_color_space = JCS_RGB;
        jpeg_set_defaults(&c);
        jpeg_set_quality(&c, quality < 0 ? 0 : quality > 100 ? 100 : quality, TRUE);
        /* Codes made for the picture, as Skia has them: some percent smaller, for the picture's coefficients kept in memory, 3 bytes a pixel. Not for a camera's photo. */
        c.optimize_coding = (long long)w * h <= 2500000 ? TRUE : FALSE;
        jpeg_start_compress(&c, TRUE);
        while (c.next_scanline < c.image_height) {
            JSAMPROW r = row;
            row_in(row, (const uint8_t *)pixels + (size_t)c.next_scanline * (size_t)stride, w);
            jpeg_write_scanlines(&c, &r, 1);
        }
        jpeg_finish_compress(&c);
        ok = true;
    }
    jpeg_destroy_compress(&c);
    free(row);
    free(out);
    return ok;
}
