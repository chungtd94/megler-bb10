/*
 * Megler on BlackBerry 10: the pictures an app decodes and writes (megler_gfx_host.image_size, image_decode, image_encode:
 * BitmapFactory, ImageDecoder, a WebView's and Glide's pictures go there, and Bitmap.compress; WebP is the core's own), by
 * libraries where the W10M shell has Windows' WIC: JPEG by libjpeg-turbo (jpeg.c), PNG here (png.c), GIF's first picture by
 * the phone's giflib, BMP here; ICO stays the stand-in's (core/tests/mg_gfx_standin.c).
 *
 * Pixels go out as the core takes them: 32-bit 0xAARRGGBB, premultiplied, `stride` bytes a row, at the size asked (the
 * picture's own divided by the app's inSampleSize). Android's BitmapFactory turns nothing by EXIF either.
 */
#include "player.h"
#include "jpeg.h"
#include "png.h"

#include <gif_lib.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static megler_gfx_host g_prev;          /* the stand-in's, for what is none of these */

static void put_px(void *pixels, int stride, int x, int y, unsigned a, unsigned r, unsigned g, unsigned b)
{
    uint8_t *o = (uint8_t *)pixels + (size_t)y * (size_t)stride + 4 * (size_t)x;
    if (a < 255) r = r * a / 255, g = g * a / 255, b = b * a / 255;
    /* (little-endian 0xAARRGGBB: B, G, R, A in memory) */
    o[0] = (uint8_t)b, o[1] = (uint8_t)g, o[2] = (uint8_t)r, o[3] = (uint8_t)a;
}

/* -------------------------------------------------------------------------------------------------------------- GIF */

static bool is_gif(const uint8_t *d, size_t n) { return n > 10 && !memcmp(d, "GIF8", 4); }

typedef struct gif_in {
    const uint8_t *d;
    size_t n, at;
} gif_in;

static int gif_read(GifFileType *g, GifByteType *buf, int len)
{
    gif_in *in = (gif_in *)g->UserData;
    size_t k = in->n - in->at < (size_t)len ? in->n - in->at : (size_t)len;
    memcpy(buf, in->d + in->at, k);
    in->at += k;
    return (int)k;
}

static bool gif_size(const uint8_t *d, size_t n, int *w, int *h)
{
    *w = d[6] | d[7] << 8;
    *h = d[8] | d[9] << 8;
    return *w > 0 && *h > 0;
}

/* The first picture over the screen's background, its transparent colour clear, as BitmapFactory gives a GIF. */
static bool gif_decode(const uint8_t *d, size_t n, void *pixels, int w, int h, int stride)
{
    gif_in in = { d, n, 0 };
    GifFileType *g = DGifOpen(&in, gif_read);
    SavedImage *im;
    ColorMapObject *cm;
    int transparent = -1, x, y, i, sw, sh;
    uint8_t *canvas;
    if (!g) return false;
    if (DGifSlurp(g) != GIF_OK || g->ImageCount < 1) {
        DGifCloseFile(g);
        return false;
    }
    im = &g->SavedImages[0];
    cm = im->ImageDesc.ColorMap ? im->ImageDesc.ColorMap : g->SColorMap;
    for (i = 0; i < im->ExtensionBlockCount; i++)
        if (im->ExtensionBlocks[i].Function == 0xF9 && im->ExtensionBlocks[i].ByteCount >= 4 && (im->ExtensionBlocks[i].Bytes[0] & 1))
            transparent = (unsigned char)im->ExtensionBlocks[i].Bytes[3];
    sw = g->SWidth, sh = g->SHeight;
    canvas = (uint8_t *)calloc((size_t)sw * (size_t)sh, 4);
    if (!canvas || !cm) {
        free(canvas);
        DGifCloseFile(g);
        return false;
    }
    {
        int iw = im->ImageDesc.Width, ih = im->ImageDesc.Height, left = im->ImageDesc.Left, top = im->ImageDesc.Top;
        static const int start[4] = { 0, 4, 2, 1 }, step[4] = { 8, 8, 4, 2 };
        int pass, r = 0;
        for (pass = 0; pass < (im->ImageDesc.Interlace ? 4 : 1); pass++)
            for (y = im->ImageDesc.Interlace ? start[pass] : 0; y < ih; y += im->ImageDesc.Interlace ? step[pass] : 1, r++) {
                for (x = 0; x < iw; x++) {
                    int c = im->RasterBits[(size_t)r * iw + x], cx = left + x, cy = top + y;
                    uint8_t *o;
                    if (c == transparent || c >= cm->ColorCount || cx < 0 || cy < 0 || cx >= sw || cy >= sh) continue;
                    o = canvas + ((size_t)cy * sw + cx) * 4;
                    o[0] = cm->Colors[c].Red, o[1] = cm->Colors[c].Green, o[2] = cm->Colors[c].Blue, o[3] = 255;
                }
            }
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            const uint8_t *p = canvas + ((size_t)(((long long)(2 * y + 1) * sh) / (2LL * h)) * sw + (size_t)(((long long)(2 * x + 1) * sw) / (2LL * w))) * 4;
            put_px(pixels, stride, x, y, p[3], p[0], p[1], p[2]);
        }
    free(canvas);
    DGifCloseFile(g);
    return true;
}

/* -------------------------------------------------------------------------------------------------------------- BMP */

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static bool is_bmp(const uint8_t *d, size_t n) { return n > 54 && d[0] == 'B' && d[1] == 'M' && rd32(d + 14) >= 40; }

static bool bmp_size(const uint8_t *d, size_t n, int *w, int *h)
{
    (void)n;
    *w = (int)rd32(d + 18);
    *h = (int)rd32(d + 22);
    if (*h < 0) *h = -*h;
    return *w > 0 && *h > 0;
}

/* Uncompressed 24- and 32-bit pictures, and 8-bit ones with their palette (what apps carry; RLE is left to fail). */
static bool bmp_decode(const uint8_t *d, size_t n, void *pixels, int w, int h, int stride)
{
    uint32_t off = rd32(d + 10), head = rd32(d + 14), comp = rd32(d + 30);
    int sw = (int)rd32(d + 18), sh = (int)rd32(d + 22), bits = d[28] | d[29] << 8, x, y;
    bool top_down = sh < 0;
    size_t row;
    if (top_down) sh = -sh;
    if ((comp != 0 && comp != 3) || (bits != 24 && bits != 32 && bits != 8) || sw <= 0 || sh <= 0) return false;
    row = (((size_t)sw * (size_t)bits + 31) / 32) * 4;
    if (off + row * (size_t)sh > n) return false;
    for (y = 0; y < h; y++) {
        int sy = (int)(((long long)(2 * y + 1) * sh) / (2LL * h));
        const uint8_t *r = d + off + row * (size_t)(top_down ? sy : sh - 1 - sy);
        for (x = 0; x < w; x++) {
            int sx = (int)(((long long)(2 * x + 1) * sw) / (2LL * w));
            if (bits == 8) {
                const uint8_t *pal = d + 14 + head + 4 * (size_t)r[sx];
                if ((size_t)(pal - d) + 4 > n) return false;
                put_px(pixels, stride, x, y, 255, pal[2], pal[1], pal[0]);
            } else {
                const uint8_t *p = r + (size_t)sx * (bits / 8);
                put_px(pixels, stride, x, y, bits == 32 && comp == 3 ? p[3] : 255, p[2], p[1], p[0]);
            }
        }
    }
    return true;
}

/* ------------------------------------------------------------------------------------------------------------ host */

static MEGLER_CB bool i_size(void *user, const void *data, size_t size, int *width, int *height)
{
    const uint8_t *d = (const uint8_t *)data;
    if (player_jpeg_is(d, size)) return player_jpeg_size(d, size, width, height);
    if (player_png_is(d, size)) return player_png_size(d, size, width, height);
    if (is_gif(d, size)) return gif_size(d, size, width, height);
    if (is_bmp(d, size)) return bmp_size(d, size, width, height);
    return g_prev.image_size && g_prev.image_size(user, data, size, width, height);
}

static MEGLER_CB bool i_decode(void *user, const void *data, size_t size, void *pixels, int width, int height, int stride)
{
    const uint8_t *d = (const uint8_t *)data;
    if (!pixels || width <= 0 || height <= 0) return false;
    if (player_jpeg_is(d, size)) return player_jpeg_decode(d, size, NULL, pixels, width, height, stride);
    if (player_png_is(d, size)) return player_png_decode(d, size, pixels, width, height, stride);
    if (is_gif(d, size)) return gif_decode(d, size, pixels, width, height, stride);
    if (is_bmp(d, size)) return bmp_decode(d, size, pixels, width, height, stride);
    return g_prev.image_decode && g_prev.image_decode(user, data, size, pixels, width, height, stride);
}

/* A part of a picture (android.graphics.BitmapRegionDecoder): a JPEG's; of the rest the core decodes the whole and cuts it out. */
static MEGLER_CB bool i_decode_part(void *user, const void *data, size_t size, const int *part, void *pixels, int width, int height, int stride)
{
    (void)user;
    return pixels && part && width > 0 && height > 0 && player_jpeg_is((const uint8_t *)data, size) &&
           player_jpeg_decode((const uint8_t *)data, size, part, pixels, width, height, stride);
}

/*
 * Bitmap.compress. The stand-in's made a PNG of whatever was asked for: a photograph an app sent on as a JPEG was a PNG by
 * that name, ten times its size, and the quality asked for meant nothing.
 */
static MEGLER_CB bool i_encode(void *user, const void *pixels, int width, int height, int stride, int format, int quality, megler_gfx_write write, void *sink)
{
    (void)user;
    if (format == MEGLER_GFX_JPEG) return player_jpeg_encode(pixels, width, height, stride, quality, write, sink);
    return player_png_encode(pixels, width, height, stride, write, sink);
}

void player_images_host(megler_gfx_host *h)
{
    g_prev = *h;
    h->image_size = i_size;
    h->image_decode = i_decode;
    h->image_decode_part = i_decode_part;
    h->image_encode = i_encode;
}
