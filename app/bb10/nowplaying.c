/*
 * A Java app's media session (megler_media_session_host) as BB10's Now Playing: the player registers with the Now Playing
 * service (bps/mediaplayer.h) once the app first plays, acquires it as the phone's active player, and tells it the state
 * and what plays -- the lock screen's and the volume overlay's controls show the title, the artist, the album and its
 * picture, with play/pause, next and previous. Their buttons, a headset's included, come back as MEDIAPLAYER_COMMAND
 * events and go to the app as Android's media keys (megler_key), which its framework hands to the session. Another
 * player taking over (MEDIAPLAYER_REVOKE: the Music app, a call) pauses the app, as Android's audio focus loss does.
 *
 * The app tells the session from any of its threads; BPS's calls are the event loop's (player_nowplaying_apply, a fifth
 * of a second at most later), so the callbacks keep what they were told under a lock and return at once.
 */
#include "player.h"

#include <bps/bps.h>
#include <bps/mediaplayer.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The core's PNG writer (core/src/apk/mg_icon.c): RGBA rows in, a PNG's bytes out (calloc'd). */
unsigned char *mg_png_encode(const unsigned char *rgba, int width, int height, size_t *png_size);

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_state;                     /* Android's PlaybackState state, as told */
static long long g_actions;
static char *g_title, *g_artist, *g_album;
static unsigned char *g_art;            /* RGBA, g_art_w x g_art_h, or NULL */
static int g_art_w, g_art_h;
static unsigned g_told, g_done;         /* what was told, and what of it the service has */
static unsigned g_meta;                 /* the metadata's changes */
static char g_name[128];

/* The event loop's own. */
static bool g_events, g_registered, g_acquired, g_resend;
static int g_sent_state = -1;
static long long g_sent_actions = -1;
static unsigned g_sent_meta = ~0u;
static unsigned g_art_n;

static char *dup_or_null(const char *s)
{
    return s && s[0] ? strdup(s) : NULL;
}

static void MEGLER_CB np_state(void *user, int state, long long actions)
{
    (void)user;
    pthread_mutex_lock(&g_lock);
    if (state != g_state || actions != g_actions) {
        g_state = state;
        g_actions = actions;
        g_told++;
    }
    pthread_mutex_unlock(&g_lock);
}

static void MEGLER_CB np_metadata(void *user, const char *title, const char *artist, const char *album, const uint32_t *art, int art_w, int art_h)
{
    unsigned char *rgba = NULL;
    (void)user;
    if (art && art_w > 0 && art_h > 0 && art_w <= 256 && art_h <= 256) {
        int i;
        rgba = (unsigned char *)malloc((size_t)art_w * art_h * 4);
        for (i = 0; rgba && i < art_w * art_h; i++) {
            uint32_t p = art[i];
            rgba[i * 4] = (unsigned char)(p >> 16);
            rgba[i * 4 + 1] = (unsigned char)(p >> 8);
            rgba[i * 4 + 2] = (unsigned char)p;
            rgba[i * 4 + 3] = (unsigned char)(p >> 24);
        }
    }
    pthread_mutex_lock(&g_lock);
    free(g_title);
    free(g_artist);
    free(g_album);
    free(g_art);
    g_title = dup_or_null(title);
    g_artist = dup_or_null(artist);
    g_album = dup_or_null(album);
    g_art = rgba;
    g_art_w = rgba ? art_w : 0;
    g_art_h = rgba ? art_h : 0;
    g_meta++;
    g_told++;
    pthread_mutex_unlock(&g_lock);
}

megler_media_session_host player_nowplaying_host(const char *name)
{
    megler_media_session_host h;
    memset(&h, 0, sizeof(h));
    snprintf(g_name, sizeof(g_name), "%s", name && name[0] ? name : "Megler");
    h.state = np_state;
    h.metadata = np_metadata;
    return h;
}

/* The picture as a PNG in the app's data folder, a new name each time (the service may keep showing what it read). */
static void art_file(const unsigned char *rgba, int w, int h, char *path, size_t cap)
{
    size_t n = 0;
    unsigned char *png;
    FILE *f;
    path[0] = 0;
    if (!rgba) return;
    png = mg_png_encode(rgba, w, h, &n);
    if (!png) return;
    {
        char old[1100];
        snprintf(old, sizeof(old), "%s/nowplaying-%u.png", g_player.data_dir, g_art_n);
        if (g_art_n) remove(old);
    }
    g_art_n++;
    snprintf(path, cap, "%s/nowplaying-%u.png", g_player.data_dir, g_art_n);
    f = fopen(path, "wb");
    if (!f || fwrite(png, 1, n, f) != n) path[0] = 0;
    if (f) fclose(f);
    free(png);
}

void player_nowplaying_apply(void)
{
    int state;
    long long actions;
    char *title = NULL, *artist = NULL, *album = NULL;
    unsigned char *art = NULL;
    int art_w = 0, art_h = 0, ms;
    unsigned told, meta;
    if (g_done == g_told && !g_resend) return;
    pthread_mutex_lock(&g_lock);
    told = g_told;
    state = g_state;
    actions = g_actions;
    meta = g_meta;
    title = g_title ? strdup(g_title) : NULL;
    artist = g_artist ? strdup(g_artist) : NULL;
    album = g_album ? strdup(g_album) : NULL;
    if (g_art) {
        art = (unsigned char *)malloc((size_t)g_art_w * g_art_h * 4);
        if (art) memcpy(art, g_art, (size_t)g_art_w * g_art_h * 4);
        art_w = g_art_w;
        art_h = g_art_h;
    }
    pthread_mutex_unlock(&g_lock);
    g_done = told;
    if (g_resend) g_sent_meta = ~0u;
    g_resend = false;

    /* Android's STATE_PLAYING 3, and what comes before it: buffering 6, connecting 8, skipping 9-11. */
    ms = state == 3 || state == 6 || state == 8 || (state >= 9 && state <= 11) ? MEDIA_STATE_PLAYING
         : state == 2 ? MEDIA_STATE_PAUSED : MEDIA_STATE_STOPPED;
    if (!g_registered && ms == MEDIA_STATE_PLAYING) {
        if (!g_events) g_events = mediaplayer_request_events(0) == BPS_SUCCESS;
        g_registered = mediaplayer_register(g_name, MEDIA_PRIORITY_LOW, MEDIA_AUDIO_TYPE_GENERAL, MEDIA_VOLUME_OVERLAY_FANCY, NULL) == BPS_SUCCESS;
        player_log("now playing: registered as \"%s\"%s", g_name, g_registered ? "" : " -- refused");
    }
    if (g_registered) {
        if (ms == MEDIA_STATE_PLAYING && !g_acquired) {
            g_acquired = mediaplayer_acquire(NULL) == BPS_SUCCESS;
            player_log("now playing: the phone's active player%s", g_acquired ? "" : " -- refused");
        }
        {
            mediaplayer_metadata_t *md = NULL;
            if ((meta != g_sent_meta || actions != g_sent_actions) && mediaplayer_metadata_create(&md) == BPS_SUCCESS && md) {
                char path[1100];
                art_file(art, art_w, art_h, path, sizeof(path));
                if (title) mediaplayer_metadata_set_track(md, title);
                if (artist) mediaplayer_metadata_set_artist(md, artist);
                if (album) mediaplayer_metadata_set_album(md, album);
                if (path[0]) {
                    char url[1200];
                    snprintf(url, sizeof(url), "file://%s", path);
                    mediaplayer_metadata_set_album_artwork(md, url);
                }
                /* (Android's ACTION_SKIP_TO_NEXT 32, ACTION_SKIP_TO_PREVIOUS 16.) */
                mediaplayer_metadata_set_next_enabled(md, (actions & 32) != 0);
                mediaplayer_metadata_set_previous_enabled(md, (actions & 16) != 0);
                mediaplayer_set_metadata(md);
                mediaplayer_metadata_destroy(&md);
            }
            if (ms != g_sent_state) {
                mediaplayer_set_state(ms);
                player_log("now playing: %s (\"%s\" by %s)", ms == MEDIA_STATE_PLAYING ? "playing" : ms == MEDIA_STATE_PAUSED ? "paused" : "stopped",
                           title ? title : "", artist ? artist : "?");
            }
            g_sent_state = ms;
            g_sent_actions = actions;
            g_sent_meta = meta;
        }
        /* (Android's state 0: the session released or made inactive -- the phone's player is let go.) */
        if (state == 0 && g_acquired) {
            mediaplayer_release(NULL);
            g_acquired = false;
            player_log("now playing: let go");
        }
    }
    free(title);
    free(artist);
    free(album);
    free(art);
}

bool player_nowplaying_has(void) { return g_acquired; }

static void media_key(int key)
{
    megler_key(key, true);
    megler_key(key, false);
}

bool player_nowplaying_event(bps_event_t *ev)
{
    int code;
    if (!g_events || bps_event_get_domain(ev) != mediaplayer_get_domain()) return false;
    code = (int)bps_event_get_code(ev);
    if (code == MEDIAPLAYER_COMMAND) {
        int c = mediaplayer_event_get_command(ev), key = 0;
        /* Android's KEYCODE_MEDIA_*: play 126, pause 127, stop 86, next 87, previous 88, rewind 89, fast forward 90. */
        switch (c) {
        case MEDIA_COMMAND_PLAY: key = 126; break;
        case MEDIA_COMMAND_PAUSE: key = 127; break;
        case MEDIA_COMMAND_STOP: key = 86; break;
        case MEDIA_COMMAND_NEXT_TRACK: key = 87; break;
        case MEDIA_COMMAND_PREVIOUS_TRACK: key = 88; break;
        case MEDIA_COMMAND_REWIND: key = 89; break;
        case MEDIA_COMMAND_FAST_FORWARD: key = 90; break;
        default: break;
        }
        player_log("now playing: the command %d -> the media key %d", c, key);
        if (key) media_key(key);
        if (c == MEDIA_COMMAND_SEND_DATA) g_resend = true;   /* (a controller shown: the volume overlay asks what plays) */
    } else if (code == MEDIAPLAYER_REVOKE) {
        /* Another player is the active one now: paused, as Android's app is on losing the audio focus. */
        player_log("now playing: another player took over: the app paused");
        g_acquired = false;
        media_key(127);
    } else {
        player_log("now playing: the service's answer %d", code);
    }
    return true;
}
