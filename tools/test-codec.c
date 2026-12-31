/*
 * FFmpeg going on where the phone's own H.264 decoder stops (app/bb10/codec.c), tried on a PC: a stand-in for that decoder fails, stops or is refused at every place of a film, and the app is to be shown
 * each of the film's pictures once, in their order, as FFmpeg alone makes them. And VP9 and VP8 (films in .ivf), which FFmpeg does alone: each picture once, in order, as the decoder says it by itself, in
 * plain memory and in a stand-in for the display's; from a key frame on after a flush; and films of different sizes one after another through one decoder.
 *
 *     tools/test-codec.sh          (in WSL or on Linux: it makes the films with ffmpeg and builds this with FFmpeg 4.3's libraries)
 */
#define MG_HAVE_FFMPEG 1
#include "../app/bb10/codec.c"

#include "libavcodec/bsf.h"
#include <stdarg.h>

static int g_checks, g_failed, g_quiet = 1;
#define CHECK(x, ...) do { g_checks++; if (!(x)) { g_failed++; printf("FAIL line %d: %s: ", __LINE__, #x); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ----------------------------------------------------------------------------------------------- what codec.c asks of the player */

static int g_went_on;                        /* how often FFmpeg took over from one of the phone's */
void player_log(const char *fmt, ...)
{
    va_list ap;
    if (strstr(fmt, "FFmpeg goes on where")) g_went_on++;
    if (g_quiet) return;
    va_start(ap, fmt);
    printf("    ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}
/* The display's pictures: none, or (g_display) memory whose rows are longer than the picture's, what lies between them watched. */
#define PAST 0x5a
static bool g_display;
static int g_held;
static size_t frame_bytes(const player_vframe *f) { return (size_t)f->stride * (size_t)(f->h * 3 / 2); }
player_vframe *player_video_new(player_vpool **pool, int w, int h)
{
    player_vframe *f;
    (void)pool;
    if (!g_display) return NULL;
    CHECK(!((w | h) & 1), "a picture of %dx%d for the display", w, h);
    f = (player_vframe *)calloc(1, sizeof(*f));
    f->w = w;
    f->h = h;
    f->stride = ((w + 63) & ~63) + 64;
    f->luma = (uint8_t *)malloc(frame_bytes(f));
    f->chroma = f->luma + (size_t)f->stride * (size_t)h;
    memset(f->luma, PAST, frame_bytes(f));
    g_held++;
    return f;
}
void player_video_pool_done(player_vpool **pool) { (void)pool; }
void player_video_release(player_vframe *f)
{
    int x, y, past = 0;
    for (y = 0; y < f->h * 3 / 2; y++) for (x = f->w; x < f->stride; x++) past += f->luma[(size_t)y * f->stride + x] != PAST;
    CHECK(!past, "%d bytes written past the rows of a picture of %dx%d", past, f->w, f->h);
    free(f->luma);
    free(f);
    g_held--;
}
void player_video_read(player_vframe *f, megler_codec_picture *out)
{
    out->format = MEGLER_CODEC_NV12;
    out->width = f->w;
    out->height = f->h;
    out->data = f->luma;
    out->chroma = f->chroma;
    out->stride = out->chroma_stride = f->stride;
}
bool player_own_flag(const char *name) { (void)name; return false; }
/* (--tool decode's, not tried here.) */
mg_vpx *mg_vpx_open(bool vp9, int32_t threads) { (void)vp9; (void)threads; return NULL; }
void mg_vpx_close(mg_vpx *v) { (void)v; }
bool mg_vpx_decode(mg_vpx *v, const uint8_t *d, size_t n, mg_vpx_picture *p, bool *shown) { (void)v; (void)d; (void)n; (void)p; (void)shown; return false; }
void mg_vpx_nv12(const mg_vpx_picture *p, uint8_t *y, int32_t ys, uint8_t *uv, int32_t uvs) { (void)p; (void)y; (void)ys; (void)uv; (void)uvs; }
int player_video_show(player_vframe *f, int id) { (void)f; (void)id; return 0; }
bool player_video_is_709(int matrix, int w, int h) { (void)matrix; (void)w; (void)h; return false; }
void player_video_rows_709(const uint8_t *a, const uint8_t *b, const uint8_t *c, uint8_t *d, uint8_t *e, uint8_t *f, int w) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)w; }
bool player_omxenc_limits(megler_codec_limits *l) { (void)l; return false; }
void *player_omxenc_open(const megler_codec_want *w) { (void)w; return NULL; }
bool player_omxenc_put(void *e, const megler_codec_picture *p, bool key) { (void)e; (void)p; (void)key; return false; }
void player_omxenc_end(void *e) { (void)e; }
bool player_omxenc_pull(void *e, megler_codec_unit *u) { (void)e; (void)u; return false; }
void player_omxenc_close(void *e) { (void)e; }
void player_omxenc_bits(void *e, int bits) { (void)e; (void)bits; }

/* --------------------------------------------------------------------------------------------------------- the phone's decoder */

/* How the next ones do: after so many access units it fails, by itself or as it takes the next (stops); -1: it does not. */
enum { NOT_ASKED = -2, WELL = -1 };
static int g_plan[8], g_plans, g_opened, g_abandoned, g_open_now;
static bool g_there = true, g_well, g_stops, g_no_end;
/* How often one that was asked for is said to be still to come (STANDS: always); those asked for and neither had nor let go of. */
enum { STANDS = 1 << 30 };
static int g_late, g_asked_now, g_left;
static bool g_dead;                          /* they have failed by the time they come */

typedef struct phone {
    decoder d;                               /* FFmpeg's, for its pictures */
    int fed, fails_at;
    bool failed;
} phone;

bool player_omx_available(void) { return g_there; }
bool player_omx_well(void) { return g_well; }

static void *phone_open(const megler_codec_format *fmt)
{
    const int plan = g_opened < g_plans ? g_plan[g_opened] : WELL;
    phone *p;
    g_opened++;
    if (plan == NOT_ASKED) return NULL;
    p = (phone *)calloc(1, sizeof(*p));
    p->d.kind = MEGLER_CODEC_H264;
    p->d.seen = NEVER;
    p->fails_at = plan;
    if (!ffmpeg_open(&p->d, fmt)) { free(p); return NULL; }
    g_open_now++;
    return p;
}

typedef struct ask { phone *p; int late; } ask;
void *player_omx_ask(const megler_codec_format *fmt, bool first)
{
    ask *a = (ask *)calloc(1, sizeof(*a));
    (void)first;
    a->p = (phone *)phone_open(fmt);
    if (a->p) a->p->failed = g_dead;
    a->late = g_late;
    g_asked_now++;
    return a;
}
bool player_omx_answered(void *what, bool wait, void **dec)
{
    ask *a = (ask *)what;
    (void)wait;
    if (a->late > 0) {
        if (a->late != STANDS) a->late--;
        return false;
    }
    *dec = a->p;
    free(a);
    g_asked_now--;
    return true;
}
void player_omx_close(void *dec);
void player_omx_unask(void *what)
{
    ask *a = (ask *)what;
    if (a->p) player_omx_close(a->p);
    free(a);
    g_asked_now--;
    g_left++;
}

bool player_omx_failed(void *dec) { return ((phone *)dec)->failed; }

bool player_omx_push(void *dec, const uint8_t *data, size_t size, int64_t time_us, bool config)
{
    phone *p = (phone *)dec;
    (void)config;
    if (p->failed) return false;
    if (p->fails_at >= 0 && p->fed >= p->fails_at) {
        p->failed = !g_stops;
        return false;
    }
    p->fed++;
    if (!ffmpeg_push(&p->d, data, size, time_us, false)) return false;
    if (p->fails_at >= 0 && p->fed == p->fails_at && !g_stops) p->failed = true;      /* (by itself, before anything more comes) */
    return true;
}

bool player_omx_drain(void *dec)
{
    phone *p = (phone *)dec;
    if (p->failed || g_no_end) return false;
    avcodec_send_packet(p->d.ctx, NULL);
    take_out(&p->d);
    return true;
}

void *player_omx_pull(void *dec, megler_codec_picture *out)
{
    phone *p = (phone *)dec;
    picture *pic = p->d.head;
    if (!pic) return NULL;
    p->d.head = pic->next;
    if (!p->d.head) p->d.tail = NULL;
    *out = pic->pic;
    return pic;
}

void player_omx_flush(void *dec) { c_flush(NULL, &((phone *)dec)->d); }
void player_omx_close(void *dec)
{
    phone *p = (phone *)dec;
    c_flush(NULL, &p->d);
    avcodec_free_context(&p->d.ctx);
    av_frame_free(&p->d.frame);
    free(p);
    g_open_now--;
}
void player_omx_abandon(void *dec) { g_abandoned++; player_omx_close(dec); }

/* ------------------------------------------------------------------------------------------------------------------- the films */

typedef struct film { struct { uint8_t *data; size_t size; int64_t time_us; bool key; } u[1000]; int n; uint8_t *config; int config_size, width, height; } film;
typedef struct shown { int64_t time_us; uint32_t sum; } shown;

static bool film_read(film *f, const char *path)
{
    AVFormatContext *c = NULL;
    AVBSFContext *b = NULL;
    AVPacket *p = av_packet_alloc();
    memset(f, 0, sizeof(*f));
    if (avformat_open_input(&c, path, NULL, NULL) < 0 || avformat_find_stream_info(c, NULL) < 0) return false;
    av_bsf_alloc(av_bsf_get_by_name("h264_mp4toannexb"), &b);
    avcodec_parameters_copy(b->par_in, c->streams[0]->codecpar);
    b->time_base_in = c->streams[0]->time_base;
    av_bsf_init(b);
    f->config = (uint8_t *)malloc((size_t)b->par_out->extradata_size);
    memcpy(f->config, b->par_out->extradata, (size_t)b->par_out->extradata_size);
    f->config_size = b->par_out->extradata_size;
    f->width = b->par_out->width;
    f->height = b->par_out->height;
    while (av_read_frame(c, p) == 0) {
        av_bsf_send_packet(b, p);
        while (av_bsf_receive_packet(b, p) == 0) {
            f->u[f->n].data = (uint8_t *)malloc((size_t)p->size);
            memcpy(f->u[f->n].data, p->data, (size_t)p->size);
            f->u[f->n].size = (size_t)p->size;
            f->u[f->n].key = (p->flags & AV_PKT_FLAG_KEY) != 0;
            f->u[f->n++].time_us = av_rescale_q(p->pts, b->time_base_out, (AVRational){ 1, 1000000 });
            av_packet_unref(p);
        }
    }
    av_packet_free(&p);
    av_bsf_free(&b);
    avformat_close_input(&c);
    return f->n > 0;
}

/* ------------------------------------------------------------------------------------------------------------------- the app */

static uint32_t sum_of(const megler_codec_picture *p)
{
    uint32_t s = 2166136261u;
    int x, y;
    for (y = 0; y < p->height; y++) for (x = 0; x < p->width; x++) s = (s ^ p->data[y * p->stride + x]) * 16777619u;
    for (y = 0; y < p->height / 2; y++) for (x = 0; x < p->width; x++) s = (s ^ p->chroma[y * p->chroma_stride + x]) * 16777619u;
    return s;
}

static int take(void *dec, shown *out, int n, int most)
{
    megler_codec_picture pic;
    void *p;
    while (most-- > 0 && (p = c_pull_picture(NULL, dec, &pic)) != NULL) {
        out[n].time_us = pic.time_us;
        CHECK((pic.format == MEGLER_CODEC_GPU) == g_display, "a picture of form %d", pic.format);
        if (pic.format == MEGLER_CODEC_GPU) CHECK(c_read_picture(NULL, p, &pic), "a picture that cannot be read");
        out[n++].sum = sum_of(&pic);
        c_release_picture(NULL, p);
    }
    return n;
}

static void *open_for(const film *f)
{
    megler_codec_format fmt;
    memset(&fmt, 0, sizeof(fmt));
    fmt.width = f->width;
    fmt.height = f->height;
    fmt.config = f->config;
    fmt.config_size = (size_t)f->config_size;
    return c_open(NULL, MEGLER_CODEC_H264, &fmt);
}

/* The film's units from `from` on, `rounds` times, played: what is shown. The app takes so many pictures at most after each unit. */
static int play(const film *f, void *dec, int from, int to, int most, int64_t later, shown *out, int n)
{
    int i;
    for (i = from; i < to; i++) {
        CHECK(c_push(NULL, dec, f->u[i].data, f->u[i].size, f->u[i].time_us + later), "unit %d", i);
        n = take(dec, out, n, most);
    }
    return n;
}

static int ends(void *dec, shown *out, int n)
{
    c_drain(NULL, dec);
    return take(dec, out, n, 10000);
}

static bool same(const shown *a, int na, const shown *b, int nb, const char *what, int k)
{
    int i;
    if (na != nb) {
        printf("  %s, %d: %d pictures, %d expected\n", what, k, na, nb);
        return false;
    }
    for (i = 0; i < na; i++)
        if (a[i].time_us != b[i].time_us || a[i].sum != b[i].sum) {
            printf("  %s, %d: picture %d of %d is of %lld us (sum %08x), expected of %lld us (%08x)\n", what, k, i, na, (long long)a[i].time_us, a[i].sum, (long long)b[i].time_us, b[i].sum);
            return false;
        }
    return true;
}

static void plan(int a, int b, int c)
{
    g_plan[0] = a;
    g_plan[1] = b;
    g_plan[2] = c;
    g_plans = 3;
    g_opened = g_abandoned = 0;
}

static shown g_want[3000], g_got[3000];

static void film_test(const char *path)
{
    film *f = (film *)malloc(sizeof(*f));
    int want, got, k, keys = 0, second = 0, most;
    void *d;
    if (!film_read(f, path)) { CHECK(false, "%s", path); return; }
    for (k = 0; k < f->n; k++) if (f->u[k].key && ++keys == 2) second = k;
    g_there = false;
    d = open_for(f);
    want = ends(d, g_want, play(f, d, 0, f->n, 99, 0, g_want, 0));
    c_close(NULL, d);
    g_there = true;
    printf("%s: %d access units, %d of them keys, the second at %d; %d pictures\n", path, f->n, keys, second, want);
    CHECK(want == f->n && keys >= 2, "%d of %d", want, f->n);

    /* The phone's own does it all. */
    plan(WELL, WELL, WELL);
    d = open_for(f);
    got = ends(d, g_got, play(f, d, 0, f->n, 99, 0, g_got, 0));
    c_close(NULL, d);
    CHECK(same(g_got, got, g_want, want, "no failure", 0) && g_opened == 1 && !g_abandoned, "opened %d", g_opened);

    /* It fails, or stops, after each number of units, with an app that takes all pictures at once or one at a time; and FFmpeg has it from there on. */
    for (most = 99; most > 0; most -= 98)
        for (g_stops = false; ; g_stops = true) {
            for (k = 0; k < f->n; k += k < 40 ? 1 : 13) {
                g_well = false;
                plan(k, WELL, WELL);
                d = open_for(f);
                got = ends(d, g_got, play(f, d, 0, f->n, most, 0, g_got, 0));
                c_close(NULL, d);
                CHECK(same(g_got, got, g_want, want, g_stops ? "it stops" : "it fails", k) && g_opened == 1 && g_abandoned == 1, "at %d: opened %d, given up %d", k, g_opened, g_abandoned);
            }
            if (g_stops) break;
        }
    g_stops = false;
    /* The phone's own again at the next key frame, which fails too, and again. */
    for (k = 0; k < second; k += 5) {
        g_well = true;
        plan(k, k + 3, WELL);
        d = open_for(f);
        got = ends(d, g_got, play(f, d, 0, f->n, 99, 0, g_got, 0));
        c_close(NULL, d);
        CHECK(same(g_got, got, g_want, want, "again at the key frame", k) && g_opened == (keys > 2 ? 3 : 2) && g_abandoned == (second + k + 3 < f->n ? 2 : 1), "at %d: opened %d, given up %d", k, g_opened, g_abandoned);
    }
    /* Not had as the video begins, but at the next key frame. */
    plan(NOT_ASKED, WELL, WELL);
    d = open_for(f);
    got = ends(d, g_got, play(f, d, 0, f->n, 99, 0, g_got, 0));
    c_close(NULL, d);
    CHECK(same(g_got, got, g_want, want, "had later", 0) && g_opened == 2, "opened %d", g_opened);
    /* One that was asked for comes later: at the first unit, at a key frame after the one it was asked at, or never (0.1.0.83 on a Passport: the app's thread stood in it, and the video with it). */
    for (k = 0; k < f->n; k += 7) {
        int late;
        for (late = 0; late < 4; late++) {
            const int had = g_left;
            g_well = true;
            g_late = 0;
            plan(k, WELL, WELL);
            if (late == 3) g_late = STANDS;
            d = open_for(f);                       /* (late: FFmpeg from the beginning, the phone's asked for once) */
            g_late = late == 0 ? 1 : late == 1 ? 2 : STANDS;
            got = ends(d, g_got, play(f, d, 0, f->n, 99, 0, g_got, 0));
            c_close(NULL, d);
            CHECK(same(g_got, got, g_want, want, "it comes late", k * 10 + late) && !g_asked_now && g_left - had <= 1 && g_opened <= 1 + keys, "late %d, at %d: opened %d, asked for %d, left %d", late, k,
                  g_opened, g_asked_now, g_left - had);
            if (late == 3) CHECK(g_opened == 1 && !g_abandoned && g_left == had + 1, "one that stands: opened %d, left %d", g_opened, g_left - had);
            if (late == 2 && k < second) CHECK(g_opened == 2 && g_abandoned == 1 && g_left == had + 1, "the next one stands: opened %d, given up %d, left %d", g_opened, g_abandoned, g_left - had);
            if (late == 0 && k < second && keys > 2) CHECK(g_opened == 2 && g_abandoned == 1 && g_left == had, "it is there at the third key frame: opened %d, given up %d, left %d", g_opened, g_abandoned, g_left - had);
        }
    }
    /* ... or comes, and has failed as it waited, with its configuration alone: FFmpeg goes on undisturbed, nothing is decoded anew, and the next one is asked for at a later key frame. */
    for (k = 1; k < 4; k++) {
        g_well = true;
        g_late = k;
        g_dead = true;
        g_went_on = 0;
        plan(WELL, WELL, WELL);
        d = open_for(f);
        got = ends(d, g_got, play(f, d, 0, f->n, 99, 0, g_got, 0));
        c_close(NULL, d);
        CHECK(same(g_got, got, g_want, want, "it failed as it waited", k) && !g_asked_now && !g_went_on && g_abandoned == (1 + keys) / (k + 1), "late %d: FFmpeg took over %d times, given up %d", k, g_went_on, g_abandoned);
    }
    g_dead = false;
    /* ... with a flush meanwhile, and the app closing the decoder while it is still to come. */
    for (k = 0; k < 20; k += 3) {
        int from = 0;
        while (from < want && g_want[from].time_us != f->u[second].time_us) from++;
        g_late = k & 1 ? 1 : STANDS;
        plan(WELL, WELL, WELL);
        d = open_for(f);
        play(f, d, 0, k, 99, 0, g_got, 0);
        c_flush(NULL, d);
        got = ends(d, g_got, play(f, d, second, f->n, 99, 0, g_got, 0));
        c_close(NULL, d);
        CHECK(same(g_got, got, g_want + from, want - from, "a flush while it comes", k) && !g_asked_now, "at %d", k);
        d = open_for(f);
        play(f, d, 0, k, 0, 0, g_got, 0);
        c_close(NULL, d);
        CHECK(!g_asked_now, "closed at %d: %d asked for", k, g_asked_now);
    }
    g_late = 0;
    /* Its end does not come out. */
    g_well = false;
    g_no_end = true;
    plan(WELL, WELL, WELL);
    d = open_for(f);
    got = ends(d, g_got, play(f, d, 0, f->n, 99, 0, g_got, 0));
    c_close(NULL, d);
    g_no_end = false;
    CHECK(same(g_got, got, g_want, want, "no end", 0) && g_abandoned == 1, "given up %d", g_abandoned);
    /* The app goes elsewhere (a flush), before and after it fails: all is shown from there on. */
    for (k = 3; k < 40; k += 4) {
        int from = 0, i;
        while (from < want && g_want[from].time_us != f->u[second].time_us) from++;
        plan(second + k - 10 > 0 && k & 1 ? second + k - 10 : k, WELL, WELL);
        d = open_for(f);
        i = play(f, d, 0, 20, 99, 0, g_got, 0);
        c_flush(NULL, d);
        got = ends(d, g_got, play(f, d, second, f->n, 99, 0, g_got, 0));
        c_close(NULL, d);
        CHECK(i <= 20 && same(g_got, got, g_want + from, want - from, "after a flush", k), "at %d", k);
    }
    /* The video begins again with the times it had, and no flush. */
    for (k = 0; k < 40; k += 3) {
        int i;
        shown *two = (shown *)malloc(sizeof(shown) * (size_t)want * 2);
        memcpy(two, g_want, sizeof(shown) * (size_t)want);
        memcpy(two + want, g_want, sizeof(shown) * (size_t)want);
        plan(f->n + k, WELL, WELL);
        d = open_for(f);
        got = play(f, d, 0, f->n, 99, 0, g_got, 0);
        got = ends(d, g_got, play(f, d, 0, f->n, 99, 0, g_got, got));
        c_close(NULL, d);
        /* (FFmpeg alone keeps the first round's last pictures back until the second's come: the order is the same.) */
        for (i = 0; i < got && i < want * 2 && g_got[i].time_us == two[i].time_us && g_got[i].sum == two[i].sum; i++) {}
        CHECK(got == want * 2 && i == got, "begun again, %d: %d pictures of %d, alike up to %d", k, got, want * 2, i);
        free(two);
    }
    CHECK(g_open_now == 0, "%d are open", g_open_now);
    for (k = 0; k < f->n; k++) free(f->u[k].data);
    free(f->config);
    free(f);
}

/* ------------------------------------------------------------------------------------------------------------- VP9 and VP8 */

/* An .ivf film's samples as an app has them, and its pictures as FFmpeg's decoder says them in one thread: as NV12, an odd row or column left out. */
static bool vpx_read(film *f, const char *path, int *kind, shown *want, int *count)
{
    AVFormatContext *c = NULL;
    AVCodecContext *d;
    AVFrame *fr = av_frame_alloc();
    AVPacket *p = av_packet_alloc();
    bool more = true;
    memset(f, 0, sizeof(*f));
    *count = 0;
    if (avformat_open_input(&c, path, NULL, NULL) < 0) return false;
    *kind = c->streams[0]->codecpar->codec_id == AV_CODEC_ID_VP9 ? MEGLER_CODEC_VP9 : MEGLER_CODEC_VP8;
    d = avcodec_alloc_context3(avcodec_find_decoder(c->streams[0]->codecpar->codec_id));
    d->thread_count = 1;
    if (avcodec_open2(d, d->codec, NULL) < 0) return false;
    f->width = c->streams[0]->codecpar->width;
    f->height = c->streams[0]->codecpar->height;
    while (more) {
        more = av_read_frame(c, p) == 0 && f->n < (int)(sizeof(f->u) / sizeof(f->u[0]));
        if (more) {
            f->u[f->n].data = (uint8_t *)malloc((size_t)p->size);
            memcpy(f->u[f->n].data, p->data, (size_t)p->size);
            f->u[f->n].size = (size_t)p->size;
            f->u[f->n].key = (p->flags & AV_PKT_FLAG_KEY) != 0;
            p->pts = p->dts = f->u[f->n++].time_us = av_rescale_q(p->pts, c->streams[0]->time_base, (AVRational){ 1, 1000000 });
        }
        avcodec_send_packet(d, more ? p : NULL);
        while (avcodec_receive_frame(d, fr) == 0) {
            const int w = fr->width & ~1, h = fr->height & ~1, ten = fr->format == AV_PIX_FMT_YUV420P10LE;
            uint32_t s = 2166136261u;
            int x, y, k;
#define AT(plane, x, y) (ten ? (((const uint16_t *)(fr->data[plane] + (y) * fr->linesize[plane]))[x] >> 2) : fr->data[plane][(y) * fr->linesize[plane] + (x)])
            for (y = 0; y < h; y++) for (x = 0; x < w; x++) s = (s ^ (uint8_t)AT(0, x, y)) * 16777619u;
            for (y = 0; y < h / 2; y++) for (x = 0; x < w / 2; x++) for (k = 1; k < 3; k++) s = (s ^ (uint8_t)AT(k, x, y)) * 16777619u;
#undef AT
            if (ten || fr->format == AV_PIX_FMT_YUV420P) {
                want[*count].time_us = fr->best_effort_timestamp;
                want[(*count)++].sum = s;
            }
        }
        av_packet_unref(p);
    }
    av_packet_free(&p);
    av_frame_free(&fr);
    avcodec_free_context(&d);
    avformat_close_input(&c);
    return f->n > 0;
}

static void vpx_test(char **paths, int n)
{
    film *f = (film *)malloc(sizeof(*f) * (size_t)n);
    shown *all = (shown *)malloc(sizeof(*all) * 3000);
    int kind[16], count[16], i, k, got, total = 0;
    void *d;
    for (i = 0; i < n; i++) {
        megler_codec_format fmt;
        if (!vpx_read(&f[i], paths[i], &kind[i], g_want, &count[i])) { CHECK(false, "%s", paths[i]); return; }
        printf("%s: %d samples, %d pictures of %dx%d\n", paths[i], f[i].n, count[i], f[i].width, f[i].height);
        memset(&fmt, 0, sizeof(fmt));
        fmt.width = f[i].width;
        fmt.height = f[i].height;
        CHECK(c_supports(NULL, kind[i]), "kind %d", kind[i]);
        for (k = 0; k < 2; k++) {
            int second = 0, from = 0, j;
            g_display = k;
            d = c_open(NULL, kind[i], &fmt);
            got = ends(d, g_got, play(&f[i], d, 0, f[i].n, 99, 0, g_got, 0));
            CHECK(same(g_got, got, g_want, count[i], k ? "to the display" : "in memory", i), "%s", paths[i]);
            /* All of it again through the same decoder, which has been told of its end; then a flush, and from a later key frame on. */
            got = ends(d, g_got, play(&f[i], d, 0, f[i].n, 1, 0, g_got, 0));
            CHECK(same(g_got, got, g_want, count[i], "again", i), "%s", paths[i]);
            for (j = f[i].n - 1; j > 0 && !second; j--) if (f[i].u[j].key) second = j;
            play(&f[i], d, 0, f[i].n < 7 ? f[i].n : 7, 99, 0, g_got, 0);
            c_flush(NULL, d);
            while (from < count[i] && g_want[from].time_us < f[i].u[second].time_us) from++;
            got = ends(d, g_got, play(&f[i], d, second, f[i].n, 99, 0, g_got, 0));
            CHECK(same(g_got, got, g_want + from, count[i] - from, "after a flush", second), "%s", paths[i]);
            c_close(NULL, d);
            CHECK(!g_held, "%d pictures not let go of", g_held);
        }
        if (total + count[i] < 3000) memcpy(all + total, g_want, sizeof(*all) * (size_t)count[i]), total += count[i];
    }
    /* Films of one kind one after another through one decoder, as an app's player goes from one size to another at a key frame. */
    for (k = 0; k < 2; k++) {
        const int of = k ? MEGLER_CODEC_VP8 : MEGLER_CODEC_VP9;
        shown *w = g_want;
        int at = 0, nw = 0;
        d = NULL;
        got = 0;
        for (i = 0; i < n; at += count[i++]) {
            megler_codec_format fmt;
            int j;
            if (kind[i] != of || !count[i]) continue;
            memset(&fmt, 0, sizeof(fmt));
            if (!d) d = c_open(NULL, of, &fmt);
            for (j = 0; j < count[i]; j++) w[nw] = all[at + j], w[nw++].time_us += 1000000000ll * i;
            got = play(&f[i], d, 0, f[i].n, 99, 1000000000ll * i, g_got, got);
        }
        if (!d) continue;
        got = ends(d, g_got, got);
        c_close(NULL, d);
        CHECK(same(g_got, got, w, nw, k ? "the VP8 films in a row" : "the VP9 films in a row", 0), "%d pictures", nw);
        printf("%s films in a row: %d pictures\n", k ? "VP8" : "VP9", nw);
    }
    for (i = 0; i < n; i++) for (k = 0; k < f[i].n; k++) free(f[i].u[k].data);
    free(f);
    free(all);
}

int main(int argc, char **argv)
{
    int i;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (getenv("SAID")) g_quiet = 0;
    av_log_set_level(AV_LOG_FATAL);
    for (i = 1; i < argc; i++) {
        const char *dot = strrchr(argv[i], '.');
        if (dot && !strcmp(dot, ".ivf")) {
            vpx_test(argv + i, argc - i);
            break;
        }
        film_test(argv[i]);
    }
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
