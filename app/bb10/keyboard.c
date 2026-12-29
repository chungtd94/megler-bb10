/*
 * Megler on BlackBerry 10: the touch keyboard for a Java app's text fields and the phone's clipboard
 * (megler_keyboard_host), and what a Java app asks of the phone (megler_system_host): a link opened, another Megler app
 * started, an app installed, the phone's vibration.
 *
 * BB10's virtual keyboard is BPS's: shown and hidden from the thread BPS was set up on, its layout and Enter key chosen
 * for the field, its height in a BPS event; the keys it types come to the window as Screen's keyboard events, a
 * character's code in KEY_SYM, the editing keys as BB10's KEYCODE_*. The core's calls come from the app's threads: what
 * they want is kept and done by the main loop (player_keyboard_apply), as devices.c does.
 */
#include "player.h"

#include <bps/navigator.h>
#include <bps/navigator_invoke.h>
#include <bps/vibration.h>
#include <bps/virtualkeyboard.h>
#include <clipboard/clipboard.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/keycodes.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_want;                        /* 0 nothing, 1 show, 2 hide */
static virtualkeyboard_layout_t g_layout;
static virtualkeyboard_enter_t g_enter;
static bool g_up, g_we_hid;
static volatile bool g_field;             /* a text field has the focus: keys are text */
static char g_url[2048], g_launch[512], g_install[700];

static void MEGLER_CB k_show(void *user, int kind, int flags, int enter)
{
    virtualkeyboard_layout_t l = VIRTUALKEYBOARD_LAYOUT_DEFAULT;
    virtualkeyboard_enter_t e = VIRTUALKEYBOARD_ENTER_DEFAULT;
    (void)user;
    switch (kind) {
    case MEGLER_KEYBOARD_NUMBER: case MEGLER_KEYBOARD_NUMBER_PASSWORD: case MEGLER_KEYBOARD_DATETIME: l = VIRTUALKEYBOARD_LAYOUT_NUMBER; break;
    case MEGLER_KEYBOARD_PHONE: l = VIRTUALKEYBOARD_LAYOUT_PHONE; break;
    case MEGLER_KEYBOARD_EMAIL: l = VIRTUALKEYBOARD_LAYOUT_EMAIL; break;
    case MEGLER_KEYBOARD_URL: l = VIRTUALKEYBOARD_LAYOUT_URL; break;
    case MEGLER_KEYBOARD_PASSWORD: l = VIRTUALKEYBOARD_LAYOUT_PASSWORD; break;
    default: break;
    }
    switch (enter) {
    case MEGLER_ENTER_GO: e = VIRTUALKEYBOARD_ENTER_GO; break;
    case MEGLER_ENTER_SEARCH: e = VIRTUALKEYBOARD_ENTER_SEARCH; break;
    case MEGLER_ENTER_SEND: e = VIRTUALKEYBOARD_ENTER_SEND; break;
    case MEGLER_ENTER_NEXT: e = VIRTUALKEYBOARD_ENTER_NEXT; break;
    case MEGLER_ENTER_DONE: e = (flags & MEGLER_KEYBOARD_F_MULTILINE) ? VIRTUALKEYBOARD_ENTER_DEFAULT : VIRTUALKEYBOARD_ENTER_DONE; break;
    default: break;
    }
    pthread_mutex_lock(&g_lock);
    g_layout = l;
    g_enter = e;
    g_want = 1;
    g_field = true;
    pthread_mutex_unlock(&g_lock);
    player_wake();
}

static void MEGLER_CB k_hide(void *user)
{
    (void)user;
    pthread_mutex_lock(&g_lock);
    g_want = 2;
    g_field = false;
    pthread_mutex_unlock(&g_lock);
    player_wake();
}

/*
 * The phone's clipboard as Android's: its text alone (text/plain, UTF-8), written as an app copies and read as one asks --
 * a file each time, so what was copied in another app is there. Any thread; libclipboard knows of none, hence the lock.
 */
static pthread_mutex_t g_clip_lock = PTHREAD_MUTEX_INITIALIZER;

static size_t utf8_put(char *d, unsigned c)
{
    if (c < 0x80) return d[0] = (char)c, 1;
    if (c < 0x800) return d[0] = (char)(0xC0 | (c >> 6)), d[1] = (char)(0x80 | (c & 63)), 2;
    if (c < 0x10000) return d[0] = (char)(0xE0 | (c >> 12)), d[1] = (char)(0x80 | ((c >> 6) & 63)), d[2] = (char)(0x80 | (c & 63)), 3;
    return d[0] = (char)(0xF0 | (c >> 18)), d[1] = (char)(0x80 | ((c >> 12) & 63)), d[2] = (char)(0x80 | ((c >> 6) & 63)), d[3] = (char)(0x80 | (c & 63)), 4;
}

static void MEGLER_CB k_write_clipboard(void *user, const uint16_t *text, int length)
{
    char *s = (char *)malloc((size_t)(length > 0 ? length : 0) * 3 + 1);
    size_t n = 0;
    int i, r;
    (void)user;
    if (!s) return;
    for (i = 0; i < length; i++) {
        unsigned c = text[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < length && text[i + 1] >= 0xDC00 && text[i + 1] < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (text[++i] - 0xDC00u);
        else if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;
        n += utf8_put(s + n, c);
    }
    pthread_mutex_lock(&g_clip_lock);
    r = empty_clipboard();
    if (n) r = set_clipboard_data("text/plain", (unsigned)n, s);
    if (r < 0) player_log("clipboard: not written (errno %d)", errno);
    pthread_mutex_unlock(&g_clip_lock);
    free(s);
}

static void MEGLER_CB k_read_clipboard(void *user, megler_clipboard_result result, void *context)
{
    static const uint16_t none[1];
    char *s = NULL;
    uint16_t *t;
    int n = 0, i = 0, out = 0, err;
    (void)user;
    pthread_mutex_lock(&g_clip_lock);
    errno = 0;
    n = (int)get_clipboard_data("text/plain", &s);
    err = errno;
    pthread_mutex_unlock(&g_clip_lock);
    if (n < 0 || !s) {
        /* (No text there is an empty clipboard; anything else is not known, and the app keeps what it copied itself.) */
        if (n == 0 || err == ENOENT) result(context, none, 0);
        free(s);
        return;
    }
    t = (uint16_t *)malloc(((size_t)n + 1) * sizeof(*t));
    while (t && i < n && s[i]) {
        unsigned c = (unsigned char)s[i++];
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (more) c &= 0x3Fu >> more;
        while (more-- && i < n && ((unsigned char)s[i] & 0xC0) == 0x80) c = c << 6 | ((unsigned char)s[i++] & 63);
        if (c >= 0x10000) t[out++] = (uint16_t)(0xD7C0 + (c >> 10)), t[out++] = (uint16_t)(0xDC00 + (c & 0x3FF));
        else t[out++] = (uint16_t)c;
    }
    if (t) result(context, t, out);
    free(t);
    free(s);
}

megler_keyboard_host player_keyboard_host(void)
{
    megler_keyboard_host h;
    memset(&h, 0, sizeof(h));
    h.show = k_show;
    h.hide = k_hide;
    h.write_clipboard = k_write_clipboard;
    h.read_clipboard = k_read_clipboard;
    return h;
}

/* ------------------------------------------------------------------------------------------------- the phone's asks */

/*
 * The phone's own screens, which the framework opens by Windows' names of them (megler.AppRunner: Android's location, notification, screen lock and wallpaper settings; the mail and the messages app), as BlackBerry
 * 10 has them: a page of its Settings by settings://<page>, the letters and messages all in the Hub.
 */
static const char *phone_screen(const char *uri)
{
    static const char *const k[][2] = {
        { "ms-settings:privacy-location", "settings://location" }, { "ms-settings:notifications", "settings://notification" }, { "ms-settings:signinoptions", "settings://password" },
        { "ms-settings:personalization", "settings://display" }, { "ms-settings:speech", "settings://language" }, { "ms-settings:", "settings://" },
        { "mailto:", "pim:application/vnd.blackberry.hub" }, { "sms:", "pim:application/vnd.blackberry.hub" },
    };
    size_t i;
    for (i = 0; i < sizeof(k) / sizeof(k[0]); i++) if (!strcmp(uri, k[i][0])) return k[i][1];
    return strncmp(uri, "ms-settings:", 12) ? uri : "settings://";
}

static void MEGLER_CB s_open_url(void *user, const char *uri)
{
    (void)user;
    pthread_mutex_lock(&g_lock);
    snprintf(g_url, sizeof(g_url), "%s", uri ? phone_screen(uri) : "");
    pthread_mutex_unlock(&g_lock);
    player_wake();
}

/* Another app of Megler's, started as its home-screen icon would be: its invoke target, which every BAR Megler makes has. */
static bool MEGLER_CB s_launch(void *user, const char *package, const char *activity)
{
    (void)user;
    (void)activity;
    if (!package || !package[0]) return false;
    pthread_mutex_lock(&g_lock);
    snprintf(g_launch, sizeof(g_launch), "%s", package);
    pthread_mutex_unlock(&g_lock);
    player_wake();
    return true;
}

/*
 * An app's install (an app store's, a browser's download, a file manager's APK): the app's own files are its sandbox's,
 * which the library cannot read, so they are brought into Megler's shared folder (from-apps/<name>.apk, a file or a folder
 * of one app's base and splits, and <name>.apk.name with the name the app gave it), and the library is opened on them (its
 * invoke target for APKs), which takes them in and puts the app on the home screen; the library writes apps/apps.txt, which
 * the app's installer session waits to have the app at the APK's version, or apps/installs/<name>.txt if it cannot
 * (megler_run_config.apps_dir).
 *
 *   install_apk     a file or a folder anywhere the app may read: copied, on a thread of its own.
 *   install_folder  what a PackageInstaller session wrote into the app's part of the shared storage: moved there, by its
 *                   name alone, before the call returns -- it is on the same volume, and an app of 100 MB was written once
 *                   more on the way (and once more by the library, which now takes from from-apps by moving too).
 */
#ifndef SHARED_DIR
#define SHARED_DIR "/accounts/1000/shared/misc/megler"
#endif
#define FROM_APPS SHARED_DIR "/from-apps"

static int g_handing;                        /* installs on their way to the library: being copied, or the library being asked. Under g_lock */

static void handing(int by)
{
    pthread_mutex_lock(&g_lock);
    g_handing += by;
    pthread_mutex_unlock(&g_lock);
}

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
    char *to = j->to;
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
        pthread_mutex_lock(&g_lock);
        if (!g_install[0]) g_handing++;      /* (until the library is asked: player_keyboard_apply) */
        snprintf(g_install, sizeof(g_install), "%s", j->to);
        pthread_mutex_unlock(&g_lock);
        player_wake();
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

/*
 * The app ends: not before an APK that it handed over last is with the library, a minute at most. Bilibili's updater asks for its install and ends its process two milliseconds later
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

/*
 * android.os.Vibrator (megler_system_host.vibrate_at): the phone's motor, for up to five seconds at a time, which is all BB10 takes too; an app's
 * patterns are the core's (megler.Vibration). As strongly as the app asks, of BB10's hundred (Alex Nguyen's), and at its full strength, as Android's
 * is, where an app names none: a key's 20 ms are hardly felt with less. BPS is the main loop's, so it is asked there, a few milliseconds later.
 */
static int g_vibrate = -1;                /* milliseconds asked for and not yet begun, 0: to stop; -1: nothing. Under g_lock */
static int g_vibrate_how;                 /* and how strongly, 1 to 100 */
static volatile int g_vibrates = 1;       /* whether the phone has a motor, once asked */

static int MEGLER_CB s_vibrate_at(void *user, int ms, int strength)
{
    const int how = strength < 0 || strength > 255 ? VIBRATION_INTENSITY_HIGH : (strength * VIBRATION_INTENSITY_HIGH + 127) / 255;
    (void)user;
    if (ms >= 0 && g_vibrates) {
        pthread_mutex_lock(&g_lock);
        g_vibrate = ms > 5000 ? 5000 : ms;
        g_vibrate_how = how < 1 ? 1 : how;
        pthread_mutex_unlock(&g_lock);
        player_wake();
    }
    return g_vibrates;
}

static int MEGLER_CB s_vibrate(void *user, int ms) { return s_vibrate_at(user, ms, -1); }

static void vibrate_apply(int ms, int how)
{
    static bool asked, said;
    if (!asked) {
        asked = true;
        g_vibrates = vibration_is_supported() ? 1 : 0;
        if (!g_vibrates) player_log("vibration: this phone has none");
    }
    if (ms < 0 || !g_vibrates) return;
    if (vibration_request(ms ? how : 0, ms) != BPS_SUCCESS && !said) {
        said = true;
        player_log("vibration: refused (errno %d)", errno);
    }
}

static void MEGLER_CB s_to_back(void *user)
{
    (void)user;
    player_put_away();
}

megler_system_host player_system_host(void)
{
    megler_system_host h;
    memset(&h, 0, sizeof(h));
    h.open_url = s_open_url;
    h.to_back = s_to_back;
    h.web_tabs = true;                     /* (BlackBerry 10's browser is of 2015, and knows no scheme of an app's here) */
    h.launch_app = s_launch;
    h.install_apk = s_install_apk;
    h.install_folder = s_install_folder;
    h.vibrate = s_vibrate;
    h.vibrate_at = s_vibrate_at;
    return h;
}

/* The library opened on an APK the app handed over (install_main): its invoke target for APKs, megler.library.apk. */
static void invoke_library_install(const char *path)
{
    navigator_invoke_invocation_t *inv = NULL;
    char uri[800];
    snprintf(uri, sizeof(uri), "file://%s", path);
    if (navigator_invoke_invocation_create(&inv) != BPS_SUCCESS) return;
    navigator_invoke_invocation_set_target(inv, "megler.library.apk");
    navigator_invoke_invocation_set_action(inv, "bb.action.OPEN");
    navigator_invoke_invocation_set_type(inv, "application/vnd.android.package-archive");
    navigator_invoke_invocation_set_uri(inv, uri);
    player_log("install: Megler asked to install %s (%s)", path, navigator_invoke_invocation_send(inv) == BPS_SUCCESS ? "invoked" : "not invoked");
    navigator_invoke_invocation_destroy(inv);
}

/* The library opened on its page Free Up Space, for Android's Settings' Storage ("Free up space"); or, by the same target, asked to open the app of `restart` once it has ended (Library::onInvokedWith). */
static void invoke_library_storage(const char *restart)
{
    navigator_invoke_invocation_t *inv = NULL;
    char data[300];
    if (navigator_invoke_invocation_create(&inv) != BPS_SUCCESS) return;
    navigator_invoke_invocation_set_target(inv, "megler.library.storage");
    navigator_invoke_invocation_set_action(inv, "bb.action.OPEN");
    navigator_invoke_invocation_set_type(inv, "application/x-megler-storage");
    if (restart) {
        snprintf(data, sizeof(data), "restart %s", restart);
        navigator_invoke_invocation_set_data(inv, data, (int)strlen(data));
    }
    player_log(restart ? "start again: Megler asked to open the app once it has ended (%s)" : "open: Megler's Free Up Space (%s)", navigator_invoke_invocation_send(inv) == BPS_SUCCESS ? "invoked" : "not invoked");
    navigator_invoke_invocation_destroy(inv);
}

/*
 * The app that is ending is to be opened again (player.c, start_again): asked by the main loop, whose BPS is, and waited for, from the thread the app ends on. An app of BlackBerry 10 cannot do that itself: what it starts is
 * ended with it, and so is a program that takes its process' place.
 */
static char g_restart[256];                /* under g_lock */
static volatile int g_restarted;
void player_start_again(const char *package)
{
    int i;
    pthread_mutex_lock(&g_lock);
    snprintf(g_restart, sizeof(g_restart), "%s", package);
    pthread_mutex_unlock(&g_lock);
    if (pthread_equal(pthread_self(), player_main_loop())) {
        player_keyboard_apply();
        return;
    }
    player_wake();
    for (i = 0; i < 150 && !g_restarted; i++) usleep(20000);
}

static void invoke_megler_app(const char *package)
{
    navigator_invoke_invocation_t *inv = NULL;
    char target[600];
    snprintf(target, sizeof(target), "megler.%s.open", package);
    if (navigator_invoke_invocation_create(&inv) != BPS_SUCCESS) return;
    navigator_invoke_invocation_set_target(inv, target);
    navigator_invoke_invocation_set_action(inv, "bb.action.OPEN");
    navigator_invoke_invocation_set_type(inv, "application/x-megler");
    player_log("launch: %s (%s)", package, navigator_invoke_invocation_send(inv) == BPS_SUCCESS ? "invoked" : "not invoked");
    navigator_invoke_invocation_destroy(inv);
}

/* --------------------------------------------------------------------------------------------------- the main loop */

void player_keyboard_apply(void)
{
    int want, vibrate, how;
    char url[2048], launch[512], install[700], restart[256];
    pthread_mutex_lock(&g_lock);
    want = g_want;
    g_want = 0;
    vibrate = g_vibrate;
    how = g_vibrate_how;
    g_vibrate = -1;
    snprintf(url, sizeof(url), "%s", g_url);
    g_url[0] = 0;
    snprintf(launch, sizeof(launch), "%s", g_launch);
    g_launch[0] = 0;
    snprintf(install, sizeof(install), "%s", g_install);
    g_install[0] = 0;
    snprintf(restart, sizeof(restart), "%s", g_restart);
    g_restart[0] = 0;
    pthread_mutex_unlock(&g_lock);
    if (want == 1) {
        virtualkeyboard_change_options(g_layout, g_enter);
        virtualkeyboard_show();
    } else if (want == 2 && g_up) {
        g_we_hid = true;
        virtualkeyboard_hide();
    }
    if (!strcmp(url, "megler:storage")) {
        invoke_library_storage(NULL);
    } else if (url[0]) {
        char *err = NULL;
        player_log("open: %s (%s)", url, navigator_invoke(url, &err) == BPS_SUCCESS ? "the phone opens it" : err ? err : "refused");
        bps_free(err);
    }
    if (launch[0]) invoke_megler_app(launch);
    if (restart[0]) {
        invoke_library_storage(restart);
        g_restarted = 1;
    }
    if (install[0]) {
        invoke_library_install(install);
        handing(-1);
    }
    vibrate_apply(vibrate, how);
}

/* BB10 has no Back key but a Classic's: the swipe down is Back. While the keyboard is up it is the keyboard's (megler_keyboard_host). */
bool player_keyboard_back(void)
{
    if (!g_up) return false;
    g_we_hid = false;
    virtualkeyboard_hide();
    return true;
}

static float surface_y(int px)
{
    /* (The screen's height as it is held.) */
    const int tall = g_player.angle == 90 || g_player.angle == 270 ? g_player.screen_w : g_player.screen_h;
    return tall ? (float)px * g_player.surface_h / tall : (float)px;
}

bool player_keyboard_event(bps_event_t *ev)
{
    if (bps_event_get_domain(ev) != virtualkeyboard_get_domain()) return false;
    switch (bps_event_get_code(ev)) {
    case VIRTUALKEYBOARD_EVENT_VISIBLE:
        g_up = true;
        {
            int h = 0;
            if (virtualkeyboard_get_height(&h) == BPS_SUCCESS && h > 0) megler_keyboard_height((int)surface_y(h));
        }
        break;
    case VIRTUALKEYBOARD_EVENT_INFO:
        if (g_up) megler_keyboard_height((int)surface_y(virtualkeyboard_event_get_height(ev)));
        break;
    case VIRTUALKEYBOARD_EVENT_HIDDEN:
        g_up = false;
        megler_keyboard_height(0);
        if (!g_we_hid) megler_keyboard_closed();
        g_we_hid = false;
        break;
    default:
        break;
    }
    return true;
}

static void commit_codepoint(unsigned c)
{
    char s[5];
    s[utf8_put(s, c)] = 0;
    megler_text_commit(s);
}

/* A key typed on the virtual keyboard (or a Bluetooth one, or the phone's own): Screen's keyboard event. */
void player_keyboard_screen(screen_event_t sev)
{
    static const struct { int sym, key; } edits[] = {
        { KEYCODE_BACKSPACE, MEGLER_TEXT_BACKSPACE }, { KEYCODE_RETURN, MEGLER_TEXT_ENTER }, { KEYCODE_KP_ENTER, MEGLER_TEXT_ENTER }, { KEYCODE_DELETE, MEGLER_TEXT_DELETE },
        { KEYCODE_LEFT, MEGLER_TEXT_LEFT }, { KEYCODE_RIGHT, MEGLER_TEXT_RIGHT }, { KEYCODE_UP, MEGLER_TEXT_UP }, { KEYCODE_DOWN, MEGLER_TEXT_DOWN },
        { KEYCODE_HOME, MEGLER_TEXT_HOME }, { KEYCODE_END, MEGLER_TEXT_END },
    };
    int flags = 0, sym = 0, cap = 0, mods = 0;
    size_t i;
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_KEY_FLAGS, &flags);
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_KEY_SYM, &sym);
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_KEY_CAP, &cap);
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_KEY_MODIFIERS, &mods);
    sym = player_key_norm(sym, cap);
    /* (With no field to type in, or as a shortcut, it is a key: input.c.) */
    if (((!g_field && !g_up) || (mods & KEYMOD_CTRL)) && player_input_key(sev)) return;
    if (!(flags & KEY_SYM_VALID)) return;
    for (i = 0; i < sizeof(edits) / sizeof(edits[0]); i++)
        if (edits[i].sym == sym) {
            if (flags & KEY_DOWN) megler_text_key(edits[i].key);
            return;
        }
    /*
     * A key that is no text -- a Classic's menu, Escape, Tab, the volume's -- is the app's with a field in focus too, as Android's fields have it, pressed and let go. Not Shift, Alt and
     * Sym: the letter comes with them in it, and a field told of Shift alone would hold it for the arrow that comes next, and select.
     */
    if (sym >= 0xF000 && sym < 0xF900) {
        if (sym != 0xF0D3 && sym != KEYCODE_CAPS_LOCK && (sym < KEYCODE_LEFT_SHIFT || sym > KEYCODE_RIGHT_HYPER)) player_input_key(sev);
        return;
    }
    if (!(flags & KEY_DOWN)) return;
    if (sym >= 0x20 && (sym < 0xD800 || (sym > 0xDFFF && sym < 0xF000) || (sym >= 0xF900 && sym < 0x110000))) commit_codepoint((unsigned)sym);
}

/* A trackpad's arrow (Android's KEYCODE_DPAD_*, input.c): in a text field its cursor's. False: there is none, and it is a key. */
bool player_keyboard_arrow(int key)
{
    if (!g_field && !g_up) return false;
    megler_text_key(key == 19 ? MEGLER_TEXT_UP : key == 20 ? MEGLER_TEXT_DOWN : key == 21 ? MEGLER_TEXT_LEFT : MEGLER_TEXT_RIGHT);
    return true;
}

/* -------------------------------------------------------------------------------------------- the screen kept on */

/*
 * megler_display_host's keep_awake and window_awake: the screen stays on while the app asks (a video, a game, Android's
 * FLAG_KEEP_SCREEN_ON and wake locks), as Screen's idle mode of the window says it to BB10; and while the flag keep-awake
 * is in Megler's shared folder (flags/), for an unattended run -- BB10 dims, locks and hides the app otherwise.
 */
static volatile int g_awake_app = -1, g_awake_have = -1;

static void MEGLER_CB d_keep_awake(void *user, bool awake)
{
    (void)user;
    g_awake_app = awake ? 1 : 0;
}

megler_display_host player_display_host(void)
{
    megler_display_host h;
    memset(&h, 0, sizeof(h));
    h.keep_awake = d_keep_awake;
    player_turn_host(&h);
    return h;
}

void player_awake_apply(void)
{
    static int flag = -1;
    int want;
    if (flag < 0) {
        FILE *f = fopen("/accounts/1000/shared/misc/megler/flags/keep-awake", "r");
        flag = f ? 1 : 0;
        if (f) fclose(f);
    }
    want = flag > 0 || g_awake_app > 0;
    if (want == g_awake_have || !g_player.win) return;
    {
        int mode = want ? SCREEN_IDLE_MODE_KEEP_AWAKE : SCREEN_IDLE_MODE_NORMAL;
        int r = screen_set_window_property_iv(g_player.win, SCREEN_PROPERTY_IDLE_MODE, &mode);
        player_log("screen: %s%s (%s)", want ? "kept on" : "may sleep", flag > 0 ? " by the flag keep-awake" : "", r == 0 ? "done" : "refused");
    }
    g_awake_have = want;
}
