/*
 * What an app out of sight holds of the phone's memory, given back.
 *
 * BlackBerry 10 goes on running an app that is put away, and ends such apps one after another once the phone has less than 150 MB to give (its navigator, by what the kernel counts
 * as available: the size of /proc). Of an app of Android's the most that nobody needs meanwhile is its pictures: on a Passport, whose screen's are 8.3 MB each, 50 to 80 MB of the
 * graphics processor's (Facebook Lite, 2026-12-29: ended out of sight, with 35 MB left). They are made again as the window is next drawn, which it is, whole, when it comes back: some
 * tenth of a second. So they go once the app has been out of sight for a while, and at once where the phone says that its memory runs short.
 *
 * (What the core keeps for quick starts goes by the core's own look at the memory: mg_ram_files_give_back. What the app keeps itself it is told to let go of: onTrimMemory.)
 */
#include "player.h"

#include <errno.h>
#include <pthread.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define AFTER_S 5                          /* two apps used in turn, a message read and answered: nothing goes meanwhile */
#define LONG_S 60                          /* and then it goes however much the phone has */
#define PLENTY_MB 500                      /* what the phone has to give, that it is none too much before that */

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static bool g_hidden, g_begun, g_short;

static unsigned available_mb(void)
{
    struct stat s;
    return stat("/proc", &s) == 0 ? (unsigned)(s.st_size >> 20) : 0;
}

/* Under g_lock: whether the app is still out of sight after `s` seconds more, or the phone runs short before. */
static bool still(int s)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_sec += s;
    while (g_hidden && !g_short)
        if (pthread_cond_timedwait(&g_cond, &g_lock, &t) == ETIMEDOUT) break;
    return g_hidden;
}

/* (The thread that draws has one such call at a time: another's may be before it. None at all where the app has drawn no frame.) */
static void give(void)
{
    int i;
    for (i = 0; i < 20 && !player_gpu_give(); i++) usleep(100000);
}

static void *hidden_main(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&g_lock);
    for (;;) {
        int waited = 0;
        while (!g_hidden) pthread_cond_wait(&g_cond, &g_lock);
        while (still(AFTER_S) && !g_short && (waited += AFTER_S) < LONG_S && available_mb() >= PLENTY_MB) {}
        g_short = false;
        if (!g_hidden) continue;
        pthread_mutex_unlock(&g_lock);
        give();
        pthread_mutex_lock(&g_lock);
        while (g_hidden) {
            /* (Something may have been drawn meanwhile, for the home screen's card: asked again as the phone runs short.) */
            pthread_cond_wait(&g_cond, &g_lock);
            if (g_hidden && g_short) {
                g_short = false;
                pthread_mutex_unlock(&g_lock);
                give();
                pthread_mutex_lock(&g_lock);
            }
        }
    }
    return NULL;
}

void player_hidden(bool hidden)
{
    pthread_mutex_lock(&g_lock);
    if (hidden && !g_begun) {
        pthread_attr_t a;
        pthread_t t;
        pthread_attr_init(&a);
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
        pthread_attr_setstacksize(&a, 64 * 1024);
        g_begun = pthread_create(&t, &a, hidden_main, NULL) == 0;
        pthread_attr_destroy(&a);
    }
    g_hidden = hidden;
    g_short = false;
    pthread_cond_broadcast(&g_cond);
    pthread_mutex_unlock(&g_lock);
}

bool player_is_hidden(void) { return g_hidden; }

void player_hidden_short(void)
{
    pthread_mutex_lock(&g_lock);
    g_short = g_hidden;
    pthread_cond_broadcast(&g_cond);
    pthread_mutex_unlock(&g_lock);
}
