/*
 * The app's sound (app/bb10/audio.c) tried on a PC, with a stand-in for BlackBerry 10's sound service whose channels run out: what is heard, in what order and at what pace,
 * and who holds a channel when.
 *
 *     gcc -std=gnu11 -Wall -g -fsanitize=address,undefined -Itools/pc -Iapp/bb10 -Icore/include -o /tmp/test-audio tools/test-audio.c -lpthread && (/tmp/test-audio 1 & /tmp/test-audio 2 & wait)
 *
 * (Half a minute each, for sound takes its time: its channels, and where it goes. With no number both, one after the other.)
 */
#define _GNU_SOURCE
#define AUDIO_KEPT_S 2
#define AUDIO_AGAIN_MS 300
#define PLAYER_QSA_H                         /* (its registers are ARM's) */
#include <stdio.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/asoundlib.h>
ssize_t snd_pcm_plugin_write(snd_pcm_t *pcm, const void *data, size_t bytes);
#define qsa_write snd_pcm_plugin_write
#include "../app/bb10/audio.c"
#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>

static int g_checks, g_failed;
#define CHECK(x) do { g_checks++; if (!(x)) { g_failed++; printf("FAIL %s:%d: %s\n", __func__, __LINE__, #x); } } while (0)

/* The phone. */
static volatile int g_free = 2, g_opens, g_asks, g_handles, g_voice_routes;
static volatile bool g_no_device, g_out_of_sight, g_own_handles;
static pthread_mutex_t g_phone = PTHREAD_MUTEX_INITIALIZER;
#define RATE_BYTES (44100 * 4)
struct snd_pcm {
    bool has, going, headset;
    long long written, play0;
    int underrun;
    unsigned handle;
};
/* What was heard: the number of each ten milliseconds, as they came to the speaker's queue. */
static int g_heard[60000];
static bool g_in_headset[60000];
static volatile int g_nheard;
static volatile bool g_headset, g_headset_refuses, g_headset_deaf;       /* a Bluetooth headset is there; will have no stream; is opened, and takes no sound of that form */
static volatile int g_headset_opens;
static long long g_first_us, g_last_us;

void player_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); printf("    "); vprintf(fmt, ap); printf("\n"); va_end(ap); }
bool player_is_hidden(void) { return g_out_of_sight; }
void player_wake(void) { }
void megler_set_media_volume(float level, bool muted, bool settable) { (void)level; (void)muted; (void)settable; }
const char *snd_strerror(int e) { return strerror(-e); }

int snd_pcm_open_preferred(snd_pcm_t **pcm, int *card, int *device, int mode)
{
    (void)mode;
    g_asks++;
    if (g_no_device) return -ENODEV;
    *card = 0;
    *device = 1;
    *pcm = calloc(1, sizeof(**pcm));
    return 0;
}
int snd_pcm_open_name(snd_pcm_t **pcm, const char *name, int mode)
{
    (void)mode;
    if (strcmp(name, "/dev/snd/a2dpp") || !g_headset || g_headset_refuses) return -ENOENT;
    *pcm = calloc(1, sizeof(**pcm));
    (*pcm)->headset = true;
    g_headset_opens++;
    return 0;
}
int snd_pcm_plugin_params(snd_pcm_t *pcm, snd_pcm_channel_params_t *p)
{
    int r = 0;
    if (pcm->headset) return g_headset_deaf ? -EINVAL : 0;
    pthread_mutex_lock(&g_phone);
    if (g_free > 0) { g_free--; pcm->has = true; g_opens++; }
    else { p->why_failed = SND_PCM_PARAMS_NO_CHANNEL; r = -EAGAIN; }
    pthread_mutex_unlock(&g_phone);
    return r;
}
int snd_pcm_plugin_setup(snd_pcm_t *pcm, snd_pcm_channel_setup_t *s) { (void)pcm; s->buf.block.frag_size = 3764; s->buf.block.frags = 9; return 0; }
static long long played(snd_pcm_t *pcm)
{
    long long n = pcm->going ? (a_now_us() - pcm->play0) * RATE_BYTES / 1000000 : 0;
    if (n > pcm->written) { pcm->underrun++; n = pcm->written; }
    return n;
}
int snd_pcm_plugin_prepare(snd_pcm_t *pcm, int channel) { (void)channel; pcm->written = 0; pcm->going = false; return 0; }
int snd_pcm_plugin_flush(snd_pcm_t *pcm, int channel) { (void)channel; pcm->written = 0; pcm->going = false; return 0; }
int snd_pcm_playback_go(snd_pcm_t *pcm) { pcm->play0 = a_now_us(); pcm->going = true; return 0; }
int snd_pcm_plugin_status(snd_pcm_t *pcm, snd_pcm_channel_status_t *s) { usleep(500); s->scount = (uint32_t)played(pcm); s->underrun = pcm->underrun; return 0; }
ssize_t snd_pcm_plugin_write(snd_pcm_t *pcm, const void *data, size_t bytes)
{
    const int16_t *s = data;
    if (pcm->headset && !g_headset) return -ENODEV;
    while (pcm->going && pcm->written - played(pcm) + (long long)bytes > 3764 * 9) usleep(1000);
    if (s[0] && g_nheard < 60000) {
        if (!g_nheard) g_first_us = a_now_us();
        g_last_us = a_now_us();
        g_in_headset[g_nheard] = pcm->headset;
        g_heard[g_nheard++] = s[0];
    }
    pcm->written += (long long)bytes;
    return (ssize_t)bytes;
}
int snd_pcm_close(snd_pcm_t *pcm)
{
    pthread_mutex_lock(&g_phone);
    if (pcm->has) g_free++;
    pthread_mutex_unlock(&g_phone);
    free(pcm);
    return 0;
}
int snd_pcm_get_audioman_handle(snd_pcm_t *pcm, unsigned *handle) { (void)pcm; *handle = g_own_handles ? 0 : 7; return g_own_handles ? -1 : 0; }
int snd_pcm_set_audioman_handle(snd_pcm_t *pcm, unsigned handle) { pcm->handle = handle; return 0; }
int audio_manager_get_handle(int type, int pid, bool start_suspended, unsigned *handle) { (void)type; (void)pid; (void)start_suspended; g_handles++; *handle = 100; return EOK; }
int audio_manager_free_handle(unsigned handle) { assert(handle == 100); g_handles--; return EOK; }
int audio_manager_set_handle_type(unsigned handle, int type, int output, int input) { (void)handle; (void)output; (void)input; if (type == AUDIO_TYPE_VOICE) g_voice_routes++; return EOK; }
int audio_manager_set_handle_routing_conditions(unsigned handle, int conditions) { (void)handle; (void)conditions; return EOK; }
int audiomixer_get_output_level(int o, float *l) { (void)o; *l = 50; return 0; }
int audiomixer_get_output_mute(int o, bool *m) { (void)o; *m = false; return 0; }
int audiomixer_set_output_level(int o, float l) { (void)o; (void)l; return 0; }
int audiomixer_set_output_mute(int o, bool m) { (void)o; (void)m; return 0; }
int audiomixer_request_events(int f) { (void)f; return 0; }
int audiomixer_get_domain(void) { return 1; }
int bps_event_get_domain(bps_event_t *ev) { (void)ev; return 0; }
float audiomixer_event_get_output_level(bps_event_t *ev, int o) { (void)ev; (void)o; return 0; }
bool audiomixer_event_get_output_mute(bps_event_t *ev, int o) { (void)ev; (void)o; return false; }

/* The core's mixer: `n` times ten milliseconds, numbered on. How long it was held up, in ms. */
static int g_number;
static int play(megler_audio_host *h, int n)
{
    const long long t = a_now_us();
    int16_t chunk[441 * 2];
    int i, k;
    for (i = 0; i < n; i++) {
        ++g_number;
        for (k = 0; k < 441 * 2; k++) chunk[k] = (int16_t)g_number;
        h->write(h->user, chunk, 441);
    }
    return (int)((a_now_us() - t) / 1000);
}
static void silence_ms(int ms) { usleep((useconds_t)ms * 1000); }
/* Whether what was heard from the `from`-th on is numbers one after another, up to the last played. */
static bool in_order(int from, int first_at_most)
{
    int i;
    if (g_nheard <= from || g_heard[from] > first_at_most || g_heard[g_nheard - 1] != g_number) return false;
    for (i = from + 1; i < g_nheard; i++) if (g_heard[i] != g_heard[i - 1] + 1) return false;
    return true;
}

int main(int argc, char **argv)
{
    megler_audio_host h = player_audio_host();
    const int part = argc > 1 ? atoi(argv[1]) : 0;
    int ms, n, was;

    setvbuf(stdout, NULL, _IOLBF, 0);
    CHECK(h.open(h.user, 44100));
    if (part == 2) goto where;
    puts("a channel is free");
    ms = play(&h, 100);
    silence_ms(150);
    CHECK(in_order(0, 1) && g_nheard == 100);
    CHECK(ms > 800 && ms < 1300);
    CHECK(g_opens == 1 && g_free == 1);
    play(&h, 40);
    n = h.delay(h.user);
    CHECK(n > 20000 && n < 300000);

    puts("the app plays nothing: its channel is kept a while, then free for others, and there again as it plays");
    h.rest(h.user);
    silence_ms(900);
    CHECK(g_free == 1);
    CHECK(h.delay(h.user) == -1);
    silence_ms(2000);
    CHECK(g_free == 2);
    was = g_nheard;
    n = g_number;
    play(&h, 50);
    silence_ms(150);
    CHECK(g_opens == 2 && g_free == 1 && in_order(was, n + 1) && g_nheard == was + 50);

    puts("plays again while the channel is still kept");
    h.rest(h.user);
    silence_ms(500);
    was = g_nheard;
    n = g_number;
    play(&h, 30);
    silence_ms(150);
    CHECK(g_opens == 2 && in_order(was, n + 1) && g_nheard == was + 30);

    puts("out of sight: free at once");
    g_out_of_sight = true;
    h.rest(h.user);
    silence_ms(1300);
    CHECK(g_free == 2);
    g_out_of_sight = false;

    puts("all channels taken by others: the app plays at its pace, unheard, and is heard as soon as one is free");
    g_free = 0;
    was = g_nheard;
    n = g_asks;
    ms = play(&h, 150);
    CHECK(g_nheard == was);
    CHECK(ms > 1200 && ms < 1800);
    CHECK(g_asks - n >= 3 && g_asks - n <= 8);
    CHECK(h.delay(h.user) == -1);
    g_free = 1;
    n = g_number;
    play(&h, 120);
    silence_ms(150);
    CHECK(in_order(was, n + 45) && g_free == 0);

    puts("rests with none to be had, and plays again");
    h.rest(h.user);
    silence_ms(2600);
    CHECK(g_free == 1);
    g_free = 0;
    play(&h, 40);
    h.rest(h.user);
    silence_ms(700);
    n = g_asks;
    silence_ms(900);
    CHECK(g_asks == n);                       /* (nothing plays: nothing asked for) */
    g_free = 2;
    was = g_nheard;
    n = g_number;
    play(&h, 40);
    silence_ms(150);
    CHECK(in_order(was, n + 1) && g_nheard == was + 40 && g_free == 1);

    puts("no sound service at all for a while");
    h.rest(h.user);
    silence_ms(2600);
    g_no_device = true;
    was = g_nheard;
    ms = play(&h, 60);
    CHECK(g_nheard == was && ms > 400 && ms < 900);
    g_no_device = false;
    n = g_number;
    play(&h, 80);
    silence_ms(150);
    CHECK(in_order(was, n + 45));

    puts("a call's sound goes where it went, with the new stream too");
    h.route(h.user, MEGLER_AUDIO_ROUTE_EARPIECE);
    CHECK(g_voice_routes == 1);
    h.rest(h.user);
    silence_ms(2600);
    CHECK(g_free == 2);
    play(&h, 20);
    CHECK(g_voice_routes == 2 && g_handles == 0);
    g_own_handles = true;
    h.rest(h.user);
    silence_ms(2600);
    play(&h, 20);
    CHECK(g_voice_routes == 3 && g_handles == 1);
    h.rest(h.user);
    silence_ms(2600);
    CHECK(g_handles == 0 && g_free == 2);
    h.route(h.user, MEGLER_AUDIO_ROUTE_DEFAULT);

    puts("on and off by chance");
    srand(5);
    for (n = 0; n < 40; n++) {
        const int what = rand() % 8;
        if (what == 0) g_out_of_sight = !g_out_of_sight;
        if (what == 1) { pthread_mutex_lock(&g_phone); if (g_free) g_free--; pthread_mutex_unlock(&g_phone); }
        if (what == 2) { pthread_mutex_lock(&g_phone); if (g_free < 2) g_free++; pthread_mutex_unlock(&g_phone); }
        was = g_nheard;
        play(&h, 1 + rand() % 40);
        if (g_nheard > was) { int k; for (k = was + 1; k < g_nheard; k++) if (g_heard[k] != g_heard[k - 1] + 1) break; CHECK(k == g_nheard); }
        if (rand() % 2) { h.rest(h.user); silence_ms(rand() % 1500); }
    }
    if (part == 1) goto over;
    h.rest(h.user);
    g_out_of_sight = false;
    silence_ms(2600);
    g_free = 2;

where:
    puts("a headset is connected as the app plays: the sound goes to it, and back as it goes");
    g_own_handles = false;
    player_audio_path("/dev/snd/pcmPreferredp");
    was = g_nheard;
    n = g_number;
    play(&h, 40);
    silence_ms(150);
    CHECK(in_order(was, n + 1) && !g_in_headset[g_nheard - 1]);
    {
        const int opens = g_opens;
        player_audio_path("/dev/snd/pcmPreferredp");           /* (the same again is no news) */
        play(&h, 20);
        CHECK(g_opens == opens);
    }
    g_headset = true;
    player_audio_path("/dev/snd/a2dpp");
    was = g_nheard;
    n = g_number;
    play(&h, 60);
    silence_ms(150);
    CHECK(g_headset_opens == 1 && g_in_headset[g_nheard - 1] && g_heard[g_nheard - 1] == g_number);
    CHECK(g_free == 2);                       /* (the phone's own channel is free) */
    { int k, there = 0; for (k = was; k < g_nheard; k++) there += g_in_headset[k]; CHECK(there >= 50); }
    /* (Rests, and plays again: in the headset still.) */
    h.rest(h.user);
    silence_ms(2600);
    was = g_nheard;
    play(&h, 30);
    silence_ms(150);
    CHECK(g_headset_opens == 2 && g_in_headset[was] && g_nheard == was + 30);
    /* (A call goes by the audio manager, and stays with the phone's preferred output.) */
    h.route(h.user, MEGLER_AUDIO_ROUTE_EARPIECE);
    play(&h, 40);
    silence_ms(150);
    CHECK(!g_in_headset[g_nheard - 1]);
    h.route(h.user, 0);
    play(&h, 40);
    silence_ms(150);
    CHECK(g_in_headset[g_nheard - 1]);
    g_headset = false;
    player_audio_path("/dev/snd/pcmPreferredp");
    was = g_nheard;
    play(&h, 60);
    silence_ms(150);
    CHECK(!g_in_headset[g_nheard - 1] && g_heard[g_nheard - 1] == g_number && g_nheard - was >= 45);

    puts("a headset that has gone with no word of it, and one that has no stream to give");
    g_headset = true;
    player_audio_path("/dev/snd/a2dpp");
    play(&h, 40);
    CHECK(g_in_headset[g_nheard - 1]);
    g_headset = false;
    play(&h, 120);
    silence_ms(150);
    CHECK(!g_in_headset[g_nheard - 1] && g_heard[g_nheard - 1] == g_number);
    player_audio_path("/dev/snd/pcmPreferredp");
    g_headset = g_headset_refuses = true;
    player_audio_path("/dev/snd/a2dpp");
    play(&h, 60);
    silence_ms(150);
    CHECK(!g_in_headset[g_nheard - 1] && g_heard[g_nheard - 1] == g_number);
    player_audio_path("/dev/snd/pcmPreferredp");
    play(&h, 20);
    g_headset_refuses = false;
    g_headset_deaf = true;
    player_audio_path("/dev/snd/a2dpp");
    play(&h, 60);
    silence_ms(150);
    CHECK(!g_in_headset[g_nheard - 1] && g_heard[g_nheard - 1] == g_number);
    g_headset_deaf = false;
    player_audio_path("/dev/snd/pcmPreferredp");
    play(&h, 20);
    player_audio_path("/dev/snd/a2dpp");
    play(&h, 60);
    silence_ms(150);
    CHECK(g_in_headset[g_nheard - 1]);

over:
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
