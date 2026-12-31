/*
 * How the phone's video decoder is asked for and let go of (app/bb10/omx.c), tried on a PC with a stand-in for BlackBerry 10's OpenMAX IL core that answers at once, late, or never: whoever plays a video
 * is to wait for a moment at the most, whatever the core does; while it stands nothing more is asked of it, and after it stood for long never again. In 0.1.0.83 the app's codec thread stood with it.
 *
 *     gcc -std=gnu11 -O1 -g -Wall -Wno-unused-function -fsanitize=address,undefined -Itools/pc -Iapp/bb10 -Iapp/bb10/openmax -Icore/include -o /tmp/test-omx tools/test-omx.c -lpthread -ldl && /tmp/test-omx
 *     (and with -fsanitize=thread)
 */
#define _GNU_SOURCE 1
#include <dlfcn.h>
#include <time.h>
#include <unistd.h>

static void *core_open(const char *name, int how);
static void *core_sym(void *so, const char *name);
static char g_folder[64] = "/tmp/test-omx-XXXXXX";       /* where Megler's apps tell each other that the service stands */
#define STANDS_FOLDER g_folder
static long g_clock;                     /* seconds added to the clock omx.c sees: what is long need not be waited for */
static int clock_of(clockid_t id, struct timespec *t);
#define dlopen core_open
#define dlsym core_sym
#define clock_gettime clock_of
#include "../app/bb10/omx.c"
#undef dlopen
#undef dlsym
#undef clock_gettime
#include <stdarg.h>
#include <sys/wait.h>

static int g_checks, g_failed;
static char g_said[64][300];
static int g_nsaid;
static pthread_mutex_t g_said_lock = PTHREAD_MUTEX_INITIALIZER;
#define SET(x, v) __atomic_store_n(&(x), (v), __ATOMIC_SEQ_CST)
#define CHECK(x, ...) do { g_checks++; if (!(x)) { g_failed++; printf("FAIL line %d: %s: ", __LINE__, #x); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int clock_of(clockid_t id, struct timespec *t)
{
    const int r = clock_gettime(id, t);
    if (id == CLOCK_MONOTONIC) t->tv_sec += __atomic_load_n(&g_clock, __ATOMIC_SEQ_CST);
    return r;
}

/* ------------------------------------------------------------------------------------------------ what omx.c asks of the player */

struct player g_player;
void player_log_flush(void) { }
void player_log(const char *fmt, ...)
{
    va_list ap;
    pthread_mutex_lock(&g_said_lock);
    va_start(ap, fmt);
    vsnprintf(g_said[g_nsaid++ % 64], sizeof(g_said[0]), fmt, ap);
    va_end(ap);
    pthread_mutex_unlock(&g_said_lock);
}
static bool said(const char *what)
{
    bool is = false;
    int i;
    pthread_mutex_lock(&g_said_lock);
    for (i = 0; i < 64 && i < g_nsaid; i++) is = is || strstr(g_said[i], what);
    pthread_mutex_unlock(&g_said_lock);
    return is;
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

/* -------------------------------------------------------------------------------------------------------------------- the core */

typedef struct component {
    OMX_COMPONENTTYPE c;
    OMX_CALLBACKTYPE cb;
    void *app;
    int state;
} component;
/* Where it stands, for how many milliseconds (or until g_go): as it gives a decoder, as that goes to Idle, as one is let go of. */
static volatile int g_get_ms, g_idle_ms, g_free_ms;
static volatile bool g_go;
static volatile int g_there, g_most, g_given, g_freed;

static void stands(volatile int *ms)
{
    int k;
    for (k = __atomic_load_n(ms, __ATOMIC_SEQ_CST); k > 0 && !__atomic_load_n(&g_go, __ATOMIC_SEQ_CST); k -= 5) usleep(5000);
}

static OMX_ERRORTYPE c_param(OMX_HANDLETYPE h, OMX_INDEXTYPE i, OMX_PTR p)
{
    (void)h;
    if (i == OMX_IndexParamPortDefinition) {
        OMX_PARAM_PORTDEFINITIONTYPE *d = (OMX_PARAM_PORTDEFINITIONTYPE *)p;
        d->nBufferCountActual = 4;
        d->nBufferSize = 640 * 384 * 3 / 2;
        d->format.video.nFrameWidth = 640;
        d->format.video.nFrameHeight = 368;
        d->format.video.nStride = 640;
        d->format.video.nSliceHeight = 384;
        d->format.video.eColorFormat = OMX_COLOR_FormatYUV420PackedSemiPlanar;
    }
    return OMX_ErrorNone;
}
static OMX_ERRORTYPE c_set(OMX_HANDLETYPE h, OMX_INDEXTYPE i, OMX_PTR p) { (void)h; (void)i; (void)p; return OMX_ErrorNone; }
static OMX_ERRORTYPE c_config(OMX_HANDLETYPE h, OMX_INDEXTYPE i, OMX_PTR p) { (void)h; (void)i; (void)p; return OMX_ErrorUnsupportedIndex; }
static OMX_ERRORTYPE c_command(OMX_HANDLETYPE h, OMX_COMMANDTYPE cmd, OMX_U32 n, OMX_PTR data)
{
    component *c = (component *)((OMX_COMPONENTTYPE *)h)->pComponentPrivate;
    (void)data;
    if (cmd == OMX_CommandStateSet) {
        if (n == OMX_StateIdle && c->state != OMX_StateExecuting) stands(&g_idle_ms);
        c->state = (int)n;
    }
    c->cb.EventHandler(h, c->app, OMX_EventCmdComplete, cmd, n, NULL);
    if (cmd == OMX_CommandFlush) c->cb.EventHandler(h, c->app, OMX_EventCmdComplete, cmd, n, NULL);
    return OMX_ErrorNone;
}
static OMX_ERRORTYPE c_buffer(OMX_HANDLETYPE h, OMX_BUFFERHEADERTYPE **b, OMX_U32 port, OMX_PTR app, OMX_U32 size)
{
    (void)h;
    (void)port;
    (void)app;
    *b = (OMX_BUFFERHEADERTYPE *)calloc(1, sizeof(**b));
    (*b)->pBuffer = (OMX_U8 *)malloc(size);
    (*b)->nAllocLen = size;
    return OMX_ErrorNone;
}
static OMX_ERRORTYPE c_buffer_free(OMX_HANDLETYPE h, OMX_U32 port, OMX_BUFFERHEADERTYPE *b)
{
    (void)h;
    (void)port;
    free(b->pBuffer);
    free(b);
    return OMX_ErrorNone;
}
static OMX_ERRORTYPE c_empty(OMX_HANDLETYPE h, OMX_BUFFERHEADERTYPE *b)
{
    component *c = (component *)((OMX_COMPONENTTYPE *)h)->pComponentPrivate;
    return c->cb.EmptyBufferDone(h, c->app, b);
}
static OMX_ERRORTYPE c_fill(OMX_HANDLETYPE h, OMX_BUFFERHEADERTYPE *b) { (void)h; (void)b; return OMX_ErrorNone; }

static OMX_ERRORTYPE core_init(void) { return OMX_ErrorNone; }
static OMX_ERRORTYPE core_get(OMX_HANDLETYPE *h, OMX_STRING name, OMX_PTR app, OMX_CALLBACKTYPE *cb)
{
    component *c = (component *)calloc(1, sizeof(*c));
    int now;
    (void)name;
    stands(&g_get_ms);
    c->c.pComponentPrivate = c;
    c->c.GetParameter = c_param;
    c->c.SetParameter = c_set;
    c->c.GetConfig = c_config;
    c->c.SendCommand = c_command;
    c->c.AllocateBuffer = c_buffer;
    c->c.FreeBuffer = c_buffer_free;
    c->c.EmptyThisBuffer = c_empty;
    c->c.FillThisBuffer = c_fill;
    c->cb = *cb;
    c->app = app;
    c->state = OMX_StateLoaded;
    *h = &c->c;
    now = __sync_add_and_fetch(&g_there, 1);
    if (now > g_most) g_most = now;
    __sync_add_and_fetch(&g_given, 1);
    return OMX_ErrorNone;
}
static OMX_ERRORTYPE core_free(OMX_HANDLETYPE h)
{
    stands(&g_free_ms);
    free(((OMX_COMPONENTTYPE *)h)->pComponentPrivate);
    __sync_sub_and_fetch(&g_there, 1);
    __sync_add_and_fetch(&g_freed, 1);
    return OMX_ErrorNone;
}
static void *core_open(const char *name, int how) { static char core; (void)name; (void)how; return &core; }
static void *core_sym(void *so, const char *name)
{
    (void)so;
    return !strcmp(name, "OMX_Init") ? (void *)core_init : !strcmp(name, "OMX_GetHandle") ? (void *)core_get : (void *)core_free;
}

/* --------------------------------------------------------------------------------------------------------------------- the app */

static double ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}
static void quiet(void)
{
    int k;
    for (k = 0; k < 4000 && (g_asking > 0 || g_there > 0); k++) usleep(2000);
    CHECK(g_asking == 0 && g_there == 0 && g_given == g_freed, "%d threads ask still, %d decoders there, %d given, %d freed", g_asking, g_there, g_given, g_freed);
}
static void as_new(void)
{
    SET(g_get_ms, 0);
    SET(g_idle_ms, 0);
    SET(g_free_ms, 0);
    SET(g_go, false);
    g_stood_until = 0;
    g_bad = 0;
    g_bad_until = g_refused_until = 0;
    g_nsaid = 0;
    memset(g_said, 0, sizeof(g_said));
    g_most = 0;
}

static const uint8_t k_config[16] = { 0, 0, 0, 1, 0x67, 1, 2, 3 }, k_unit[40] = { 0, 0, 0, 1, 0x65 };
static megler_codec_format format(void)
{
    megler_codec_format f;
    memset(&f, 0, sizeof(f));
    f.width = 640;
    f.height = 360;
    f.config = k_config;
    f.config_size = sizeof(k_config);
    return f;
}

static bool stood(void) { return now_s() < g_stood_until; }

/* As codec_open does it: the decoder, or what was asked for and is still to come. */
static void *has(void **ask)
{
    const megler_codec_format f = format();
    void *d = NULL;
    *ask = player_omx_ask(&f, true);
    if (*ask && player_omx_answered(*ask, true, &d)) *ask = NULL;
    return d;
}

/* A video's thread that asks and lets go of it again at every moment, beside another that does the same. */
static int g_had, g_asked_for;
static void *asks_and_goes(void *arg)
{
    const megler_codec_format f = format();
    unsigned seed = (unsigned)(uintptr_t)arg;
    int k;
    for (k = 0; k < 250; k++) {
        void *d = NULL, *a = player_omx_ask(&f, rand_r(&seed) % 4 != 0);
        if (a) __sync_add_and_fetch(&g_asked_for, 1);
        usleep(rand_r(&seed) % 12000);
        if (a && !(rand_r(&seed) & 1 && player_omx_answered(a, true, &d))) player_omx_unask(a);
        if (!d) continue;
        __sync_add_and_fetch(&g_had, 1);
        if (rand_r(&seed) & 1) player_omx_push(d, k_unit, sizeof(k_unit), 1, false);
        if (rand_r(&seed) & 1) player_omx_close(d);
        else {
            player_omx_abandon(d);
            SET(g_bad, 0);
            SET(g_bad_until, 0);
        }
    }
    return NULL;
}

/* The notes in the folder: how many there are, and whether `pid`'s is. */
static int notes(int pid, bool *has_it)
{
    struct dirent *e;
    DIR *d = opendir(g_folder);
    int n = 0, p;
    *has_it = false;
    while (d && (e = readdir(d)) != NULL)
        if (sscanf(e->d_name, "stands-%d", &p) == 1) {
            n++;
            *has_it = *has_it || p == pid;
        }
    if (d) closedir(d);
    return n;
}
static void note_of(int pid, long up, long long day)
{
    char path[200];
    FILE *f;
    snprintf(path, sizeof(path), "%s/stands-%d", g_folder, pid);
    f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "%ld %lld\n", up, day);
    fclose(f);
}

/* An app whose thread stands in the service cannot end on the phone, and the others do not ask while it is there. */
static void others(void)
{
    void *ask, *d;
    bool has_it;
    pid_t other;
    int k, state;

    /* It does not answer: said in a note after a while, and taken back when it answers. */
    as_new();
    SET(g_get_ms, 1000000);
    d = has(&ask);
    CHECK(!d && ask && notes(getpid(), &has_it) == 0, "a note at once");
    player_omx_unask(ask);
    __atomic_add_fetch(&g_clock, STANDS_NOTED_S + 1, __ATOMIC_SEQ_CST);
    d = has(&ask);
    CHECK(!d && !ask && notes(getpid(), &has_it) == 1 && has_it && said("the other apps are told not to ask it"), "no note while it stands");
    CHECK(player_omx_stands(), "nothing stands");
    SET(g_go, true);
    quiet();
    CHECK(notes(getpid(), &has_it) == 0 && !player_omx_stands(), "the note is there though it answered");
    g_stood_until = 0;

    /* Another app's, whose process is there: not asked, an encoder neither. */
    as_new();
    other = fork();
    if (!other) {
        for (;;) pause();
    }
    note_of(other, now_s(), (long long)time(NULL));
    __atomic_add_fetch(&g_clock, 11, __ATOMIC_SEQ_CST);
    d = has(&ask);
    CHECK(!d && !ask && said("does not answer another app") && !player_omx_well(), "asked while another app stands in it");
    CHECK(player_omx_component(&(OMX_HANDLETYPE){ NULL }, "OMX.qcom.video.encoder.avc", NULL, NULL) != OMX_ErrorNone, "an encoder was asked for");
    /* It is gone: asked again within ten seconds, and its note is no more. */
    kill(other, SIGKILL);
    waitpid(other, &state, 0);
    d = has(&ask);
    CHECK(!d && !ask, "looked at the folder again at once");
    __atomic_add_fetch(&g_clock, 11, __ATOMIC_SEQ_CST);
    d = has(&ask);
    CHECK(d && !ask && notes(other, &has_it) == 0, "not asked though the other is gone");
    if (d) player_omx_close(d);
    quiet();

    /* A note from before the phone was started again, its number another process' now: by the phone's clock, or by the day's. */
    for (k = 0; k < 3; k++) {
        as_new();
        note_of(getppid(), k == 0 ? now_s() + 100000 : k == 1 ? now_s() - 50 : now_s() - 5000, (long long)time(NULL) - (k == 1 ? 4000 : k == 2 ? 100 : 0));
        __atomic_add_fetch(&g_clock, 11, __ATOMIC_SEQ_CST);
        d = has(&ask);
        CHECK(d && !ask && notes(getppid(), &has_it) == 0, "a note from before the restart is believed, %d", k);
        if (d) player_omx_close(d);
        quiet();
    }

    /* The app ends while it stands: noted at once, for its process is there until it is answered. */
    other = fork();
    if (!other) {
        as_new();
        SET(g_get_ms, 1000000);
        d = has(&ask);
        __atomic_add_fetch(&g_clock, 5, __ATOMIC_SEQ_CST);
        player_omx_end();
        player_omx_leave();
        _exit(notes(getpid(), &has_it) == 1 && has_it && player_omx_stands() ? 7 : 8);
    }
    waitpid(other, &state, 0);
    CHECK(WIFEXITED(state) && WEXITSTATUS(state) == 7, "no note at the app's end: %x", state);
    as_new();
    __atomic_add_fetch(&g_clock, 11, __ATOMIC_SEQ_CST);
    d = has(&ask);
    CHECK(d && !ask && notes(other, &has_it) == 0, "not asked after an app that has ended after all");
    if (d) player_omx_close(d);
    quiet();
}

int main(void)
{
    void *ask, *d, *e;
    pthread_t two[2];
    double t;
    int k, n;
    strcpy(g_player.data_dir, "/nowhere");
    if (!mkdtemp(g_folder)) return 1;

    /* It answers at once: opened, fed, closed, twenty times, one after another and never two at a time. */
    for (k = 0; k < 20; k++) {
        as_new();
        d = has(&ask);
        CHECK(d && !ask, "round %d", k);
        CHECK(player_omx_push(d, k_unit, sizeof(k_unit), 1, false), "a unit");
        player_omx_flush(d);
        CHECK(!player_omx_failed(d), "failed at a flush");
        player_omx_close(d);
        CHECK(g_there == 0 && !stood(), "closed in place: %d there", g_there);
    }
    quiet();

    /* It takes 300 ms for each thing: waited for, and the next one waits for the last one's closing. */
    as_new();
    SET(g_get_ms, 300);
    SET(g_free_ms, 300);
    d = has(&ask);
    CHECK(d && !ask, "a slow one");
    player_omx_close(d);
    e = has(&ask);
    CHECK(e && !ask && g_most == 1, "the next: %d at a time", g_most);
    player_omx_close(e);
    quiet();

    /* The tester's: one fails, its closing stands, and nobody else does. */
    as_new();
    d = has(&ask);
    CHECK(d != NULL, "one to fail");
    SET(g_free_ms, 1000000);
    t = ms();
    player_omx_abandon(d);
    CHECK(ms() - t < 200 && !player_omx_well(), "given up in %.0f ms, well %d", ms() - t, player_omx_well());
    g_bad_until = g_refused_until = 0;
    CHECK(!player_omx_well(), "well while one is being closed");
    t = ms();
    d = has(&ask);                               /* (the next video, half a second later) */
    CHECK(!d && !ask && ms() - t < MOMENT_MS + 500, "the next video waited %.0f ms", ms() - t);
    __atomic_add_fetch(&g_clock, 10, __ATOMIC_SEQ_CST);
    t = ms();
    d = has(&ask);                               /* (and those after it do not wait at all) */
    CHECK(!d && !ask && ms() - t < 200, "a later one waited %.0f ms", ms() - t);
    CHECK(player_omx_component(&(OMX_HANDLETYPE){ NULL }, "OMX.qcom.video.encoder.avc", NULL, NULL) != OMX_ErrorNone, "an encoder was asked for");
    __atomic_add_fetch(&g_clock, 30, __ATOMIC_SEQ_CST);
    SET(g_go, true);
    quiet();
    CHECK(stood() && said("took 4") && said("not asked for 10 minutes"), "it stood for 40 s, and is asked again");
    d = has(&ask);
    CHECK(!d && !ask && !player_omx_well(), "asked again right after it stood");
    /* (Ten minutes later it is, and a decoder is had as ever.) */
    __atomic_add_fetch(&g_clock, STOOD_REST_S, __ATOMIC_SEQ_CST);
    SET(g_free_ms, 0);
    CHECK(player_omx_well(), "not well after ten minutes");
    d = has(&ask);
    CHECK(d && !ask, "not asked after ten minutes");
    if (d) player_omx_close(d);
    quiet();

    /* One that never comes up: the first video's thread waits its time, has it later or never; the app's end does not wait for it. */
    as_new();
    SET(g_idle_ms, 1000000);
    t = ms();
    d = has(&ask);
    CHECK(!d && ask && ms() - t >= COMES_MS - 100 && ms() - t < COMES_MS + 500, "it waited %.0f ms", ms() - t);
    for (k = 0; k < 5; k++) CHECK(!player_omx_answered(ask, false, &d), "it is there?");
    t = ms();
    player_omx_unask(ask);
    CHECK(ms() - t < 200, "let go of in %.0f ms", ms() - t);
    __atomic_add_fetch(&g_clock, 20, __ATOMIC_SEQ_CST);
    d = has(&ask);
    CHECK(!d && !ask, "another while it stands");
    SET(g_go, true);
    quiet();
    CHECK(stood(), "it stood");

    /* One that comes after two seconds is waited for: a Passport's YouTube had such, and they played. */
    as_new();
    SET(g_idle_ms, 2000);
    d = has(&ask);
    CHECK(d && !ask && !stood(), "one of two seconds");
    if (d) player_omx_close(d);
    quiet();
    /* One that comes after four is there when it is asked after again, and is a decoder like any. */
    as_new();
    SET(g_idle_ms, 4000);
    d = has(&ask);
    CHECK(!d && ask, "not yet");
    for (k = 0; k < 400 && !player_omx_answered(ask, false, &d); k++) usleep(5000);
    CHECK(d && !stood(), "it came after %d looks", k);
    if (d) {
        CHECK(player_omx_push(d, k_unit, sizeof(k_unit), 1, false), "a unit");
        player_omx_close(d);
    }
    quiet();
    /* ... and one that comes after ten is not taken. */
    as_new();
    SET(g_idle_ms, 1000000);
    d = has(&ask);
    CHECK(!d && ask, "not yet");
    __atomic_add_fetch(&g_clock, 10, __ATOMIC_SEQ_CST);
    SET(g_go, true);
    for (k = 0; k < 400 && !player_omx_answered(ask, false, &d); k++) usleep(5000);
    CHECK(k < 400 && !d && stood(), "it was taken after ten seconds");
    quiet();

    /* Asked for and let go of again at every moment; the second is refused while the first is asked for. */
    for (k = 0; k < 60; k++) {
        const megler_codec_format f = format();
        void *a, *b;
        as_new();
        SET(g_get_ms, k % 4 * 5);
        SET(g_free_ms, k % 3 * 5);
        a = player_omx_ask(&f, false);
        b = player_omx_ask(&f, false);
        CHECK(a != NULL, "asked, round %d", k);
        usleep((useconds_t)(k % 7) * 3000);
        d = NULL;
        if (a && !(k & 1 && player_omx_answered(a, true, &d))) player_omx_unask(a);
        if (d) k & 2 ? player_omx_abandon(d) : player_omx_close(d);
        if (b) player_omx_unask(b);
        quiet();
    }

    /* ... and by two threads at once. */
    as_new();
    SET(g_get_ms, 3);
    SET(g_idle_ms, 2);
    SET(g_free_ms, 5);
    n = g_given;
    for (k = 0; k < 2; k++) pthread_create(&two[k], NULL, asks_and_goes, (void *)(uintptr_t)(k + 7));
    for (k = 0; k < 2; k++) pthread_join(two[k], NULL);
    quiet();
    CHECK(g_asked_for > 200 && g_had > 60 && g_given - n >= g_had && !stood(), "two at once: asked for %d, had %d, %d given", g_asked_for, g_had, g_given - n);

    others();

    /* The app ends with a decoder open, which the phone has back, and with one that stands. */
    as_new();
    e = has(&ask);
    CHECK(e && !ask, "one to be open");
    SET(g_idle_ms, 1000000);
    d = has(&ask);
    CHECK(!d && ask && g_there == 2, "not yet: %d there", g_there);
    __atomic_add_fetch(&g_clock, 5, __ATOMIC_SEQ_CST);
    SET(g_idle_ms, 0);
    n = g_freed;
    t = ms();
    player_omx_end();
    CHECK(ms() - t < 1800, "the app's end waited %.0f ms", ms() - t);
    CHECK(g_freed == n + 1 && g_there == 1, "%d given back at the app's end, %d there", g_freed - n, g_there);
    SET(g_go, true);
    usleep(100000);
    stands_note(false);
    CHECK(rmdir(g_folder) == 0, "notes are left in %s", g_folder);
    printf("%d checks, %d failed\n", g_checks, g_failed);
    fflush(stdout);
    _exit(g_failed != 0);
}
