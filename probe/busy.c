/*
 * The processors taken a part of the time, for what an app's start does when it has to wait for them: so many threads, each busy for so many of every ten milliseconds.
 *
 *   busy <seconds> [threads, 2] [of ten milliseconds, 5]
 */
#include <pthread.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static double g_end;
static int g_part = 5;
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static void *work(void *a)
{
    (void)a;
    while (now() < g_end) {
        const double t = now();
        while (now() - t < g_part) {}
        usleep((useconds_t)(10 - g_part) * 1000);
    }
    return NULL;
}
int main(int argc, char **argv)
{
    pthread_t t[8];
    int i, n = argc > 2 ? atoi(argv[2]) : 2;
    g_end = now() + (argc > 1 ? atof(argv[1]) : 10) * 1000;
    if (argc > 3) g_part = atoi(argv[3]);
    for (i = 0; i < n && i < 8; i++) pthread_create(&t[i], NULL, work, NULL);
    for (i = 0; i < n && i < 8; i++) pthread_join(t[i], NULL);
    return 0;
}
