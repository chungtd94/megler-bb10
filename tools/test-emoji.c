/*
 * What tools/test-emoji.py runs: a font of pictures opened by app/bb10/emoji.c, its pages given only as they are asked for and counted, and what
 * that says of every glyph.
 *
 *   emoji <font> <glyphs>                 "opened <pages>" and, of each glyph, its box and advance and where the PNG that it decodes stands
 *   emoji <font> <glyphs> <seed> <times>  the font spoilt in some places, so many times, each opened and each glyph asked for: nothing but that it ends
 */
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "text.h"

static uint8_t *g_font;
static size_t g_size, g_room;
static const uint8_t *g_bytes;
static int g_pages;
static const uint8_t *g_png;
static size_t g_png_size;

/* A page that is not there yet: copied in, and counted. */
static void fault(int sig, siginfo_t *si, void *x)
{
    uint8_t *page = (uint8_t *)((uintptr_t)si->si_addr & ~(uintptr_t)4095);
    size_t at = (size_t)(page - g_font);
    (void)sig;
    (void)x;
    if (page < g_font || at >= g_room) _exit(99);
    mprotect(page, 4096, PROT_READ | PROT_WRITE);
    memcpy(page, g_bytes + at, at + 4096 <= g_size ? 4096 : g_size - at);
    mprotect(page, 4096, PROT_READ);
    g_pages++;
}

static bool decode(const void *png, size_t size, void *pixels, int w, int h, int stride)
{
    int y;
    g_png = (const uint8_t *)png;
    g_png_size = size;
    for (y = 0; y < h; y++) memset((uint8_t *)pixels + (size_t)y * (size_t)stride, 0x40 + y, (size_t)w * 4);
    return true;
}

static void all(pictures *p, int n, bool say)
{
    int i;
    for (i = 0; i < n + 3; i++) {
        float l = 0, t = 0, w = 0, h = 0, a = pictures_advance(p, (FT_UInt)i);
        bool has = pictures_box(p, (FT_UInt)i, &l, &t, &w, &h);
        uint32_t id = 0, version = 0;
        const void *px;
        g_png = NULL;
        g_png_size = 0;
        px = pictures_image(p, (FT_UInt)i, 9, 7, &id, &version);
        if (say) printf("%d %d %.4f %.4f %.4f %.4f %.3f %ld %zu %d\n", i, has, l, t, w, h, a, g_png ? (long)(g_png - g_font) : -1L, g_png_size, px != NULL);
    }
}

int main(int argc, char **argv)
{
    struct stat st;
    int fd = open(argv[1], O_RDONLY), em = 0, n, k;
    uint8_t *bytes;
    pictures *p;
    if (fd < 0 || fstat(fd, &st) != 0) return 2;
    g_size = (size_t)st.st_size;
    g_room = (g_size + 4095) & ~(size_t)4095;
    bytes = malloc(g_size);
    if (read(fd, bytes, g_size) != (ssize_t)g_size) return 2;
    g_bytes = bytes;
    pictures_decode = decode;
    n = atoi(argv[2]);
    if (argc > 4) {
        /* (In memory just as long as the font, so that a byte read past its end is told.) */
        unsigned seed = (unsigned)atoi(argv[3]);
        for (k = 0; k < atoi(argv[4]); k++) {
            const int spots = 1 + rand_r(&seed) % 6;
            int i;
            g_font = malloc(g_size);
            memcpy(g_font, bytes, g_size);
            for (i = 0; i < spots; i++) {
                /* (Where the tables' own numbers are: the first 2 KB, and what follows the pictures.) */
                size_t at = (size_t)rand_r(&seed) % g_size;
                if (rand_r(&seed) % 3) at %= 2048 < g_size ? 2048 : g_size;
                g_font[at] = (uint8_t)(rand_r(&seed) % 4 ? rand_r(&seed) : 0xFF);
            }
            p = pictures_open(g_font, g_size, &em);
            if (p) all(p, n, false);
            /* (The pictures are never let go of in the player either: its fonts last as long as it.) */
        }
        puts("over");
        return 0;
    }
    {
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_sigaction = fault;
        sa.sa_flags = SA_SIGINFO | SA_NODEFER;
        sigaction(SIGSEGV, &sa, NULL);
        sigaction(SIGBUS, &sa, NULL);
    }
    g_font = mmap(NULL, g_room, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    p = pictures_open(g_font, g_size, &em);
    printf("opened %d em %d%s\n", g_pages, em, p ? "" : " none");
    if (p) all(p, n, true);
    printf("asked %d\n", g_pages);
    return 0;
}
