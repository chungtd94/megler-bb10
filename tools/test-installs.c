/*
 * An app's installs (app/bb10/installs.c) tried on a PC, with stand-ins for BlackBerry 10's navigator, the Hub and Megler's library: who is asked and told what as the app is in front or behind others, and
 * Megler runs or does not.
 *
 *     gcc -std=gnu11 -Wall -Itools/pc -Iapp/bb10 -Icore/include -o /tmp/test-installs tools/test-installs.c -lpthread && /tmp/test-installs /tmp/test-installs.d
 *
 * A second is a fiftieth of one here.
 */
#define SECOND_MS 20
static const char *g_dir;
#include <stdio.h>
#include <string.h>
#include "player.h"
#define SHARED_DIR "."
#include "../app/bb10/installs.c"
#include <stdarg.h>
#include <sys/wait.h>

static int g_checks, g_failed;
#define CHECK(x) do { g_checks++; if (!(x)) { g_failed++; printf("FAIL %s:%d: %s\n", __func__, __LINE__, #x); } } while (0)

/* The phone. */
static volatile bool g_hidden;
static int g_asked, g_refused, g_notices, g_gone, g_woken;
static char g_uri[1000], g_title[400], g_apk[900], g_key[24];
struct bps_event_t { const char *id, *err; };
struct navigator_invoke_invocation_t { char id[64], target[64], uri[1000]; } g_inv;
static bps_event_t *g_event, g_result;

void player_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); printf("    "); vprintf(fmt, ap); printf("\n"); va_end(ap); }
void player_wake(void) { g_woken++; }
bool player_is_hidden(void) { return g_hidden; }
void player_text(const char *key, const char *fallback, char *out, size_t cap) { (void)key; snprintf(out, cap, "%s", fallback); }
void player_replace(char *s, size_t cap, const char *word, const char *value)
{
    char tmp[1024], *at = strstr(s, word);
    if (!at) return;
    *at = 0;
    snprintf(tmp, sizeof(tmp), "%s%s%s", s, value, at + strlen(word));
    snprintf(s, cap, "%s", tmp);
}
void player_notice_install(const char *key, const char *title, const char *text, const char *apk)
{
    (void)text;
    g_notices++;
    snprintf(g_key, sizeof(g_key), "%s", key);
    snprintf(g_title, sizeof(g_title), "%s", title);
    snprintf(g_apk, sizeof(g_apk), "%s", apk);
}
void player_notice_gone(const char *key) { if (!strcmp(key, g_key)) g_gone++; }
void player_notices_apply(void) {}
bool megler_apk_label(const char *apk, char *out, size_t cap)
{
    snprintf(out, cap, "%s", strstr(apk, "split") ? "" : "Example");
    return out[0] != 0;
}
int navigator_get_domain(void) { return 7; }
int bps_event_get_domain(bps_event_t *ev) { (void)ev; return 7; }
unsigned bps_event_get_code(bps_event_t *ev) { (void)ev; return NAVIGATOR_INVOKE_TARGET_RESULT; }
const char *navigator_event_get_id(bps_event_t *ev) { return ev->id; }
const char *navigator_event_get_err(bps_event_t *ev) { return ev->err; }
int navigator_invoke_invocation_create(navigator_invoke_invocation_t **inv) { memset(&g_inv, 0, sizeof(g_inv)); *inv = &g_inv; return BPS_SUCCESS; }
int navigator_invoke_invocation_set_id(navigator_invoke_invocation_t *inv, const char *id) { snprintf(inv->id, sizeof(inv->id), "%s", id); return 0; }
int navigator_invoke_invocation_set_target(navigator_invoke_invocation_t *inv, const char *t) { snprintf(inv->target, sizeof(inv->target), "%s", t); return 0; }
int navigator_invoke_invocation_set_action(navigator_invoke_invocation_t *inv, const char *a) { (void)inv; (void)a; return 0; }
int navigator_invoke_invocation_set_type(navigator_invoke_invocation_t *inv, const char *t) { (void)inv; (void)t; return 0; }
int navigator_invoke_invocation_set_uri(navigator_invoke_invocation_t *inv, const char *u) { snprintf(inv->uri, sizeof(inv->uri), "%s", u); return 0; }
void navigator_invoke_invocation_destroy(navigator_invoke_invocation_t *inv) { (void)inv; }

/* Megler's library: whether it runs (its lock, held by another process), and what it does with what it is opened for. */
static bool g_library_opens;                 /* an invocation from the front opens it, and it says that it has it */
static pid_t g_library;

static void mark(const char *path)
{
    char p[1000];
    FILE *f;
    beside(path, ".taken", p, sizeof(p));
    if ((f = fopen(p, "w")) != NULL) fclose(f);
}

int navigator_invoke_invocation_send(navigator_invoke_invocation_t *inv)
{
    g_asked++;
    snprintf(g_uri, sizeof(g_uri), "%s", inv->uri);
    g_result.id = "megler.install";
    g_result.err = NULL;
    if (g_hidden) {
        g_refused++;
        g_result.err = "INVOKE_ERROR";
    } else if (g_library_opens) {
        mark(inv->uri + 7);
    }
    g_event = &g_result;
    return BPS_SUCCESS;
}

static void library(bool runs)
{
    int ready[2];
    char c;
    if (g_library) {
        kill(g_library, SIGKILL);
        waitpid(g_library, NULL, 0);
        g_library = 0;
    }
    if (!runs || pipe(ready) != 0) return;
    if ((g_library = fork()) == 0) {
        const int fd = open(SHARED_DIR "/library/running", O_RDWR | O_CREAT, 0664);
        struct flock l;
        memset(&l, 0, sizeof(l));
        l.l_type = F_WRLCK;
        l.l_whence = SEEK_SET;
        c = fd >= 0 && fcntl(fd, F_SETLK, &l) == 0;
        if (write(ready[1], &c, 1) != 1) _exit(1);
        for (;;) pause();
    }
    CHECK(read(ready[0], &c, 1) == 1 && c);
    close(ready[0]);
    close(ready[1]);
}

/* The main loop, for so many seconds. */
static void loop(int seconds)
{
    const long until = now_s() + seconds;
    do {
        player_installs_apply();
        if (g_event) {
            bps_event_t *ev = g_event;
            g_event = NULL;
            CHECK(player_installs_event(ev));
        }
        usleep(2000);
    } while (now_s() < until);
}

static void begin(const char *what, bool hidden, bool runs)
{
    printf("%s\n", what);
    loop(LOOK_S + 1);
    CHECK(g_count == 0 && !g_watched && g_handing == 0);
    g_asked = g_refused = g_notices = g_gone = 0;
    g_hidden = hidden;
    library(runs);
}

static void put(const char *path)
{
    FILE *f = fopen(path, "w");
    if (f) { fputs("PK", f); fclose(f); }
}

static bool there(const char *path) { return access(path, F_OK) == 0; }

/* An app store's session: its folder of APKs. */
static const char *session(const char *name)
{
    static char to[300];
    megler_system_host h;
    mkdir("session", 0775);
    put("session/base.apk");
    put("session/split_config.en.apk");
    put("session/base.dm");
    player_installs_host(&h);
    snprintf(to, sizeof(to), FROM_APPS "/%s.apk", name);
    CHECK(h.install_folder(NULL, "session", name));
    CHECK(!there("session"));
    loop(1);
    return to;
}

int main(int argc, char **argv)
{
    megler_system_host h;
    const char *p;
    char q[400];
    g_dir = argc > 1 ? argv[1] : "/tmp/test-installs.d";
    setvbuf(stdout, NULL, _IONBF, 0);
    mkdir(g_dir, 0775);
    if (chdir(g_dir) != 0) return 1;
    mkdir("library", 0775);
    memset(&h, 0, sizeof(h));
    player_installs_host(&h);
    g_library_opens = true;

    begin("in front: asked once, and Megler has it", false, false);
    p = session("a.b.apks");
    CHECK(g_asked == 1 && !strcmp(g_uri, "file://" FROM_APPS "/a.b.apks.apk") && !strcmp(g_inv.target, "megler.library.apk"));
    snprintf(q, sizeof(q), "%s/base.apk", p);
    CHECK(there(q));
    snprintf(q, sizeof(q), "%s/base.dm", p);
    CHECK(!there(q));
    snprintf(q, sizeof(q), "%s.name", p);
    CHECK(there(q));
    g_hidden = true;                         /* (Megler's window over the app's) */
    loop(15);
    g_hidden = false;
    loop(15);
    CHECK(g_asked == 1 && g_notices == 0);
    drop(p);

    begin("behind others, Megler runs: it takes it itself, and nothing is said", true, true);
    p = session("a.b.apks");
    CHECK(g_asked == 1 && g_refused == 1);
    snprintf(q, sizeof(q), "%s.taken", p);
    CHECK(!there(q));                        /* (the earlier one's is gone) */
    loop(20);
    CHECK(g_notices == 0 && g_count == 1);
    mark(p);
    loop(8);
    CHECK(g_notices == 0 && g_asked == 1 && g_count == 0);
    drop(p);

    begin("behind others, Megler does not run: said in the Hub, and asked again in front", true, false);
    p = session("a.b.apks");
    CHECK(g_asked == 1 && g_refused == 1 && g_notices == 0);
    loop(6);
    CHECK(g_notices == 0);
    loop(10);
    CHECK(g_notices == 1 && !strcmp(g_title, "Example is downloaded") && !strcmp(g_apk, p));
    loop(30);
    CHECK(g_notices == 1 && g_asked == 1);
    g_hidden = false;
    loop(5);
    CHECK(g_asked == 2 && g_refused == 1);
    loop(5);
    CHECK(g_gone == 1 && g_count == 0);
    drop(p);

    begin("the notification pressed: Megler takes it, and the notification goes", true, false);
    p = session("a.b.apks");
    loop(16);
    CHECK(g_notices == 1);
    library(true);
    mark(p);
    loop(5);
    CHECK(g_gone == 1 && g_asked == 1 && g_count == 0);
    drop(p);

    begin("Megler runs and does not take it: said after a minute", true, true);
    p = session("a.b.apks");
    loop(45);
    CHECK(g_notices == 0);
    loop(25);
    CHECK(g_notices == 1 && g_asked == 1);
    drop(p);
    loop(5);
    CHECK(g_gone == 1);

    begin("two at once, one of them a file", true, true);
    put("one.apk");
    CHECK(h.install_apk(NULL, "one.apk", "one two.apk"));
    p = session("a.b.apks");
    loop(1);
    CHECK(g_asked == 2 && g_count == 2 && there(FROM_APPS "/one_two.apk") && there("one.apk") && g_handing == 0);
    drop(FROM_APPS "/one_two.apk");
    drop(p);

    begin("the system ends the app", true, false);
    p = session("a.b.apks");
    player_installs_leave();
    CHECK(g_notices == 1 && !strcmp(g_apk, p));
    player_installs_leave();
    CHECK(g_notices == 1);
    drop(p);

    begin("the system ends the app, and Megler runs", true, true);
    p = session("a.b.apks");
    player_installs_leave();
    CHECK(g_notices == 0);
    drop(p);

    begin("the same app once more, with the first still there", true, false);
    session("a.b.apks");
    loop(16);
    CHECK(g_notices == 1);
    p = session("a.b.apks");
    CHECK(g_gone == 1 && g_count == 1 && g_asked == 2);
    drop(p);

    begin("nothing in the folder", false, false);
    mkdir("session", 0775);
    put("session/notes.txt");
    CHECK(h.install_folder(NULL, "session", "x.y.apk"));
    loop(1);
    CHECK(g_asked == 0 && there("apps/installs/x.y.apk.txt"));
    drop(FROM_APPS "/x.y.apk");

    begin("the end", false, false);
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
