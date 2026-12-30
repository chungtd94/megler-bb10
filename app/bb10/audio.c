/*
 * Sound (megler_audio_host) through QSA, BlackBerry 10's audio: the core's mix, 16-bit stereo at `rate`, written into the
 * preferred playback device's stream; a write waits until little enough is ahead of what is heard (a_write), which paces the
 * core's mixer as the contract asks.
 */
#include "player.h"
#include "qsa.h"

#include <errno.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <sys/asoundlib.h>
#include <sys/stat.h>
#include <audio/audio_manager_device.h>
#include <audio/audio_manager_routing.h>
#include <bps/audiomixer.h>

static snd_pcm_t *g_pcm;                 /* NULL: the output has no stream just now; made and closed by its thread alone, under g_route_lock */
static int g_rate;                       /* the stream's, for the 10 s line */

/*
 * The phone has a few channels for all that sounds at once, and who holds one holds it until the stream is closed. When all were held -- a Passport with some
 * apps of Android's open, each of which had once played something -- the next app's stream was refused (EAGAIN, no channel), and as that was asked once, the app was
 * silent for as long as it ran: Facebook Lite and TikTok Lite, whose user turned the volume up and up (2026-12-28). So a stream is asked for until there is one,
 * what the app plays meanwhile going by at the pace it would be heard at; and an output that has rested for ten seconds, or rests out of sight, closes its own.
 */
#ifndef AUDIO_KEPT_S
#define AUDIO_KEPT_S 10
#endif
#ifndef AUDIO_AGAIN_MS
#define AUDIO_AGAIN_MS 1000
#endif

/*
 * Which device: the one whose path BPS says with each change of where the sound goes (devices.c, route_told). The preferred one is the phone's own -- its speaker, what is in the jack --, and
 * a Bluetooth headset is a device of its own, /dev/snd/a2dpp, which nobody else takes the sound to: with the preferred alone the phone's own music was heard in the headset and an app's
 * from the phone (a user's Passport with earphones, 2026-12-29). A call's sound (route, below) goes by the audio manager and stays with the preferred.
 */
#define PREFERRED "/dev/snd/pcmPreferredp"
static char g_path[128];                 /* under g_route_lock; "": not said yet */
static volatile int g_path_turn;         /* another number with each change of it */
static volatile bool g_path_named;       /* it is not the preferred one */
static int g_open_turn;                  /* the turn the stream there is was made at, and whether it was asked for by that path */
static bool g_open_named;


/*
 * A call's sound (megler_audio_host.route: AudioManager's MODE_IN_COMMUNICATION, setSpeakerphoneOn): the stream's audio
 * manager handle made a voice stream, which BB10 routes to the earpiece -- or the headset, where one is in -- or kept on
 * the loudspeaker; back to a media stream after. Nothing is asked of the audio manager until an app asks for a route.
 */
static pthread_mutex_t g_route_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_route;
static int g_route_done;
static unsigned g_audioman;
static bool g_audioman_own;              /* got here, not the stream's: freed with it */

static void route_apply(void)
{
    int route, r;
    pthread_mutex_lock(&g_route_lock);
    route = g_route;
    if (!g_pcm || route == g_route_done) {
        pthread_mutex_unlock(&g_route_lock);
        return;
    }
    if (!g_audioman && snd_pcm_get_audioman_handle(g_pcm, &g_audioman) != 0) g_audioman = 0;
    if (!g_audioman && audio_manager_get_handle(AUDIO_TYPE_MULTIMEDIA, 0, false, &g_audioman) == EOK) {
        snd_pcm_set_audioman_handle(g_pcm, g_audioman);
        g_audioman_own = true;
    }
    if (!g_audioman) {
        pthread_mutex_unlock(&g_route_lock);
        player_log("audio: no audio manager handle: the call's sound stays where it goes");
        g_route_done = route;
        return;
    }
    if (route == MEGLER_AUDIO_ROUTE_EARPIECE)
        r = audio_manager_set_handle_type(g_audioman, AUDIO_TYPE_VOICE, AUDIO_DEVICE_DEFAULT, AUDIO_DEVICE_UNCHANGED);
    else if (route == MEGLER_AUDIO_ROUTE_SPEAKER)
        r = audio_manager_set_handle_type(g_audioman, AUDIO_TYPE_VOICE, AUDIO_DEVICE_SPEAKER, AUDIO_DEVICE_UNCHANGED);
    else
        r = audio_manager_set_handle_type(g_audioman, AUDIO_TYPE_MULTIMEDIA, AUDIO_DEVICE_DEFAULT, AUDIO_DEVICE_UNCHANGED);
    if (route == MEGLER_AUDIO_ROUTE_SPEAKER)
        audio_manager_set_handle_routing_conditions(g_audioman, SETTINGS_RESET_ON_DEVICE_CONNECTION);
    g_route_done = route;
    pthread_mutex_unlock(&g_route_lock);
    player_log("audio: the call's sound to %s (%d)", route == MEGLER_AUDIO_ROUTE_EARPIECE ? "the earpiece" : route == MEGLER_AUDIO_ROUTE_SPEAKER ? "the loudspeaker" : "where media goes", r);
}

/* Where the sound goes from now on; the output's thread makes its stream anew for it. */
void player_audio_path(const char *path)
{
    pthread_mutex_lock(&g_route_lock);
    if (path && path[0] && strcmp(g_path, path)) {
        /* (The first word, that it is the preferred one, is no change.) */
        const bool named = strcmp(path, PREFERRED) != 0;
        if (g_path[0] || named) g_path_turn++;
        snprintf(g_path, sizeof(g_path), "%s", path);
        g_path_named = named;
    }
    pthread_mutex_unlock(&g_route_lock);
}

static void MEGLER_CB a_route(void *user, int route)
{
    (void)user;
    pthread_mutex_lock(&g_route_lock);
    g_route = route;
    pthread_mutex_unlock(&g_route_lock);
    route_apply();
}

/*
 * The stream is fed by a thread of its own (out_main), which takes from the core's mixer what it has mixed (a_write: g_slots) and does nothing else: it waits by the
 * clock and writes, and where the mixer is late writes ten milliseconds of silence, so that the stream's queue is never empty. For QSA has two ways to go on, and it was
 * by chance which: evenly, or with the queue running empty every 128 ms and the writer standing still for all of it, for as long as the stream lives. Begun at
 * the first data and left to QSA's own blocking it was the second in three starts of four, and always once the queue had run dry; the even ones were heard 175 ms after
 * they were written. (probe/qsastart.c, on a BlackBerry Leap. "The sound stutters", one day, and "just now it is nearly perfect", another.) So:
 *
 *   - it begins when it is told to (SND_PCM_START_GO), with three fragments in its queue: 6 starts of 6 even;
 *   - what is ahead of what is heard is known by the clock, not asked for: a question to the phone's sound service takes up to 80 ms with a busy app -- the kernel
 *     copies it out of the app's memory, whose lock is held by whoever waits for a page --, while a write goes by memory that is shared. (Asked at each write, TikTok
 *     Lite's sound came to a third of what it should be.) What the service itself says of it sets the clock right every ten seconds, asked for by another thread
 *     (check_main), which may wait;
 *   - a stream that has run dry all the same -- the whole process stood still, as while it is copied (fork) -- is begun anew;
 *   - an output whose count does not go by the clock -- one that takes the sound by the lot, as a Bluetooth headset may (none was at hand) -- is left to QSA: its queue is
 *     kept full, and the write waits there (g_plain; the flag audio-plain has it so from the start).
 *
 * Two fragments of what is ahead are the hardware's already (of 21 ms), and with less than one more the queue has none whole for its next turn.
 */
#define CHUNK_BYTES 1764                     /* the core's: 10 ms of 44100 Hz stereo */
#define SLOTS 16
static struct {
    uint8_t data[CHUNK_BYTES];
    int bytes;
} g_slots[SLOTS];
static volatile unsigned g_put, g_got;       /* how many the mixer has put there, and the thread has taken */
static volatile int g_deep = 3;              /* so many may wait: more once the mixer was late, eight at the most */
static pthread_mutex_t g_slots_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_slots_moved = PTHREAD_COND_INITIALIZER;
static volatile int g_rest_asked, g_resting = 1;

static int g_frag = 3764, g_frag_us = 21340; /* the queue's fragments: in the app's bytes, and how long one lasts */
static volatile long long g_out;             /* bytes written since the stream was made ready */
static volatile long long g_play0;           /* when the first of them was heard, or will be */
static volatile int g_going;                 /* told to go: which time it is (0: not yet) */
static int g_goes;
static volatile int g_short_seen;            /* the queue was short again and again, by the service's count */
static volatile long long g_fixed;           /* by how much the clock was wrong, for the thread to take over */
static volatile int g_plain;                 /* the clock says nothing of this output: it is written to as it takes it, until it has rested */
static int g_frags = 8;

static long long a_now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

/* What was written and is not heard yet, in microseconds. */
static int stream_ahead(long long now) { return (int)(g_out * 1000000 / (g_rate * 4) - (now - g_play0)); }

/*
 * What went to the speaker, said every 10 s while sound is written: how much, how often the mixer was late (silence in its place) and the stream ran dry, and how much was
 * ahead of what is heard. With the app behind others or the screen off too: whether its sound goes on.
 */
static struct { long long bytes, at; int late, dry, least, most; } g_said;
static int g_dry_said;

static void a_said(long long now)
{
    if (!g_said.at) g_said.at = now;
    if (now - g_said.at < 10000000) return;
    player_log("audio: 10 s: %.1f s of sound written, the mixer late %d times, the stream dry %d times; %d to %d ms ahead of what is heard, and %d more from the mixer",
               (double)g_said.bytes / (g_rate * 4), g_said.late, g_said.dry, g_said.least / 1000, g_said.most / 1000, g_deep * 10);
    memset(&g_said, 0, sizeof(g_said));
    g_said.at = now;
}

static void stream_ready(void)
{
    snd_pcm_plugin_prepare(g_pcm, SND_PCM_CHANNEL_PLAYBACK);
    g_going = 0;
    g_out = 0;
    g_fixed = 0;
    g_short_seen = 0;
}

static int g_lost;                           /* so many pieces in a row were taken by nobody */
static bool out_write(const uint8_t *data, int bytes)
{
    int done = 0, tries = 0;
    while (done < bytes) {
        const ssize_t w = qsa_write(g_pcm, data + done, (size_t)(bytes - done));
        if (w <= 0) {
            /* (Refused: the stream was stopped, by another output taken in its place for one. Made ready again; or as if it were heard.) */
            if (++tries > 3) {
                g_lost++;
                usleep((useconds_t)((long long)(bytes - done) * 1000000 / (g_rate * 4)));
                return false;
            }
            snd_pcm_plugin_flush(g_pcm, SND_PCM_CHANNEL_PLAYBACK);
            stream_ready();
            continue;
        }
        done += (int)w;
        g_out += w;
    }
    g_said.bytes += bytes;
    g_lost = 0;
    if (!g_going && g_out >= 3 * g_frag) {
        snd_pcm_playback_go(g_pcm);
        /* (The hardware takes two of the three at once: more is written without waiting, by this. check_main sets it right.) */
        g_play0 = a_now_us();
        __sync_synchronize();
        g_going = ++g_goes;
    }
    return true;
}

static void slot_taken(void)
{
    __sync_synchronize();
    g_got++;
    pthread_mutex_lock(&g_slots_lock);
    pthread_cond_broadcast(&g_slots_moved);
    pthread_mutex_unlock(&g_slots_lock);
}

static int plain_asked(void)
{
    struct stat st;
    return stat("/accounts/1000/shared/misc/megler/flags/audio-plain", &st) == 0;
}

static void go_plain(const char *why)
{
    if (__sync_lock_test_and_set(&g_plain, 1)) return;
    player_log("audio: %s: it is written to as it takes the sound", why);
}

/* The output's stream made, ready to be written to. False: the phone has none to give, or no channel free. */
static bool stream_open(void)
{
    static int refused, said = -1;
    static long long since;
    snd_pcm_channel_params_t p;
    snd_pcm_channel_setup_t setup;
    snd_pcm_t *pcm = NULL;
    char path[sizeof(g_path)];
    int card = 0, device = 0, r = -1, turn;
    bool named, asked;
    const long long begun = a_now_us();
    pthread_mutex_lock(&g_route_lock);
    snprintf(path, sizeof(path), "%s", g_path);
    turn = g_path_turn;
    asked = named = g_path_named && !g_route;
    pthread_mutex_unlock(&g_route_lock);
    for (;;) {
        memset(&p, 0, sizeof(p));
        r = named ? snd_pcm_open_name(&pcm, path, SND_PCM_OPEN_PLAYBACK) : snd_pcm_open_preferred(&pcm, &card, &device, SND_PCM_OPEN_PLAYBACK);
        if (r >= 0) {
            p.channel = SND_PCM_CHANNEL_PLAYBACK;
            p.mode = SND_PCM_MODE_BLOCK;
            p.start_mode = SND_PCM_START_GO;
            p.stop_mode = SND_PCM_STOP_ROLLOVER;
            p.format.interleave = 1;
            p.format.format = SND_PCM_SFMT_S16_LE;
            p.format.rate = g_rate;
            p.format.voices = 2;
            /* (Fragments of 10 ms asked for; it gives 21 of them, the hardware's. More of them than are kept filled: the writer is never to wait for one.) */
            p.buf.block.frag_size = g_rate / 100 * 4;
            p.buf.block.frags_min = 1;
            p.buf.block.frags_max = 8;
            if ((r = snd_pcm_plugin_params(pcm, &p)) < 0) snd_pcm_close(pcm);
        }
        if (r >= 0 || !named) break;
        /* (A device that is not opened, has no channel left or takes no such sound: better heard from the phone than not at all.) */
        if (said != turn) player_log("audio: %s, where the phone's sound goes, has no stream for the app's (%s, why %u): the phone's own output has it", path, snd_strerror(r), p.why_failed);
        said = turn;
        named = false;
    }
    if (r < 0) {
        if (!refused++) {
            since = begun;
            player_log("audio: the phone gives the app's sound no stream now (%s, why %u%s): asked for until it does, what is played meanwhile is not heard", snd_strerror(r), p.why_failed,
                       p.why_failed == SND_PCM_PARAMS_NO_CHANNEL ? ", all its channels are taken" : "");
        }
        return false;
    }
    memset(&setup, 0, sizeof(setup));
    setup.channel = SND_PCM_CHANNEL_PLAYBACK;
    snd_pcm_plugin_setup(pcm, &setup);
    g_frag = setup.buf.block.frag_size > 0 ? (int)setup.buf.block.frag_size : g_rate / 100 * 4;
    g_frags = setup.buf.block.frags > 0 ? (int)setup.buf.block.frags : 8;
    g_frag_us = (int)((long long)g_frag * 1000000 / (g_rate * 4));
    pthread_mutex_lock(&g_route_lock);
    g_pcm = pcm;
    g_open_turn = turn;
    g_open_named = asked;
    pthread_mutex_unlock(&g_route_lock);
    stream_ready();
    r = (int)((a_now_us() - begun) / 1000);
    if (named && (said != turn || refused || r > 100))
        player_log("audio: %s, %d Hz stereo, %d fragments of %d bytes (%d ms), made in %d ms", path, g_rate, g_frags, g_frag, g_frag_us / 1000, r);
    else if (!named && (said != turn || refused || r > 100))
        player_log("audio: QSA card %d device %d, %d Hz stereo, %d fragments of %d bytes (%d ms), made in %d ms", card, device, g_rate, g_frags, g_frag, g_frag_us / 1000, r);
    if (refused) player_log("audio: the phone gives a stream again, after %.1f s and %d times it was asked", (double)(a_now_us() - since) / 1e6, refused);
    said = turn;
    refused = 0;
    route_apply();
    return true;
}

/* Whether the stream there is goes where the sound does no more: another device, or a call began or ended with one that has a path of its own. */
static bool stream_elsewhere(void) { return g_path_turn != g_open_turn || g_open_named != (g_path_named && !g_route); }

/* The stream closed, and its channel free for another app. */
static void stream_close(void)
{
    pthread_mutex_lock(&g_route_lock);
    if (g_pcm) snd_pcm_close(g_pcm);
    g_pcm = NULL;
    if (g_audioman && g_audioman_own) audio_manager_free_handle(g_audioman);
    g_audioman = 0;
    g_audioman_own = false;
    g_route_done = 0;
    pthread_mutex_unlock(&g_route_lock);
}

/* Nothing plays: nothing for the phone's mixer and its codec to do, until something does (megler_audio_host.rest); nor is a channel kept for long. */
static void rest(void)
{
    int waited = 0;
    if (g_pcm) snd_pcm_plugin_flush(g_pcm, SND_PCM_CHANNEL_PLAYBACK);
    g_going = 0;
    g_resting = 1;
    pthread_mutex_lock(&g_slots_lock);
    while (g_put == g_got) {
        struct timespec t;
        if (!g_pcm) {
            pthread_cond_wait(&g_slots_moved, &g_slots_lock);
            continue;
        }
        clock_gettime(CLOCK_REALTIME, &t);
        t.tv_sec++;
        if (pthread_cond_timedwait(&g_slots_moved, &g_slots_lock, &t) != ETIMEDOUT || g_put != g_got) continue;
        if (++waited < AUDIO_KEPT_S && !player_is_hidden()) continue;
        pthread_mutex_unlock(&g_slots_lock);
        stream_close();
        pthread_mutex_lock(&g_slots_lock);
    }
    g_rest_asked = 0;
    pthread_mutex_unlock(&g_slots_lock);
    if (g_pcm) stream_ready();
    g_plain = plain_asked();
    g_resting = 0;
    memset(&g_said, 0, sizeof(g_said));
}

static void *out_main(void *arg)
{
    static const uint8_t silence[CHUNK_BYTES];
    int ahead = 0, low = 0, dry = 0;
    long long late_at = 0, waits_since = 0, anew[6] = { 0 }, ask_at = 0, unheard_to = 0;
    unsigned anews = 0;
    (void)arg;
    pthread_setname_np(pthread_self(), "audio out");
    for (;;) {
        long long now = a_now_us();
        const bool any = g_put != g_got;
        int left;
        if (!any && g_rest_asked) {
            rest();
            waits_since = 0;
            ask_at = 0;
            continue;
        }
        if (g_pcm && (g_lost > 20 || stream_elsewhere())) {
            /* (Or its device has gone with no word of it: a headset switched off.) */
            player_log("audio: the output's stream is made anew: %s", g_lost > 20 ? "nothing takes the sound" : "the sound goes elsewhere now");
            snd_pcm_plugin_flush(g_pcm, SND_PCM_CHANNEL_PLAYBACK);
            stream_close();
            g_going = 0;
            g_lost = 0;
            g_plain = plain_asked();
            ask_at = 0;
            continue;
        }
        if (!g_pcm) {
            /* No stream (yet): asked for, and what the mixer gives until there is one goes by. */
            if (now >= ask_at) {
                if (stream_open()) {
                    ahead = 9 * g_frag_us / 2, low = 7 * g_frag_us / 2, dry = 5 * g_frag_us / 2;
                    waits_since = 0;
                    unheard_to = 0;
                    continue;
                }
                now = a_now_us();
                ask_at = now + AUDIO_AGAIN_MS * 1000;
            }
            if (!any) {
                usleep(2000);
                continue;
            }
            if (unheard_to < now - 50000) unheard_to = now;
            unheard_to += (long long)g_slots[g_got % SLOTS].bytes * 1000000 / (g_rate * 4);
            slot_taken();
            if (unheard_to > now) usleep((useconds_t)(unheard_to - now));
            continue;
        }
        if (!g_going) {
            /* Before it begins: what there is, and silence where no more comes at once. */
            if (any) {
                out_write(g_slots[g_got % SLOTS].data, g_slots[g_got % SLOTS].bytes);
                slot_taken();
                waits_since = 0;
            } else if (!g_out || (waits_since && now - waits_since < 10000)) {
                usleep(1000);
            } else if (!waits_since) {
                waits_since = now;
            } else {
                out_write(silence, sizeof(silence));
            }
            continue;
        }
        if (g_plain) {
            if (any) {
                out_write(g_slots[g_got % SLOTS].data, g_slots[g_got % SLOTS].bytes);
                slot_taken();
                a_said(now);
            } else {
                usleep(2000);
            }
            continue;
        }
        if (g_fixed) g_play0 += __sync_lock_test_and_set(&g_fixed, 0);
        left = stream_ahead(now);
        if (left < dry || g_short_seen) {
            snd_pcm_plugin_flush(g_pcm, SND_PCM_CHANNEL_PLAYBACK);
            if (g_dry_said < 12) {
                g_dry_said++;
                player_log("audio: the output's stream %s (%d ms ahead of what is heard): begun anew", g_short_seen ? "was short again and again" : "ran dry", left / 1000);
            }
            stream_ready();
            g_said.dry++;
            waits_since = 0;
            if (anew[anews % 6] && now - anew[anews % 6] < 10000000) go_plain("the output's stream was begun anew seven times in ten seconds");
            anew[anews++ % 6] = now;
            continue;
        }
        if (!g_said.most || left < g_said.least) g_said.least = left;
        if (any && left > ahead) {
            usleep((useconds_t)(left - ahead));
            continue;
        }
        if (!any && left > low) {
            usleep((useconds_t)(left - low < 3000 ? left - low : 3000));
            continue;
        }
        if (any) {
            out_write(g_slots[g_got % SLOTS].data, g_slots[g_got % SLOTS].bytes);
            slot_taken();
        } else {
            /* The mixer is late: silence for as long as that, and more may wait from now on. */
            out_write(silence, sizeof(silence));
            g_said.late++;
            if (now - late_at > 200000 && g_deep < SLOTS / 2) g_deep++;
            late_at = now;
        }
        if (g_deep > 3 && late_at && now - late_at > 300000000) {
            g_deep--;
            late_at = now;
        }
        now = a_now_us();
        if (stream_ahead(now) > g_said.most) g_said.most = stream_ahead(now);
        a_said(now);
    }
    return NULL;
}

/* The clock set right by what the phone's sound service says was played, a moment after each beginning and every ten seconds; and whether its queue was short meanwhile. */
static void *check_main(void *arg)
{
    int seen = 0, was = 0, wild = 0;
    long long next = 0;
    (void)arg;
    pthread_setname_np(pthread_self(), "audio clock");
    for (;;) {
        const int going = g_going;
        long long before, now;
        snd_pcm_channel_status_t st;
        usleep(g_resting ? 500000 : 100000);
        if (!going || going != g_going || g_plain) continue;
        now = a_now_us();
        if (going != seen) {
            if (now < g_play0 + 150000) continue;
            seen = going;
            was = wild = -1;
        } else if (now < next) {
            continue;
        }
        memset(&st, 0, sizeof(st));
        st.channel = SND_PCM_CHANNEL_PLAYBACK;
        {
            long long out;
            int r = -1;
            /* (The stream is closed as the output rests, by another thread.) */
            pthread_mutex_lock(&g_route_lock);
            before = a_now_us();
            out = g_out;
            if (g_pcm && going == g_going) r = snd_pcm_plugin_status(g_pcm, &st);
            pthread_mutex_unlock(&g_route_lock);
            now = a_now_us();
            next = now + 10000000;
            if (r != 0 || going != g_going) continue;
            /* (An answer that took long says nothing of when it was true, nor one in whose time more was written: asked again soon.) */
            if (now - before > 3000 || out != g_out) next = now + 400000;
            else {
                const int left = (int)((long long)(int32_t)((uint32_t)out - st.scount) * 1000000 / (g_rate * 4)), by_clock = stream_ahead(before + (now - before) / 2);
                const int off = left - by_clock;
                /* (It counts in steps of some milliseconds: a part of the difference each time, all of it where it is large.) */
                if (left > 0 && left < 1000000) {
                    g_fixed = off > 6000 || off < -6000 ? off : off / 4;
                    /* (The first sets it at all; after it there is only what the two clocks drift apart, and what a new way for the sound to go adds, once.) */
                    if (wild >= 0 && (off > 25000 || off < -25000)) {
                        next = now + 400000;
                        if (++wild >= 3) go_plain("the output's count does not go by the clock");
                    } else {
                        if (wild < 0) next = now + 400000;
                        wild = 0;
                    }
                }
            }
        }
        if (was >= 0 && st.underrun - was > 1) g_short_seen = 1;
        was = st.underrun;
    }
    return NULL;
}

/* The output's thread begun, which has the stream made: the thread that plays the app's first sound does not wait for the phone's sound service. */
static bool g_begun;
static bool MEGLER_CB a_open(void *user, int rate)
{
    pthread_attr_t attr;
    struct sched_param sp;
    pthread_t t;
    int r;
    (void)user;
    g_rate = rate;
    g_plain = plain_asked();
    g_resting = 0;
    /* (Above the app's threads and the core's mixer: it has a tenth of a millisecond to do in ten, and all that is heard hangs on it.) */
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 64 << 10);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attr, SCHED_RR);
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = 20;
    pthread_attr_setschedparam(&attr, &sp);
    if (pthread_create(&t, &attr, out_main, NULL) != 0) {
        pthread_attr_setinheritsched(&attr, PTHREAD_INHERIT_SCHED);
        r = pthread_create(&t, &attr, out_main, NULL);
        player_log("audio: the output's thread has no priority of its own%s", r ? ", nor is there one: the app runs silent" : "");
        if (r) {
            pthread_attr_destroy(&attr);
            return false;
        }
    }
    sp.sched_priority = 10;
    pthread_attr_setschedparam(&attr, &sp);
    if (pthread_create(&t, &attr, check_main, NULL) != 0) player_log("audio: the output's clock is not looked after");
    pthread_attr_destroy(&attr);
    g_begun = true;
    return true;
}

/* The app plays nothing (megler_audio_host.rest): what is written meanwhile was silence. */
static long long g_rest_at;
static void MEGLER_CB a_rest(void *user)
{
    (void)user;
    if (!g_begun) return;
    g_rest_at = a_now_us();
    g_rest_asked = 1;
    player_log("audio: the app plays nothing: the phone's output rests");
}

/* The mixer's ten milliseconds: put where the output's thread takes them, once few enough wait there. */
static void MEGLER_CB a_write(void *user, const int16_t *samples, int frames)
{
    const uint8_t *p = (const uint8_t *)samples;
    int bytes = frames * 4;
    bool again = false;
    (void)user;
    if (!g_begun) return;
    if (g_rest_at) {
        player_log("audio: the app plays again, after %.1f s of the output's rest", (double)(a_now_us() - g_rest_at) / 1e6);
        g_rest_at = 0;
        /* (Not to rest any more where it has not begun to; and where it has, or is about to, to be woken.) */
        g_rest_asked = 0;
        again = true;
    }
    while (bytes > 0) {
        const int n = bytes < CHUNK_BYTES ? bytes : CHUNK_BYTES;
        if (g_put - g_got >= (unsigned)g_deep) {
            pthread_mutex_lock(&g_slots_lock);
            while (g_put - g_got >= (unsigned)g_deep) pthread_cond_wait(&g_slots_moved, &g_slots_lock);
            pthread_mutex_unlock(&g_slots_lock);
        }
        memcpy(g_slots[g_put % SLOTS].data, p, (size_t)n);
        g_slots[g_put % SLOTS].bytes = n;
        __sync_synchronize();
        g_put++;
        if (again) {
            pthread_mutex_lock(&g_slots_lock);
            pthread_cond_broadcast(&g_slots_moved);
            pthread_mutex_unlock(&g_slots_lock);
        }
        p += n;
        bytes -= n;
    }
}

/*
 * How long until what was written last is heard (megler_audio_host.delay), by which an app that shows a film keeps its pictures to the sound: what waits for the
 * output's thread, and what is ahead in the stream. A Bluetooth headset's own part nobody says. -1: the stream does not run yet.
 */
static int MEGLER_CB a_delay(void *user)
{
    (void)user;
    return g_pcm && g_going && !g_rest_asked ? (int)(g_put - g_got) * 10000 + (g_plain ? g_frags * g_frag_us : stream_ahead(a_now_us())) : -1;
}

/*
 * The phone's volume, which is Android's media volume (megler_set_media_volume; megler_audio_host.volume): followed as BPS's
 * audio mixer tells it -- the volume keys, a video player's swipe, Android's Settings' slider are one volume --, 0 to 100 of
 * the output the sound goes to. Setting it needs the BAR's permission set_audio_volume (tool.c). On the main loop; an app
 * sets it from its own threads (a_volume).
 */
static pthread_mutex_t g_volume_lock = PTHREAD_MUTEX_INITIALIZER;
static float g_volume_want = -1;
static int g_mute_want = -1;
static bool g_volume_asked, g_volume_set = true;

static bool MEGLER_CB a_volume(void *user, float level, int mute)
{
    (void)user;
    pthread_mutex_lock(&g_volume_lock);
    g_volume_want = level < 0 ? 0 : level > 1 ? 1 : level;
    if (mute >= 0) g_mute_want = mute;
    pthread_mutex_unlock(&g_volume_lock);
    player_wake();
    return true;
}

static void volume_read(void)
{
    float level = -1;
    bool muted = false;
    if (audiomixer_get_output_level(AUDIOMIXER_OUTPUT_DEFAULT, &level) != BPS_SUCCESS || level < 0) return;
    audiomixer_get_output_mute(AUDIOMIXER_OUTPUT_DEFAULT, &muted);
    megler_set_media_volume(level > 100 ? 1 : level / 100, muted, g_volume_set);
}

void player_volume_apply(void)
{
    float want;
    int mute;
    if (!g_volume_asked) {
        g_volume_asked = true;
        if (audiomixer_request_events(0) != BPS_SUCCESS) player_log("audio: the phone's volume is not told");
        volume_read();
    }
    pthread_mutex_lock(&g_volume_lock);
    want = g_volume_want;
    mute = g_mute_want;
    g_volume_want = -1;
    g_mute_want = -1;
    pthread_mutex_unlock(&g_volume_lock);
    if (want < 0 && mute < 0) return;
    if ((want >= 0 && audiomixer_set_output_level(AUDIOMIXER_OUTPUT_DEFAULT, want * 100) != BPS_SUCCESS) ||
        (mute >= 0 && audiomixer_set_output_mute(AUDIOMIXER_OUTPUT_DEFAULT, mute != 0) != BPS_SUCCESS)) {
        player_log("audio: the phone's volume could not be set (errno %d): from now on an app's is its own", errno);
        g_volume_set = false;
        volume_read();
    }
}

bool player_volume_event(bps_event_t *ev)
{
    float level;
    if (!g_volume_asked || bps_event_get_domain(ev) != audiomixer_get_domain()) return false;
    level = audiomixer_event_get_output_level(ev, AUDIOMIXER_OUTPUT_DEFAULT);
    if (level >= 0) megler_set_media_volume(level > 100 ? 1 : level / 100, audiomixer_event_get_output_mute(ev, AUDIOMIXER_OUTPUT_DEFAULT), g_volume_set);
    return true;
}

megler_audio_host player_audio_host(void)
{
    megler_audio_host h;
    memset(&h, 0, sizeof(h));
    h.open = a_open;
    h.write = a_write;
    h.route = a_route;
    h.volume = a_volume;
    h.delay = a_delay;
    h.rest = a_rest;
    return h;
}
