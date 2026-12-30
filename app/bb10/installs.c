/*
 * An app's install (megler_system_host.install_apk, install_folder: an app store's, a browser's download, a file manager's
 * APK): the app's own files are its sandbox's, which Megler's library cannot read, so they are brought into Megler's shared
 * folder, and the library, opened on them (its invoke target for APKs), takes them in and puts the app on the home screen.
 *
 *   install_apk     a file or a folder anywhere the app may read: copied, on a thread of its own.
 *   install_folder  what a PackageInstaller session wrote into the app's part of the shared storage: moved there, by its
 *                   name alone, before the call returns -- it is on the same volume, and an app of 100 MB was written once
 *                   more on the way (and once more by the library, which now takes from from-apps by moving too).
 *
 * In the shared folder (megler-lib.sh, Library.cpp):
 *
 *   from-apps/<name>.apk         a file, or a folder of one app's base and splits
 *   from-apps/<name>.apk.name    the name the app gave it; written last: what has none is still being copied
 *   from-apps/<name>.apk.taken   the library has it, and will come to it
 *   apps/apps.txt                the app at the APK's version: installed, which the app's installer session waits for
 *   apps/installs/<name>.txt     why it was not (megler_run_config.apps_dir)
 *
 * BlackBerry 10 lets an app that is behind others open no other app. Play Store's download is over while its user reads
 * something else, as a rule: its request went nowhere, nothing was said, and the app was never installed (a Leap and a
 * Passport, 2026-12-29: some thirty requests came through, and neither of the two made behind others). So the library
 * looks into from-apps itself while it runs (and as it starts); where it does not, the user is told in the Hub, and the app
 * asks again once it is in front.
 */
#include "player.h"

#include <bps/navigator.h>
#include <bps/navigator_invoke.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef SHARED_DIR
#define SHARED_DIR "/accounts/1000/shared/misc/megler"
#endif
#define FROM_APPS SHARED_DIR "/from-apps"

#define WAITING 16
#ifndef SECOND_MS
#define SECOND_MS 1000                       /* (less in tools/test-installs.c) */
#endif
#define LOOK_S 3                             /* how often it is looked whether the library has taken them */
#define NOTICE_S 9                           /* asked, not taken for so long, and Megler does not run: said in the Hub */
#define LATE_S 60                            /* or it does, and has not taken it */
#define GIVE_UP_S (35 * 60)                  /* the app was told that its install failed (megler.Installs, 30 minutes) */

/* Handed over, and not with the library yet. Under g_lock. */
typedef struct waiting {
    char path[900], label[200], key[24];
    bool ask, say;                           /* the main loop is to ask the library, or to say it in the Hub (as `key`) */
    bool noticed;                            /* and has */
    int times, front;                        /* how often it was asked, and in which of the app's times in front the last */
    long since;                              /* when the last (now_s) */
} waiting;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static waiting g_waiting[WAITING];
static int g_count, g_front;
static bool g_watched;
static int g_handing;                        /* installs on their way to the library: being copied, or the library being asked. Under g_lock */

static void handing(int by)
{
    pthread_mutex_lock(&g_lock);
    g_handing += by;
    pthread_mutex_unlock(&g_lock);
}

static long now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)(((int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000) / SECOND_MS);
}

static void beside(const char *path, const char *ending, char *out, size_t cap) { snprintf(out, cap, "%s%s", path, ending); }

/* ------------------------------------------------------------------------------------------ until the library has them */

static bool taken(const char *path)
{
    char p[1000];
    beside(path, ".taken", p, sizeof(p));
    return access(path, F_OK) != 0 || access(p, F_OK) == 0;
}

/* Megler's library holds a lock on a file of its own as long as it runs (Library.cpp, sayRunning). */
static bool library_runs(void)
{
    const int fd = open(SHARED_DIR "/library/running", O_RDONLY);
    struct flock l;
    bool held;
    if (fd < 0) return false;
    memset(&l, 0, sizeof(l));
    l.l_type = F_WRLCK;
    l.l_whence = SEEK_SET;
    held = fcntl(fd, F_GETLK, &l) == 0 && l.l_type != F_UNLCK;
    close(fd);
    return held;
}

/* One that waits, said in the Hub, by the main loop: pressed there, the library is opened on it. */
static void notice(const waiting *w)
{
    char title[400], text[400];
    const char *file = strrchr(w->path, '/') + 1;
    player_text("bb10.install.waits.title", "{name} is downloaded", title, sizeof(title));
    player_replace(title, sizeof(title), "{name}", w->label[0] ? w->label : file);
    player_text("bb10.install.waits", "Tap for Megler to install it", text, sizeof(text));
    player_log("install: %s waits for Megler: said in the Hub", file);
    player_notice_install(w->key, title, text, w->path);
}

static void *watch_main(void *arg)
{
    bool was_hidden = player_is_hidden();
    (void)arg;
    for (;;) {
        int i, left;
        bool wake = false, hidden, runs;
        usleep(LOOK_S * SECOND_MS * 1000);
        hidden = player_is_hidden();
        runs = library_runs();
        pthread_mutex_lock(&g_lock);
        if (was_hidden && !hidden) g_front++;
        was_hidden = hidden;
        for (i = 0; i < g_count; i++) {
            waiting *w = &g_waiting[i];
            const long since = w->times ? now_s() - w->since : 0;
            const bool has = taken(w->path);
            if (has || since > GIVE_UP_S) {
                if (has && w->noticed) player_notice_gone(w->key);
                if (has && w->times > 1) player_log("install: %s is with Megler", strrchr(w->path, '/') + 1);
                if (w->ask && !w->times) g_handing--;        /* (it has taken it before it was asked) */
                g_waiting[i--] = g_waiting[--g_count];
            } else if (w->ask || w->say) {
                continue;
            } else if (!hidden && w->front != g_front) {
                w->ask = wake = true;
            } else if (!w->noticed && since >= (runs ? LATE_S : NOTICE_S)) {
                w->say = wake = true;
            }
        }
        left = g_count;
        if (!left) g_watched = false;
        pthread_mutex_unlock(&g_lock);
        if (wake) player_wake();
        if (!left) return NULL;
    }
}

/* One is there whole: the library asked for it, by the main loop. */
static void waits(const char *path)
{
    static unsigned serial;
    pthread_t t;
    waiting *w = NULL;
    int i;
    pthread_mutex_lock(&g_lock);
    for (i = 0; i < g_count && !w; i++)
        if (!strcmp(g_waiting[i].path, path)) w = &g_waiting[i];
    if (w && w->noticed) player_notice_gone(w->key);
    if (!w && g_count < WAITING) memset(w = &g_waiting[g_count++], 0, sizeof(*w));
    if (!w) w = &g_waiting[0];
    if (!w->ask || w->times) g_handing++;    /* (until the library is asked: player_installs_apply) */
    memset(w, 0, sizeof(*w));
    snprintf(w->path, sizeof(w->path), "%s", path);
    snprintf(w->key, sizeof(w->key), "install-%u", ++serial);
    w->ask = true;
    if (!g_watched && pthread_create(&t, NULL, watch_main, NULL) == 0) {
        pthread_detach(t);
        g_watched = true;
    }
    pthread_mutex_unlock(&g_lock);
    player_wake();
}

/* The app's name as its APK has it, for the user to be told of it. (The library may be moving it away by now: then nobody has to be told.) */
static void named(const char *path, bool is_dir)
{
    char label[200] = "", p[1300];
    int i;
    if (is_dir) {
        DIR *d = opendir(path);
        struct dirent *e;
        while (d && !label[0] && (e = readdir(d)) != NULL) {
            const size_t n = strlen(e->d_name);
            if (n < 5 || strcasecmp(e->d_name + n - 4, ".apk")) continue;
            snprintf(p, sizeof(p), "%s/%s", path, e->d_name);
            megler_apk_label(p, label, sizeof(label));       /* ("" for a split) */
        }
        if (d) closedir(d);
    } else {
        megler_apk_label(path, label, sizeof(label));
    }
    pthread_mutex_lock(&g_lock);
    for (i = 0; i < g_count; i++)
        if (!strcmp(g_waiting[i].path, path)) snprintf(g_waiting[i].label, sizeof(g_waiting[i].label), "%s", label);
    pthread_mutex_unlock(&g_lock);
}

/* The library opened on one: its invoke target for APKs. */
static void ask_library(const char *path, int times)
{
    navigator_invoke_invocation_t *inv = NULL;
    char uri[1000];
    snprintf(uri, sizeof(uri), "file://%s", path);
    if (navigator_invoke_invocation_create(&inv) != BPS_SUCCESS) return;
    navigator_invoke_invocation_set_id(inv, "megler.install");
    navigator_invoke_invocation_set_target(inv, "megler.library.apk");
    navigator_invoke_invocation_set_action(inv, "bb.action.OPEN");
    navigator_invoke_invocation_set_type(inv, "application/vnd.android.package-archive");
    navigator_invoke_invocation_set_uri(inv, uri);
    player_log("install: Megler asked to install %s%s (%s)", path, times ? " once more" : player_is_hidden() ? ", the app out of sight" : "",
               navigator_invoke_invocation_send(inv) == BPS_SUCCESS ? "invoked" : "not invoked");
    navigator_invoke_invocation_destroy(inv);
}

/* What is to be said in the Hub (all that waits, as the app ends): told there. */
static void say_all(bool ends)
{
    for (;;) {
        waiting w;
        bool found = false;
        int i;
        pthread_mutex_lock(&g_lock);
        for (i = 0; i < g_count && !found; i++)
            if (!g_waiting[i].noticed && (g_waiting[i].say || (ends && !taken(g_waiting[i].path)))) {
                g_waiting[i].say = false;
                g_waiting[i].noticed = true;
                w = g_waiting[i];
                found = true;
            }
        pthread_mutex_unlock(&g_lock);
        if (!found) return;
        notice(&w);
    }
}

void player_installs_apply(void)
{
    for (;;) {
        char path[900] = "";
        int i, times = 0;
        pthread_mutex_lock(&g_lock);
        for (i = 0; i < g_count; i++) {
            waiting *w = &g_waiting[i];
            if (!w->ask) continue;
            snprintf(path, sizeof(path), "%s", w->path);
            times = w->times++;
            w->ask = false;
            w->since = now_s();
            w->front = g_front;
            break;
        }
        pthread_mutex_unlock(&g_lock);
        if (!path[0]) break;
        ask_library(path, times);
        if (!times) handing(-1);
    }
    say_all(false);
}

/* The system ends the app, on the main loop: what waits, and Megler does not run to take, is said in the Hub before. */
void player_installs_leave(void)
{
    if (!g_count || library_runs()) return;
    say_all(true);
    player_notices_apply();
}

/* The navigator's answer. */
bool player_installs_event(bps_event_t *ev)
{
    const char *id, *err;
    if (bps_event_get_domain(ev) != navigator_get_domain() || bps_event_get_code(ev) != NAVIGATOR_INVOKE_TARGET_RESULT) return false;
    id = navigator_event_get_id(ev);
    if (!id || strcmp(id, "megler.install")) return false;
    err = navigator_event_get_err(ev);
    if (err) player_log("install: the phone said %s: Megler takes it itself where it runs", err);
    return true;
}

/* ------------------------------------------------------------------------------------------------ into the shared folder */

typedef struct install_job {
    char from[700], name[200], to[900];
    bool moved;                              /* `to` is there already (install_folder) */
} install_job;

static bool copy_file(const char *from, const char *to)
{
    char buf[65536];
    ssize_t n;
    bool ok = true;
    int in = open(from, O_RDONLY), out;
    if (in < 0) return false;
    out = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0664);
    if (out < 0) {
        close(in);
        return false;
    }
    while ((n = read(in, buf, sizeof(buf))) > 0)
        if (write(out, buf, (size_t)n) != n) {
            ok = false;
            break;
        }
    if (n < 0) ok = false;
    close(in);
    if (close(out) != 0) ok = false;
    return ok;
}

static void install_outcome(const char *name, const char *what, const char *why)
{
    char p[600];
    FILE *f;
    mkdir(SHARED_DIR "/apps", 0775);
    mkdir(SHARED_DIR "/apps/installs", 0775);
    snprintf(p, sizeof(p), SHARED_DIR "/apps/installs/%s.txt", name);
    f = fopen(p, "w");
    if (!f) return;
    fprintf(f, "%ld\t%s\t%s\n", (long)time(NULL), what, why);
    fclose(f);
}

static bool is_apk(const char *name)
{
    const size_t n = strlen(name);
    return n > 4 && !strcasecmp(name + n - 4, ".apk");
}

/* What an earlier install left under the name: a file, or a folder of files. */
static void drop(const char *path)
{
    char p[1300];
    struct dirent *e;
    DIR *d;
    if (unlink(path) == 0 || !(d = opendir(path))) return;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(p, sizeof(p), "%s/%s", path, e->d_name);
        unlink(p);
    }
    closedir(d);
    rmdir(path);
}

/* Where it goes: a name of its own in from-apps, the app's made safe for a file's, with .apk; nothing is there after. */
static void install_place(install_job *j, bool is_dir)
{
    char *to = j->to, p[1000];
    int i;
    mkdir(FROM_APPS, 0775);
    chmod(FROM_APPS, 0775);
    snprintf(j->to, sizeof(j->to), FROM_APPS "/%s", j->name);
    for (i = (int)strlen(FROM_APPS) + 1; to[i]; i++)
        if (to[i] == '/' || to[i] == ' ' || to[i] == '\'' || to[i] == '"') to[i] = '_';
    /* (A file keeps a bundle's own ending -- the core hands a session over as <package>.apks, its base and splits; a folder
       and anything else ends in .apk, which the library's import takes a folder of APKs as.) */
    {
        const char *dot = strrchr(to, '.');
        bool bundle = !is_dir && dot && (!strcasecmp(dot, ".apk") || !strcasecmp(dot, ".apks") || !strcasecmp(dot, ".xapk") ||
                                         !strcasecmp(dot, ".apkm") || !strcasecmp(dot, ".zip"));
        if (!bundle && !is_apk(to)) strncat(to, ".apk", sizeof(j->to) - strlen(to) - 1);
    }
    drop(to);
    beside(to, ".name", p, sizeof(p));
    unlink(p);
    beside(to, ".taken", p, sizeof(p));
    unlink(p);
}

static void *install_main(void *arg)
{
    install_job *j = (install_job *)arg;
    char p[1300];
    struct stat st;
    bool ok = true, is_dir;
    is_dir = stat(j->moved ? j->to : j->from, &st) == 0 && S_ISDIR(st.st_mode);
    if (!j->moved) install_place(j, is_dir);
    if (is_dir) {
        DIR *d = opendir(j->moved ? j->to : j->from);
        struct dirent *e;
        int n = 0;
        if (!j->moved) mkdir(j->to, 0775);
        while (ok && d && (e = readdir(d)) != NULL) {
            char a[1300];
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            snprintf(p, sizeof(p), "%s/%s", j->to, e->d_name);
            /* (A session's .dm and the like are nothing to the library.) */
            if (!is_apk(e->d_name)) {
                if (j->moved) unlink(p);
                continue;
            }
            if (!j->moved) {
                snprintf(a, sizeof(a), "%s/%s", j->from, e->d_name);
                ok = copy_file(a, p);
            }
            chmod(p, 0664);
            n++;
        }
        if (d) closedir(d);
        if (!n) ok = false;
        chmod(j->to, 0775);
    } else {
        if (!j->moved) ok = copy_file(j->from, j->to);
        chmod(j->to, 0664);
    }
    if (!ok) {
        player_log("install: %s could not be handed to Megler (%s)", j->name, j->moved ? "no APK in it" : "the copy into the shared folder failed");
        install_outcome(j->name, "failed", "The APK could not be handed to Megler: the copy into its shared folder failed.");
    } else {
        FILE *f;
        snprintf(p, sizeof(p), "%s.name", j->to);
        if ((f = fopen(p, "w")) != NULL) {
            fputs(j->name, f);
            fclose(f);
            chmod(p, 0664);
        }
        player_log("install: %s handed to Megler as %s%s", j->name, j->to, j->moved ? " (moved)" : "");
        waits(j->to);
        named(j->to, is_dir);
    }
    handing(-1);
    free(j);
    return NULL;
}

static install_job *install_new(const char *host_path, const char *name)
{
    install_job *j = host_path && host_path[0] ? (install_job *)calloc(1, sizeof(*j)) : NULL;
    if (!j) return NULL;
    snprintf(j->from, sizeof(j->from), "%s", host_path);
    snprintf(j->name, sizeof(j->name), "%s", name && name[0] ? name : "app.apk");
    return j;
}

static bool MEGLER_CB s_install_apk(void *user, const char *host_path, const char *name)
{
    install_job *j = install_new(host_path, name);
    pthread_t t;
    (void)user;
    if (!j) return false;
    handing(1);
    if (pthread_create(&t, NULL, install_main, j) != 0) {
        handing(-1);
        free(j);
        return false;
    }
    pthread_detach(t);
    return true;
}

static bool MEGLER_CB s_install_folder(void *user, const char *host_path, const char *name)
{
    install_job *j = install_new(host_path, name);
    struct stat st;
    pthread_t t;
    (void)user;
    if (!j) return false;
    if (stat(j->from, &st) != 0) {
        free(j);
        return false;
    }
    install_place(j, S_ISDIR(st.st_mode));
    if (rename(j->from, j->to) != 0) {
        player_log("install: %s could not be moved to Megler's folder (errno %d): it is copied", j->name, errno);
        free(j);
        return false;
    }
    j->moved = true;
    handing(1);
    if (pthread_create(&t, NULL, install_main, j) == 0) pthread_detach(t);
    else install_main(j);
    return true;
}

void player_installs_host(megler_system_host *h)
{
    h->install_apk = s_install_apk;
    h->install_folder = s_install_folder;
}

/*
 * The app ends: not before the library was asked for an APK that it handed over last, a minute at most. Bilibili's updater asks for its install and ends its process two milliseconds later
 * (megler-w10m issue #166); on Android the installer is another process, which reads the APK itself. The library is asked on the main loop, so this is not for the main loop's thread.
 */
void player_installs_settle(void)
{
    int i, left = 0;
    for (i = 0; i < 1200; i++) {
        pthread_mutex_lock(&g_lock);
        left = g_handing;
        pthread_mutex_unlock(&g_lock);
        if (left <= 0) break;
        if (!i) player_log("install: the app ends, %d of its installs on their way to Megler: waited for", left);
        usleep(50000);
    }
    if (left > 0) player_log("install: not handed over in a minute");
}
