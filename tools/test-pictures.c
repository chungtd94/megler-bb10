/*
 * tools/test-pictures.py's program: app/bb10/png.c and jpeg.c on a PC.
 *   check <list>                   a line each: file, width, height, the pixels it should have (raw 32-bit BGRA) or "-", and of how many rows: the rest are to be clear
 *   read <list>                    a line each: file, width, height, where to put its pixels
 *   write <list>                   a line each: raw pixels, width, height, png or a JPEG's quality, the file to write
 *   webp <times> <file>...         each WebP file by libwebp's C and by its NEON (core/src/webp), at its own size and at a half: the same to the last bit; how long the two take
 *   fuzz <file> <times> <seed>     the file with some of its bytes changed or its end gone, read at three sizes
 *   time <file> <times>            how long one reading of it takes, and its writing again as PNG and as a JPEG of quality 85
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "jpeg.h"
#include "png.h"
#if MG_HAVE_WEBP
#include "webp/mg_webp.h"
/* (The core's: all it wants of it.) */
void *mg_alloc(size_t size) { return calloc(1, size ? size : 1); }
#endif

static uint8_t *load(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    uint8_t *d;
    long len;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    d = (uint8_t *)malloc((size_t)len + 1);
    *n = fread(d, 1, (size_t)len, f);
    fclose(f);
    /* (Exactly as large as the file, so that a look past its end is seen.) */
    return (uint8_t *)realloc(d, *n ? *n : 1);
}

static bool size_of(const uint8_t *d, size_t n, int *w, int *h) { return player_jpeg_is(d, n) ? player_jpeg_size(d, n, w, h) : player_png_size(d, n, w, h); }
static bool decode(const uint8_t *d, size_t n, void *px, int w, int h, int stride)
{
    return player_jpeg_is(d, n) ? player_jpeg_decode(d, n, NULL, px, w, h, stride) : player_png_decode(d, n, px, w, h, stride);
}
static MEGLER_CB bool to_file(void *sink, const void *data, size_t size) { return fwrite(data, 1, size, (FILE *)sink) == size; }
static MEGLER_CB bool to_none(void *sink, const void *data, size_t size) { (void)data; *(size_t *)sink += size; return true; }

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000 + (double)t.tv_nsec / 1e6;
}

int main(int argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[1], "check")) {
        FILE *list = fopen(argv[2], "r");
        char file[512], want[512];
        int w, h, there, n = 0, bad = 0;
        while (list && fscanf(list, "%511s %d %d %511s %d", file, &w, &h, want, &there) == 5) {
            size_t size = 0, k = 0;
            uint8_t *d = load(file, &size), *right = strcmp(want, "-") ? load(want, &k) : NULL;
            const int stride = w * 4 + 12;
            uint8_t *px = (uint8_t *)malloc((size_t)stride * (size_t)h);
            bool ok, good = true;
            int y;
            memset(px, 0xCD, (size_t)stride * (size_t)h);
            ok = decode(d, size, px, w, h, stride);
            n++;
            if (!right || !there) good = !ok;
            else {
                good = ok;
                for (y = 0; good && y < h; y++) {
                    const uint8_t *row = px + (size_t)y * (size_t)stride, *from = right + (size_t)y * (size_t)w * 4;
                    int x;
                    if (y >= there) for (x = 0; x < w * 4; x++) good = good && !row[x];
                    else good = !memcmp(row, from, (size_t)w * 4);
                    for (x = w * 4; x < stride; x++) good = good && row[x] == 0xCD;
                    if (!good) printf("  %s at %dx%d: row %d is not what it should be\n", file, w, h, y);
                }
            }
            if (!good) printf("  WRONG %s at %dx%d (%s)\n", file, w, h, ok ? "read" : "not read"), bad++;
            free(d), free(right), free(px);
        }
        printf("%d readings, %d wrong\n", n, bad);
        return bad || !n;
    }
    if (argc >= 3 && !strcmp(argv[1], "read")) {
        FILE *list = fopen(argv[2], "r");
        char file[512], out[512];
        int w, h, n = 0, bad = 0;
        while (list && fscanf(list, "%511s %d %d %511s", file, &w, &h, out) == 4) {
            size_t size = 0;
            uint8_t *d = load(file, &size), *px = (uint8_t *)calloc((size_t)w * (size_t)h, 4);
            FILE *f = fopen(out, "wb");
            if (!d || !f || !decode(d, size, px, w, h, w * 4)) printf("  NOT READ %s\n", file), bad++;
            else fwrite(px, 4, (size_t)w * (size_t)h, f);
            if (f) fclose(f);
            n++;
            free(d), free(px);
        }
        printf("%d read, %d not\n", n, bad);
        return bad || !n;
    }
    if (argc >= 3 && !strcmp(argv[1], "write")) {
        FILE *list = fopen(argv[2], "r");
        char file[512], what[16], out[512];
        int w, h, n = 0, bad = 0;
        while (list && fscanf(list, "%511s %d %d %15s %511s", file, &w, &h, what, out) == 5) {
            size_t size = 0;
            uint8_t *d = load(file, &size);
            FILE *f = fopen(out, "wb");
            const bool ok = d && f && (!strcmp(what, "png") ? player_png_encode(d, w, h, w * 4, to_file, f) : player_jpeg_encode(d, w, h, w * 4, atoi(what), to_file, f));
            if (f) fclose(f);
            if (!ok) printf("  NOT WRITTEN %s\n", out), bad++;
            n++;
            free(d);
        }
        printf("%d written, %d not\n", n, bad);
        return bad || !n;
    }
#if MG_HAVE_WEBP
    if (argc >= 4 && !strcmp(argv[1], "webp")) {
        const int times = atoi(argv[2]);
        double took[2] = { 0, 0 };
        int i, n = 0, bad = 0;
        if (!mg_webp_plain(false)) return !printf("libwebp's C alone in this build\n");
        for (i = 3; i < argc; i++) {
            size_t size = 0;
            uint8_t *d = load(argv[i], &size);
            int w = 0, h = 0, half;
            if (!d || !mg_webp_size(d, size, &w, &h)) {
                printf("  NOT READ %s\n", argv[i]), bad++;
                continue;
            }
            for (half = 0; half < 2; half++) {
                const int tw = half ? (w + 1) / 2 : w, th = half ? (h + 1) / 2 : h;
                uint8_t *px[2];
                int way, k;
                for (way = 0; way < 2; way++) {
                    double t;
                    px[way] = (uint8_t *)calloc((size_t)tw * (size_t)th, 4);
                    mg_webp_plain(way == 0);
                    t = now();
                    for (k = 0; k < times; k++) if (!mg_webp_decode(d, size, px[way], tw, th, tw * 4)) bad++;
                    took[way] += now() - t;
                }
                n++;
                if (memcmp(px[0], px[1], (size_t)tw * (size_t)th * 4)) printf("  NOT THE SAME %s at %dx%d\n", argv[i], tw, th), bad++;
                free(px[0]), free(px[1]);
            }
            free(d);
        }
        printf("%d WebP readings, %d wrong; %.0f ms by C, %.0f by NEON\n", n, bad, took[0], took[1]);
        return bad || !n;
    }
#endif
    if (argc >= 5 && !strcmp(argv[1], "fuzz")) {
        size_t size = 0;
        uint8_t *d = load(argv[2], &size);
        const int times = atoi(argv[3]);
        int k, read = 0;
        srand((unsigned)atoi(argv[4]));
        for (k = 0; k < times; k++) {
            const size_t n = rand() % 4 ? size : 1 + (size_t)rand() % size;
            uint8_t *c = (uint8_t *)malloc(n);
            int hits = rand() % 6, w = 0, h = 0, z;
            memcpy(c, d, n);
            while (hits--) c[rand() % 3 ? (size_t)rand() % n : (size_t)rand() % (n < 64 ? n : 64)] = (uint8_t)rand();
            if (size_of(c, n, &w, &h) && (long long)w * h <= 4000000)
                for (z = 0; z < 3; z++) {
                    const int tw = z == 0 ? w : z == 1 ? w / 2 + 1 : 1 + rand() % 40, th = z == 0 ? h : z == 1 ? h / 2 + 1 : 1 + rand() % 40;
                    uint8_t *px = (uint8_t *)malloc((size_t)tw * (size_t)th * 4);
                    if (px) read += decode(c, n, px, tw, th, tw * 4);
                    free(px);
                }
            free(c);
        }
        printf("%s: %d spoilt, %d readings gave a picture\n", argv[2], times, read);
        free(d);
        return 0;
    }
    if (argc >= 4 && !strcmp(argv[1], "time")) {
        size_t size = 0, png = 0, jpeg = 0;
        uint8_t *d = load(argv[2], &size), *px;
        const int times = atoi(argv[3]);
        int w = 0, h = 0, k;
        double t0, t1, t2, t3;
        if (!d || !size_of(d, size, &w, &h) || !(px = (uint8_t *)malloc((size_t)w * (size_t)h * 4))) return 1;
        t0 = now();
        for (k = 0; k < times; k++) decode(d, size, px, w, h, w * 4);
        t1 = now();
        for (k = 0; k < times; k++) png = 0, player_png_encode(px, w, h, w * 4, to_none, &png);
        t2 = now();
        for (k = 0; k < times; k++) jpeg = 0, player_jpeg_encode(px, w, h, w * 4, 85, to_none, &jpeg);
        t3 = now();
        printf("%s, %dx%d: read in %.2f ms; written as PNG in %.2f ms (%zu bytes), as JPEG 85 in %.2f ms (%zu)\n", argv[2], w, h, (t1 - t0) / times, (t2 - t1) / times, png,
               (t3 - t2) / times, jpeg);
        free(px), free(d);
        return 0;
    }
    return 2;
}
