/*
 * The phone's FreeType asked for the outlines of lines as the player asks it (app/bb10/raster.c, whole): paths by chance, with every cap and join, thin and wide, turned
 * and stretched, thousands of them, each after the numbers it was made of are said to a file, so that the one that spoils the heap is known.
 *
 *   strokes <seeds> [the first, 1] [figures a path at most, 4]
 */
#include "../app/bb10/raster.c"
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>

void player_log(const char *fmt, ...) { (void)fmt; }

static unsigned g_seed;
static unsigned next(void) { g_seed = g_seed * 1103515245u + 12345u; return g_seed >> 16 & 0x7fff; }
static float some(float lo, float hi) { return lo + (hi - lo) * (float)next() / 32767.0f; }
static long long g_sum;
static void add(void *user, int y, int x, int len, uint8_t coverage) { (void)user; (void)y; (void)x; g_sum += len * coverage; }

int main(int argc, char **argv)
{
    const int seeds = argc > 1 ? atoi(argv[1]) : 2000, first = argc > 2 ? atoi(argv[2]) : 1, most = argc > 3 ? atoi(argv[3]) : 4;
    int s, major, minor, patch;
    FT_Library ft;
    FT_Init_FreeType(&ft);
    FT_Library_Version(ft, &major, &minor, &patch);
    printf("FreeType %d.%d.%d\n", major, minor, patch);
    for (s = first; s < first + seeds; s++) {
        float path[2048], m[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
        megler_gfx_paint p;
        int n = 0, figures, f, clip[4] = { 0, 0, 200, 200 };
        void *before[8];
        g_seed = (unsigned)s * 2654435761u;
        memset(&p, 0, sizeof(p));
        p.style = next() % 3 ? MEGLER_GFX_STROKE : MEGLER_GFX_FILL_AND_STROKE;
        p.cap = (int)(next() % 3);
        p.join = (int)(next() % 3);
        p.miter_limit = next() % 3 ? 4 : some(0, 30);
        p.stroke_width = next() % 5 ? some(0, 12) : next() % 2 ? 0 : some(12, 300);
        if (next() % 2) m[0] = some(-3, 3), m[1] = some(-3, 3), m[3] = some(-3, 3), m[4] = some(-3, 3), m[2] = some(-50, 150), m[5] = some(-50, 150);
        figures = 1 + (int)(next() % (unsigned)most);
        for (f = 0; f < figures; f++) {
            int k = 1 + (int)(next() % 9);
            /* (One figure in three is next to nothing: less than the 64th of a pixel FreeType counts in, or some of them.) */
            const float near = next() % 3 ? 1.0f : next() % 2 ? 0.01f : 0.0001f;
            float x = some(-20, 220), y = some(-20, 220);
            path[n++] = MEGLER_GFX_PATH_MOVE, path[n++] = x, path[n++] = y;
            while (k--) {
                const int v = (int)(next() % 4);
#define TO() (path[n++] = x = next() % 6 ? x + some(-90, 90) * near : x, path[n++] = y = next() % 6 ? y + some(-90, 90) * near : y)
                if (v < 2) { path[n++] = MEGLER_GFX_PATH_LINE; TO(); }
                else if (v == 2) { path[n++] = MEGLER_GFX_PATH_QUAD; TO(); TO(); }
                else { path[n++] = MEGLER_GFX_PATH_CUBIC; TO(); TO(); TO(); }
            }
            if (next() % 2) path[n++] = MEGLER_GFX_PATH_CLOSE;
        }
        {
            FILE *w = fopen("strokes.last", "w");
            if (w) fprintf(w, "%d\n", s), fclose(w);
        }
        /* (The heap's own blocks beside FreeType's, so that what is written past the end of one is found soon.) */
        for (f = 0; f < 8; f++) before[f] = malloc(16u << f);
        player_raster(path, n, 0, &p, m, clip, add, NULL);
        for (f = 0; f < 8; f++) free(before[f]);
    }
    printf("%d paths, %lld covered: nothing spoilt\n", seeds, g_sum);
    return 0;
}
