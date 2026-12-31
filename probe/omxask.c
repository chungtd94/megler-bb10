/*
 * The phone's H.264 decoder asked for and let go of by app/bb10/omx.c as an app's videos do it, on the phone itself and without a window: how long it takes to come, to its first picture and to be closed;
 * a flush in the middle; one given up as if it had failed, and the next video right after; one asked for beside a video that goes on; two at once.
 *
 *   omxask <film.h264> <width> <height> [<rounds, 10>]
 *
 * The film: ffmpeg -f lavfi -i testsrc2=size=640x360:rate=30 -frames:v 180 -c:v libx264 -preset veryfast -g 60 -bf 0 -bsf:v h264_metadata=aud=insert film.h264
 * (tools/test-omx.c tries the same with a stand-in for the core, on a PC.)
 */
#include "../app/bb10/omx.c"

#include <stdarg.h>

struct player g_player;

static double ms(void)
{
    static double first;
    struct timespec t;
    double now;
    clock_gettime(CLOCK_MONOTONIC, &t);
    now = (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
    if (!first) first = now;
    return now - first;
}
void player_log(const char *fmt, ...)
{
    char line[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    printf("%9.0f   %s\n", ms(), line);
    fflush(stdout);
}
void player_once(player_once_t *o, void (*fn)(void))
{
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&lock);
    if (!o->done) { fn(); o->done = 1; }
    pthread_mutex_unlock(&lock);
}
uint8_t *player_frame_mem(size_t n) { return (uint8_t *)malloc(n); }
void player_frame_free(unsigned char *p) { free(p); }
player_vframe *player_video_new(player_vpool **p, int w, int h) { (void)p; (void)w; (void)h; return NULL; }
void player_video_pool_done(player_vpool **p) { (void)p; }
void player_video_release(player_vframe *f) { (void)f; }
bool player_video_is_709(int m, int w, int h) { (void)m; (void)w; (void)h; return false; }
void player_video_rows_709(const uint8_t *a, const uint8_t *b, const uint8_t *c, uint8_t *d, uint8_t *e, uint8_t *f, int w) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)w; }
bool player_omxenc_any(void) { return false; }
void player_omxenc_give_back(void) { }

/* ------------------------------------------------------------------------------------------------------------------- the film */

typedef struct unit { const uint8_t *p; size_t n; bool key; } unit;
static unit g_u[4000];
static int g_nu;
static uint8_t g_config[512];
static megler_codec_format g_fmt;

static bool start_at(const uint8_t *p, size_t i, size_t n) { return i + 4 < n && !p[i] && !p[i + 1] && ((p[i + 2] == 1) || (!p[i + 2] && p[i + 3] == 1)); }
static bool film(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n;
    uint8_t *d;
    size_t i, from = 0, config = 0;
    bool key = false, any = false;
    if (!f) { perror(path); return false; }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    d = (uint8_t *)malloc((size_t)n);
    if (fread(d, 1, (size_t)n, f) != (size_t)n) return false;
    fclose(f);
    for (i = 0; i < (size_t)n; i++) {
        size_t head, end;
        int type;
        if (!start_at(d, i, (size_t)n)) continue;
        head = d[i + 2] == 1 ? 3 : 4;
        type = d[i + head] & 31;
        if (type == 9 && any && g_nu < 4000) {
            g_u[g_nu++] = (unit){ d + from, i - from, key };
            from = i;
            key = false;
        }
        any = true;
        if (type == 5) key = true;
        if ((type == 7 || type == 8) && !g_nu) {
            for (end = i + head; end < (size_t)n && !start_at(d, end, (size_t)n); end++) { }
            if (config + (end - i) < sizeof(g_config)) { memcpy(g_config + config, d + i, end - i); config += end - i; }
        }
        i += head;
    }
    if (g_nu < 4000) g_u[g_nu++] = (unit){ d + from, (size_t)n - from, key };
    g_fmt.config = g_config;
    g_fmt.config_size = config;
    printf("%d access units, %u bytes of configuration, keys at", g_nu, (unsigned)config);
    for (i = 0; i < (size_t)g_nu; i++) if (g_u[i].key) printf(" %u", (unsigned)i);
    printf("\n");
    return g_nu > 100 && config > 0;
}

/* -------------------------------------------------------------------------------------------------------------- as an app does */

static int g_failures;

static void *had(void **ask)
{
    void *d = NULL;
    const double t = ms();
    *ask = player_omx_ask(&g_fmt, true);
    if (*ask && player_omx_answered(*ask, true, &d)) *ask = NULL;
    printf("%9.0f a decoder %s, %.0f ms\n", ms(), d ? "there" : *ask ? "still to come" : "not to be had", ms() - t);
    return d;
}

static int pictures(void *d)
{
    megler_codec_picture pic;
    void *p;
    int n = 0;
    while ((p = player_omx_pull(d, &pic)) != NULL) { player_omx_release(p); n++; }
    return n;
}

/* The units from..to given to it; how many pictures came. */
static int fed(void *d, int from, int to, int64_t later)
{
    const double t = ms();
    double first = 0;
    int i, n = 0, k;
    for (i = from; i < to && i < g_nu; i++) {
        if (!player_omx_push(d, g_u[i].p, g_u[i].n, (int64_t)i * 33333 + later, false)) { printf("%9.0f unit %d not taken%s\n", ms(), i, player_omx_failed(d) ? ": it has failed" : ""); g_failures++; return n; }
        k = pictures(d);
        if (k && !n) first = ms() - t;
        n += k;
    }
    for (k = 0; k < 100 && n < to - from - 8; k++) { usleep(5000); n += pictures(d); }
    printf("%9.0f %d units, %d pictures so far, the first after %.0f ms, all in %.0f ms%s\n", ms(), to - from, n, first, ms() - t, player_omx_failed(d) ? ": FAILED" : "");
    if (player_omx_failed(d)) g_failures++;
    return n;
}

static void closed(void *d)
{
    const double t = ms();
    player_omx_close(d);
    printf("%9.0f closed in %.0f ms\n", ms(), ms() - t);
}

int main(int argc, char **argv)
{
    void *ask, *d, *e;
    const int rounds = argc > 4 ? atoi(argv[4]) : 10;
    double t;
    int k, second = 0;
    ms();
    strcpy(g_player.data_dir, "/nowhere");
    if (argc < 4 || !film(argv[1])) return 1;
    g_fmt.width = atoi(argv[2]);
    g_fmt.height = atoi(argv[3]);
    for (k = 1; k < g_nu && !second; k++) if (g_u[k].key) second = k;
    for (k = 0; k < rounds; k++) {
        printf("-- video %d\n", k + 1);
        d = had(&ask);
        if (ask) { usleep(2000000); if (player_omx_answered(ask, false, &d)) printf("%9.0f there later: %s\n", ms(), d ? "yes" : "no"); else player_omx_unask(ask); }
        if (!d) continue;
        fed(d, 0, 30 + k * 5, 0);
        if (k % 2) {
            t = ms();
            player_omx_flush(d);
            printf("%9.0f flushed in %.0f ms%s\n", ms(), ms() - t, player_omx_failed(d) ? ": FAILED" : "");
            fed(d, second, second + 30, 10000000);
        }
        if (k % 5 == 4) {
            t = ms();
            player_omx_abandon(d);
            printf("%9.0f given up in %.0f ms\n", ms(), ms() - t);
            g_bad = 0;
            g_bad_until = g_refused_until = 0;
        } else closed(d);
    }
    printf("-- one beside a video that goes on\n");
    d = had(&ask);
    if (d) {
        e = NULL;
        ask = player_omx_ask(&g_fmt, false);
        t = ms();
        fed(d, 0, 60, 0);
        for (k = 0; ask && k < 600; k++) {
            if (player_omx_answered(ask, false, &e)) { ask = NULL; break; }
            usleep(5000);
        }
        printf("%9.0f the second %s, %.0f ms after it was asked for\n", ms(), e ? "there" : "not there", ms() - t);
        if (ask) player_omx_unask(ask);
        if (e) { fed(e, 0, 60, 0); fed(d, 60, 90, 0); closed(e); }
        closed(d);
    }
    for (k = 0; k < 600 && g_asking > 0; k++) usleep(5000);
    printf("-- the end with one open\n");
    d = had(&ask);
    if (d) fed(d, 0, 20, 0);
    player_omx_end();
    printf("%9.0f over: %d failures, %d threads ask still, the service %s\n", ms(), g_failures, g_asking, service_stands() ? "STANDS" : "well");
    return g_failures != 0;
}
