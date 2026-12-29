/*
 * Megler on BlackBerry 10: the user's say over an Android app's dangerous permissions (megler_system_host.permission), as
 * the W10M shell's player/PermissionHost has it there, by the same groups and the same answers:
 *
 *   location, camera, microphone   BB10's: the app's BAR declares them and BB10 asks the user at its first start, so the
 *                                  app is told yes unless the user said Don't allow in its App Permissions.
 *   storage, read_media_visual, read_media_aural, sms, phone, call_log   Megler's: its question, Allow or Don't allow, a
 *                                  BB10 system dialog over the app, kept in settings.ini as app.<package>.permission.<group>
 *                                  = granted, denied, denied-fixed (a second no is for good, as on Android 11 and later).
 *   contacts, calendar, sensors, nearby_devices, notifications, activity_recognition   granted, no one asked: Megler gives
 *                                  an app none of them, so there is nothing to ask about.
 *   gms_location                   Google Play services' own use of the location, every app's: megler.gmsLocation (granted
 *                                  unless set to deny).
 *
 * The user's own say in the library's App Permissions (allow, deny = denied-fixed, ask = every time) goes over all of it.
 * The flag allow-permissions (flags/ of the shared folder) grants everything with no one asked, for an unattended run.
 * The question's words are Megler's (strings/<language>.json in the shared folder, which the library puts there).
 */
#include "player.h"

#include <bps/dialog.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SHARED_DIR "/accounts/1000/shared/misc/megler"

static char g_package[256], g_label[256];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_answered = PTHREAD_COND_INITIALIZER;
static char g_asked_group[64];          /* the question waiting for the main loop, "" for none */
static int g_answer;                    /* -1 while it waits; 1 allow, 0 don't */
static unsigned g_answers;              /* how many questions were answered, and the last answer: for a thread that wanted to ask the same */
static int g_answer_last;
static dialog_instance_t g_dialog;
static char g_this_run[32][64];         /* "ask every time" groups answered yes in this run */
/* "Allow USB debugging?" (megler_system_host.adb_key): the question waiting for the main loop, its dialog and answer. */
static char g_adb_text[1024];           /* "" for none */
static int g_adb_answer;                /* -1 while it waits; 0 no, 1 once, 2 always */
static dialog_instance_t g_adb_dialog;
static int g_this_run_n;

void player_permissions_app(const char *package, const char *label)
{
    snprintf(g_package, sizeof(g_package), "%s", package ? package : "");
    snprintf(g_label, sizeof(g_label), "%s", label && label[0] ? label : g_package);
}

static bool megler_decides(const char *g)
{
    static const char *const k[] = { "storage", "read_media_visual", "read_media_aural", "sms", "phone", "call_log", NULL };
    int i;
    for (i = 0; k[i]; i++) if (!strcmp(g, k[i])) return true;
    return false;
}

/* A string of a file of Megler's strings (strings/ in the shared folder); false where it has none of the key. */
static bool text_in(const char *file, const char *key, char *out, size_t cap)
{
    char path[300], pat[160], *buf;
    const char *p;
    bool found = false;
    FILE *f;
    long n;
    snprintf(path, sizeof(path), SHARED_DIR "/strings/%s.json", file);
    f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = (char *)malloc((size_t)n + 1);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(buf); return false; }
    fclose(f);
    buf[n] = 0;
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    p = strstr(buf, pat);
    if (p) {
        size_t o = 0;
        p = strchr(p + strlen(pat), '"');
        if (p) {
            for (p++; *p && *p != '"' && o + 1 < cap; p++) {
                if (*p == '\\' && p[1]) { p++; out[o++] = *p == 'n' ? '\n' : *p; }
                else out[o++] = *p;
            }
            out[o] = 0;
            found = true;
        }
    }
    free(buf);
    return found;
}

/* A string of Megler's in its language, this port's own (bb10.<language>.json) or what it has of Windows 10 Mobile's; `fallback` where there is none. */
void player_text(const char *key, const char *fallback, char *out, size_t cap)
{
    char lang[16] = "en", own[32];
    if (player_setting(NULL, "language", lang, sizeof(lang)) == NULL || !strcmp(lang, "phone")) snprintf(lang, sizeof(lang), "%s", player_language());
    snprintf(own, sizeof(own), "bb10.%s", lang);
    if (!text_in(own, key, out, cap) && !text_in(lang, key, out, cap)) snprintf(out, cap, "%s", fallback);
}

static void replace_app(char *s, size_t cap, const char *app)
{
    char tmp[1024];
    char *at = strstr(s, "{app}");
    if (!at) return;
    *at = 0;
    snprintf(tmp, sizeof(tmp), "%s%s%s", s, app, at + 5);
    snprintf(s, cap, "%s", tmp);
}

static void replace_word(char *s, size_t cap, const char *word, const char *value)
{
    char tmp[1024];
    char *at = strstr(s, word);
    if (!at) return;
    *at = 0;
    snprintf(tmp, sizeof(tmp), "%s%s%s", s, value, at + strlen(word));
    snprintf(s, cap, "%s", tmp);
}

/* "Allow USB debugging?", on the main loop: Don't allow, Allow once, Always allow, as Android's SystemUI asks it. */
static void adb_apply(void)
{
    char text[1024], title[128], no[64], once[64], always[64];
    pthread_mutex_lock(&g_lock);
    snprintf(text, sizeof(text), "%s", g_adb_text);
    pthread_mutex_unlock(&g_lock);
    if (!text[0] || g_adb_dialog || g_dialog) return;
    player_text("adb.title", "Allow USB debugging?", title, sizeof(title));
    player_text("adb.deny", "Don't allow", no, sizeof(no));
    player_text("adb.once", "Allow once", once, sizeof(once));
    player_text("adb.always", "Always allow", always, sizeof(always));
    dialog_request_events(0);
    if (dialog_create_alert(&g_adb_dialog) != BPS_SUCCESS) {
        pthread_mutex_lock(&g_lock);
        g_adb_answer = 0;
        g_adb_text[0] = 0;
        pthread_cond_broadcast(&g_answered);
        pthread_mutex_unlock(&g_lock);
        g_adb_dialog = NULL;
        return;
    }
    dialog_set_title_text(g_adb_dialog, title);
    dialog_set_alert_message_text(g_adb_dialog, text);
    dialog_add_button(g_adb_dialog, no, true, NULL, true);
    dialog_add_button(g_adb_dialog, once, true, NULL, true);
    dialog_add_button(g_adb_dialog, always, true, NULL, true);
    dialog_set_cancel_required(g_adb_dialog, true);
    dialog_show(g_adb_dialog);
    player_log("adb: asked the user: %s", text);
}

/* The question, on the main loop (the BPS thread): a dialog with Allow and Don't allow. */
void player_permissions_apply(void)
{
    char group[64], key[128], question[1024], allow[64], deny[64];
    adb_apply();
    pthread_mutex_lock(&g_lock);
    snprintf(group, sizeof(group), "%s", g_asked_group);
    pthread_mutex_unlock(&g_lock);
    if (g_adb_dialog) return;
    if (!group[0] || g_dialog) return;
    snprintf(key, sizeof(key), "permission.%s.question", group);
    player_text(key, "Allow {app} to have this?", question, sizeof(question));
    replace_app(question, sizeof(question), g_label);
    player_text("permissions.allow", "Allow", allow, sizeof(allow));
    player_text("permissions.ask.deny", "Don't allow", deny, sizeof(deny));
    dialog_request_events(0);
    if (dialog_create_alert(&g_dialog) != BPS_SUCCESS) {
        pthread_mutex_lock(&g_lock);
        g_answer = 0;
        g_asked_group[0] = 0;
        pthread_cond_broadcast(&g_answered);
        pthread_mutex_unlock(&g_lock);
        g_dialog = NULL;
        return;
    }
    dialog_set_alert_message_text(g_dialog, question);
    dialog_add_button(g_dialog, deny, true, NULL, true);
    dialog_add_button(g_dialog, allow, true, NULL, true);
    dialog_set_cancel_required(g_dialog, true);
    dialog_show(g_dialog);
    player_log("permission: asked %s of the user: %s", group, question);
}

bool player_permissions_event(bps_event_t *ev)
{
    int idx;
    if (bps_event_get_domain(ev) != dialog_get_domain()) return false;
    if (g_adb_dialog && dialog_event_get_dialog_instance(ev) == g_adb_dialog) {
        if (bps_event_get_code(ev) != DIALOG_RESPONSE) return true;
        idx = dialog_event_get_selected_index(ev);
        dialog_destroy(g_adb_dialog);
        g_adb_dialog = NULL;
        pthread_mutex_lock(&g_lock);
        g_adb_answer = idx == 2 ? 2 : idx == 1 ? 1 : 0;
        g_adb_text[0] = 0;
        pthread_cond_broadcast(&g_answered);
        pthread_mutex_unlock(&g_lock);
        return true;
    }
    if (!g_dialog || dialog_event_get_dialog_instance(ev) != g_dialog) return false;
    if (bps_event_get_code(ev) != DIALOG_RESPONSE) return true;
    idx = dialog_event_get_selected_index(ev);
    dialog_destroy(g_dialog);
    g_dialog = NULL;
    pthread_mutex_lock(&g_lock);
    g_answer = g_answer_last = idx == 1 ? 1 : 0;
    g_answers++;
    g_asked_group[0] = 0;
    pthread_cond_broadcast(&g_answered);
    pthread_mutex_unlock(&g_lock);
    return true;
}

/* Asks the user from the app's thread: the main loop shows it; the answer, or no after two minutes. */
static bool ask_user(const char *group)
{
    struct timespec until;
    int answer;
    pthread_mutex_lock(&g_lock);
    while (g_asked_group[0]) {
        /* (Another thread asks already: if it is the same, its answer is this one's too.) */
        const bool same = !strcmp(g_asked_group, group);
        const unsigned before = g_answers;
        pthread_cond_wait(&g_answered, &g_lock);
        if (same && g_answers != before) {
            answer = g_answer_last;
            pthread_mutex_unlock(&g_lock);
            return answer == 1;
        }
    }
    snprintf(g_asked_group, sizeof(g_asked_group), "%s", group);
    g_answer = -1;
    player_wake();
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += 120;
    while (g_answer < 0)
        if (pthread_cond_timedwait(&g_answered, &g_lock, &until) != 0) break;
    answer = g_answer;
    g_asked_group[0] = 0;
    pthread_mutex_unlock(&g_lock);
    return answer == 1;
}

static bool flag_set(const char *name)
{
    char p[300];
    struct stat st;
    snprintf(p, sizeof(p), SHARED_DIR "/flags/%s", name);
    return stat(p, &st) == 0;
}

static int MEGLER_CB s_permission(void *user, const char *group, bool ask)
{
    char key[160], kept[32] = "";
    int i, r;
    (void)user;
    if (!group) return MEGLER_PERMISSION_GRANTED;
    if (flag_set("allow-permissions")) return MEGLER_PERMISSION_GRANTED;
    if (!strcmp(group, "gms_location")) {
        if (player_setting(NULL, "gmsLocation", kept, sizeof(kept)) && !strcmp(kept, "deny")) return MEGLER_PERMISSION_DENIED_FIXED;
        return MEGLER_PERMISSION_GRANTED;
    }
    snprintf(key, sizeof(key), "permission.%s", group);
    if (!player_setting(g_package, key, kept, sizeof(kept))) kept[0] = 0;
    if (!strcmp(kept, "denied-fixed")) r = MEGLER_PERMISSION_DENIED_FIXED;
    else if (!megler_decides(group) && strcmp(kept, "ask")) r = MEGLER_PERMISSION_GRANTED;
    else if (!strcmp(kept, "granted")) r = MEGLER_PERMISSION_GRANTED;
    else if (!strcmp(kept, "ask")) {
        for (i = 0; i < g_this_run_n; i++) if (!strcmp(g_this_run[i], group)) break;
        if (i < g_this_run_n) r = MEGLER_PERMISSION_GRANTED;
        else if (!ask) r = MEGLER_PERMISSION_UNDECIDED;
        else if (ask_user(group)) {
            if (g_this_run_n < 32) snprintf(g_this_run[g_this_run_n++], 64, "%s", group);
            r = MEGLER_PERMISSION_GRANTED;
        } else r = MEGLER_PERMISSION_DENIED;
    } else if (!ask) {
        r = !strcmp(kept, "denied") ? MEGLER_PERMISSION_DENIED : MEGLER_PERMISSION_UNDECIDED;
    } else {
        bool yes = ask_user(group);
        char full[300];
        snprintf(full, sizeof(full), "app.%s.permission.%s", g_package, group);
        player_setting_set(full, yes ? "granted" : !strcmp(kept, "denied") ? "denied-fixed" : "denied");
        r = yes ? MEGLER_PERMISSION_GRANTED : !strcmp(kept, "denied") ? MEGLER_PERMISSION_DENIED_FIXED : MEGLER_PERMISSION_DENIED;
    }
    player_log("permission: %s%s: %s (kept: %s)", group, ask ? ", asked" : "", r == MEGLER_PERMISSION_GRANTED ? "granted" : r == MEGLER_PERMISSION_UNDECIDED ? "undecided" : r == MEGLER_PERMISSION_DENIED ? "denied" : "denied for good",
               kept[0] ? kept : "nothing");
    return r;
}

/*
 * Whether the app may have it, asked as it opens the camera or the microphone: on Android the system's services refuse an app without the permission, whether it looked first
 * or not (the location's is looked at in Java, for the app and Google Play services in its process each by itself: megler.LocationService). BlackBerry's own answer, of the app's first start, is one thing; the user's in Megler's App Permissions is another, and an app that opened
 * the camera without asking had it all the same (the Leap, 2026-12-27). Where that says "ask every time" and the app has not asked, it is asked now.
 */
bool player_permitted(const char *group)
{
    int r = s_permission(NULL, group, false);
    if (r == MEGLER_PERMISSION_UNDECIDED) r = s_permission(NULL, group, true);
    if (r != MEGLER_PERMISSION_GRANTED) player_log("permission: the app opens the %s, which it may not have: refused", group);
    return r == MEGLER_PERMISSION_GRANTED;
}

/*
 * A computer whose adb key the user has not allowed asks to debug the apps (docs/ADB.md of the core; adb connect
 * 169.254.0.1:5555 over BlackBerry's USB networking, or the phone's Wi-Fi address): asked as Android's SystemUI asks
 * it, on the adb daemon's thread, which waits for the answer -- or no after two minutes.
 */
static int MEGLER_CB s_adb_key(void *user, const char *fingerprint, const char *comment)
{
    char text[1024], line[512];
    struct timespec until;
    int answer;
    (void)user;
    player_text("adb.fingerprint", "The computer's RSA key fingerprint is:\n{fingerprint}", text, sizeof(text));
    replace_word(text, sizeof(text), "{fingerprint}", fingerprint ? fingerprint : "?");
    if (comment && comment[0]) {
        player_text("adb.name", "It calls itself {name}.", line, sizeof(line));
        replace_word(line, sizeof(line), "{name}", comment);
        snprintf(text + strlen(text), sizeof(text) - strlen(text), "\n\n%s", line);
    }
    pthread_mutex_lock(&g_lock);
    while (g_adb_text[0]) pthread_cond_wait(&g_answered, &g_lock);
    snprintf(g_adb_text, sizeof(g_adb_text), "%s", text);
    g_adb_answer = -1;
    player_wake();
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += 120;
    while (g_adb_answer < 0)
        if (pthread_cond_timedwait(&g_answered, &g_lock, &until) != 0) break;
    answer = g_adb_answer < 0 ? 0 : g_adb_answer;
    g_adb_text[0] = 0;
    pthread_mutex_unlock(&g_lock);
    player_log("adb: %s: %s", fingerprint ? fingerprint : "?", answer == 2 ? "always allowed" : answer == 1 ? "allowed once" : "not allowed");
    return answer;
}

void player_permissions_host(megler_system_host *h)
{
    h->permission = s_permission;
    h->adb_key = s_adb_key;
}
