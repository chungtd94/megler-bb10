/*
 * What each folder of a path adds to a question about it on BlackBerry 10: stat() of every prefix of the path in turn, by the clock and of the flash driver's processor time.
 * Run as an app's user. depthcost <the flash driver's process> <path> [how often, 200]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/stat.h>
#include <time.h>
#include <dirent.h>

static int g_driver;
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e6 + t.tv_nsec / 1e3; }
static double driver(void)
{
    _Uint64t ns = 0;
    const clockid_t c = ClockId(g_driver, 0);
    return c == -1 || ClockTime(c, NULL, &ns) == -1 ? 0 : ns / 1e3;
}

int main(int argc, char **argv)
{
    char p[1200];
    size_t i, n;
    int k, times = argc > 3 ? atoi(argv[3]) : 200;
    double was = 0;
    if (argc < 3) return 1;
    g_driver = atoi(argv[1]);
    n = strlen(argv[2]);
    for (i = 1; i <= n; i++) {
        struct stat st;
        double t, d;
        int entries = 0;
        DIR *dir;
        if (argv[2][i] != '/' && argv[2][i] != 0) continue;
        memcpy(p, argv[2], i);
        p[i] = 0;
        t = now();
        d = driver();
        for (k = 0; k < times; k++) stat(p, &st);
        t = (now() - t) / times;
        d = (driver() - d) / times;
        if ((dir = opendir(p)) != NULL) { while (readdir(dir)) entries++; closedir(dir); }
        printf("%6.0f us, %6.0f the driver's, %+6.0f for %s (%d entries in it, a name of %d)\n", t, d, d - was, strrchr(p, '/'), entries, (int)strlen(strrchr(p, '/')) - 1);
        was = d;
    }
    return 0;
}
