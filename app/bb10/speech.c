/*
 * Megler on BlackBerry 10: the phone's speech synthesis for a Java app's TextToSpeech (megler_speech_host, megler.Speech),
 * as the W10M shell's player/SpeechHost.cpp gives it Windows' voices. BlackBerry 10 has no speech synthesis an app may
 * use, so the player carries one: eSpeak NG (GPL-3.0, tools/build-espeak-qnx.sh), its data in the Android root
 * (espeak-ng-data, tools/bb10-android-root.sh).
 *
 *   voices  eSpeak NG's voices, each by its identifier ("zle/ru"), its name, its language as BCP 47 ("ru", "en-US");
 *           the default is the first of the phone's language.
 *   speak   the SSML Megler hands over (a <speak> with xml:lang, <prosody> for rate and pitch, <mark name="N"/> before
 *           each word), which eSpeak NG reads itself: 16-bit mono at its own rate (22050 Hz), the marks at the frame
 *           their place in the sound falls at.
 *   stop    the speak under way ends at its next piece of sound.
 *
 * eSpeak NG is one synthesizer for the process: one speak at a time, the others waiting for it.
 */
#include "player.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if MG_HAVE_ESPEAK
#include <espeak-ng/speak_lib.h>

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_data[1100];
static int g_rate;                       /* 0 before eSpeak NG is up, -1 when it could not be */
static volatile int g_stop;
static const megler_speech_sink *g_sink;

/* (Under g_lock.) */
static bool up(void)
{
    if (g_rate > 0) return true;
    if (g_rate < 0) return false;
    g_rate = espeak_Initialize(AUDIO_OUTPUT_SYNCHRONOUS, 200, g_data, espeakINITIALIZE_DONT_EXIT);
    if (g_rate <= 0) {
        player_log("speech: eSpeak NG could not start on %s/espeak-ng-data", g_data);
        g_rate = -1;
        return false;
    }
    player_log("speech: eSpeak NG %s, %d Hz", espeak_Info(NULL), g_rate);
    return true;
}

static int synth(short *wav, int frames, espeak_EVENT *ev)
{
    for (; ev && ev->type != espeakEVENT_LIST_TERMINATED; ev++)
        if (ev->type == espeakEVENT_MARK && ev->id.name && g_sink && g_sink->mark)
            g_sink->mark(g_sink->user, ev->id.name, (long long)ev->audio_position * g_rate / 1000);
    if (wav && frames > 0 && g_sink && g_sink->audio) g_sink->audio(g_sink->user, wav, frames);
    return g_stop ? 1 : 0;
}

/* eSpeak NG's name of a language as Android's apps ask for it: Mandarin and Cantonese are Chinese, of China and of Hong Kong. */
static const char *asked_as(const char *lang)
{
    if (!strcmp(lang, "cmn")) return "zh-cn";
    if (!strcmp(lang, "yue")) return "zh-hk";
    return lang;
}

/* eSpeak NG's language ("en-us", "pt-br", "zh-cn") as BCP 47 ("en-US", "pt-BR", "zh-CN"). */
static void bcp47(const char *in, char *out, size_t cap)
{
    size_t i;
    bool region = false;
    for (i = 0; in[i] && i + 1 < cap; i++) {
        char c = in[i];
        if (c == '-') region = true;
        else if (region && c >= 'a' && c <= 'z') c = (char)(c - 32);
        out[i] = c;
    }
    out[i] = 0;
}

/*
 * Where a voice goes in the list: the phone's language comes first, then the languages most apps speak, then the rest as
 * eSpeak NG lists them (alphabetically). The core took the first 64 of its hundred and more once: Russian fell past the 64th,
 * and Afrikaans spoke a Russian sentence; and then French, which eSpeak NG has as fr-fr.
 */
static const char *const k_first[] = { "en-us", "en-gb", "ru", "de", "fr-fr", "es", "pt-br", "pt", "it", "uk", "pl", "zh-cn", "ja", "ar",
                                       "tr", "vi", "nl", "cs", "sv", "fi", "da", "nb", "el", "he", "hi", "id", "ms", "ko", "hu",
                                       "ro", "bg", "sk", "hr", "sr", "lt", "lv", "et", "fa", "th", "be", "kk", "ka", "hy", "az" };

static int rank_of(const char *lang, const char *phone)
{
    size_t i, n = strlen(phone);
    if (n && !strncmp(lang, phone, n) && (lang[n] == 0 || lang[n] == '-')) return 0;
    for (i = 0; i < sizeof(k_first) / sizeof(k_first[0]); i++)
        if (!strcmp(lang, k_first[i])) return 1 + (int)i;
    return 1000;
}

static int MEGLER_CB s_voices(void *user, megler_speech_voice *out, int max)
{
    const espeak_VOICE **list;
    char phone[16];
    int n = 0, i, rank, best;
    bool chosen = false;
    (void)user;
    snprintf(phone, sizeof(phone), "%s", player_language());
    pthread_mutex_lock(&g_lock);
    if (!up()) {
        pthread_mutex_unlock(&g_lock);
        return 0;
    }
    list = espeak_ListVoices(NULL);
    /* (Rank by rank, each pass taking the voices of that rank in eSpeak NG's order, until `max`.) */
    for (rank = 0; rank <= 1000 && n < max; rank = best) {
        best = 1001;
        for (i = 0; list && list[i] && n < max; i++) {
            const espeak_VOICE *v = list[i];
            megler_speech_voice *o;
            /* (languages: a priority byte, then the language, then 0, then the next; the first is the voice's own.) */
            const char *lang = asked_as(v->languages ? v->languages + 1 : "");
            int r;
            if (!v->identifier || !lang[0] || !strncmp(v->identifier, "mb/", 3)) continue;
            r = rank_of(lang, phone);
            if (r > rank && r < best) best = r;
            if (r != rank) continue;
            o = &out[n];
            memset(o, 0, sizeof(*o));
            snprintf(o->id, sizeof(o->id), "%s", v->identifier);
            snprintf(o->name, sizeof(o->name), "eSpeak NG %s", v->name ? v->name : lang);
            bcp47(lang, o->language, sizeof(o->language));
            o->gender = v->gender == 2 ? MEGLER_SPEECH_FEMALE : v->gender == 1 ? MEGLER_SPEECH_MALE : MEGLER_SPEECH_UNKNOWN;
            if (!chosen && r == 0) {
                o->is_default = true;
                chosen = true;
            }
            n++;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return n;
}

static int MEGLER_CB s_speak(void *user, const char *voice, const char *ssml, const megler_speech_sink *sink)
{
    espeak_ERROR e;
    int r;
    (void)user;
    pthread_mutex_lock(&g_lock);
    if (!up()) {
        pthread_mutex_unlock(&g_lock);
        return MEGLER_SPEECH_FAILED;
    }
    /* A voice by its identifier; none: the phone's language, whose xml:lang in the SSML eSpeak NG goes by as well. */
    if (voice && voice[0]) e = espeak_SetVoiceByName(voice);
    else e = espeak_SetVoiceByName(player_language());
    if (e != EE_OK) player_log("speech: no voice %s here: eSpeak NG's default", voice && voice[0] ? voice : player_language());
    g_stop = 0;
    g_sink = sink;
    espeak_SetSynthCallback(synth);
    if (sink && sink->format) sink->format(sink->user, g_rate, 1);
    e = espeak_Synth(ssml, strlen(ssml) + 1, 0, POS_CHARACTER, 0, espeakCHARS_UTF8 | espeakSSML, NULL, NULL);
    r = g_stop ? MEGLER_SPEECH_STOPPED : e == EE_OK ? MEGLER_SPEECH_DONE : MEGLER_SPEECH_FAILED;
    g_sink = NULL;
    pthread_mutex_unlock(&g_lock);
    return r;
}

static void MEGLER_CB s_stop(void *user)
{
    (void)user;
    g_stop = 1;
}

megler_speech_host player_speech_host(const char *root)
{
    megler_speech_host h;
    char p[1200];
    struct stat st;
    memset(&h, 0, sizeof(h));
    snprintf(p, sizeof(p), "%s/espeak-ng-data/phondata", root ? root : "");
    if (!root || stat(p, &st) != 0) {
        player_log("speech: no espeak-ng-data in the Android root: no voices");
        return h;
    }
    snprintf(g_data, sizeof(g_data), "%s", root);
    h.voices = s_voices;
    h.speak = s_speak;
    h.stop = s_stop;
    return h;
}

#else

megler_speech_host player_speech_host(const char *root)
{
    megler_speech_host h;
    (void)root;
    memset(&h, 0, sizeof(h));
    player_log("speech: the player was built without eSpeak NG (tools/build-espeak-qnx.sh): no voices");
    return h;
}

#endif
