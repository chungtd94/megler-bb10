/*
 * Whether memory given back with posix_madvise(POSIX_MADV_DISCARD_NP) ever takes what lies beside it, or what is written after it, with it on BlackBerry 10: threads own pages of one
 * mapping, page by page mixed up with each other's, each page full of its number and round; they give runs of their own back, find them zero, and write them again, and look at all of
 * theirs over and over. Beside them, as asked: memory taken till the system runs short and given back, copies of the process, mappings made and unmade.
 *
 *   discardrace [seconds, 20] [threads, 4] [MB, 48] [press: MB taken beside, 0] [fork: copies a second, 0] [run: the most pages given back at once, 16]
 */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/procmgr.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define WORDS 1024
static unsigned *g_mem;
static int g_threads, g_pages, g_run;
static volatile int g_stop;
static volatile unsigned g_wrong, g_given, g_looked;

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

/* Pages in groups of g_run: a group is one thread's, the next another's. */
static int owner(int page) { return page / g_run % g_threads; }

static void fill(int page, unsigned round)
{
    unsigned *p = g_mem + (size_t)page * WORDS;
    int i;
    for (i = 0; i < WORDS; i += 8) p[i] = p[i + 1] = p[i + 2] = p[i + 3] = p[i + 4] = p[i + 5] = p[i + 6] = p[i + 7] = (unsigned)page << 12 ^ round;
}

static int check(int me, int page, unsigned want, const char *when)
{
    const unsigned *p = g_mem + (size_t)page * WORDS;
    int i;
    for (i = 0; i < WORDS; i++)
        if (p[i] != want) {
            if (__sync_add_and_fetch(&g_wrong, 1) <= 20)
                printf("  thread %d, page %d (of its 64 KB the %d.), word %d: %08x where %08x was, %s\n", me, page, page % 16, i, p[i], want, when);
            return 0;
        }
    return 1;
}

static void *work(void *arg)
{
    const int me = (int)(size_t)arg;
    unsigned *round = (unsigned *)calloc((size_t)g_pages, sizeof(unsigned)), seed = 12345u + (unsigned)me * 777u, k;
    int page, i;
    for (page = 0; page < g_pages; page++) if (owner(page) == me) fill(page, round[page] = 1);
    while (!g_stop) {
        for (k = 0; k < 64 && !g_stop; k++) {
            int group, from, n;
            seed = seed * 1103515245u + 12345u;
            group = (int)(seed >> 8) % (g_pages / g_run / g_threads) * g_threads + me;
            from = group * g_run + (int)(seed >> 4) % g_run;
            n = 1 + (int)(seed >> 20) % (group * g_run + g_run - from);
            if (from + n > g_pages) continue;
            for (i = 0; i < n; i++) if (!check(me, from + i, round[from + i] ? (unsigned)(from + i) << 12 ^ round[from + i] : 0, "before it was given back")) round[from + i] = 0;
            if (posix_madvise(g_mem + (size_t)from * WORDS, (size_t)n * 4096, POSIX_MADV_DISCARD_NP) != 0) { printf("  refused: %s\n", strerror(errno)); return NULL; }
            __sync_add_and_fetch(&g_given, (unsigned)n);
            for (i = 0; i < n; i++) {
                check(me, from + i, 0, "after it was given back");
                round[from + i]++;
                fill(from + i, round[from + i] = (round[from + i] & 0xfff) ? round[from + i] & 0xfff : 1);
            }
        }
        for (page = 0; page < g_pages && !g_stop; page++)
            if (owner(page) == me) {
                if (!check(me, page, (unsigned)page << 12 ^ round[page], "at its look round")) fill(page, round[page]);
                __sync_add_and_fetch(&g_looked, 1);
            }
    }
    return NULL;
}

static int g_press, g_forks;
static void *press(void *arg)
{
    (void)arg;
    while (!g_stop) {
        size_t n = (size_t)g_press << 20, i;
        char *p = (char *)mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_LAZY, -1, 0);
        if (p == MAP_FAILED) { usleep(100000); continue; }
        for (i = 0; i < n && !g_stop; i += 4096) p[i] = 1;
        munmap(p, n);
        usleep(20000);
    }
    return NULL;
}
static void *maps(void *arg)
{
    (void)arg;
    while (!g_stop) {
        char *p = (char *)mmap(NULL, 1 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_LAZY, -1, 0);
        if (p != MAP_FAILED) { p[5000] = 1; p[600000] = 1; munmap(p, 1 << 20); }
        usleep(1000);
    }
    return NULL;
}

int main(int argc, char **argv)
{
    const double seconds = argc > 1 ? atof(argv[1]) : 20;
    pthread_t t[16], a, b;
    double start = now();
    int i, copies = 0, refused = 0, torn = 0;
    struct stat s;
    g_threads = argc > 2 ? atoi(argv[2]) : 4;
    g_pages = (argc > 3 ? atoi(argv[3]) : 48) * 256;
    g_press = argc > 4 ? atoi(argv[4]) : 0;
    g_forks = argc > 5 ? atoi(argv[5]) : 0;
    g_run = argc > 6 ? atoi(argv[6]) : 16;
    procmgr_ability(0, PROCMGR_ADN_ROOT | PROCMGR_AOP_ALLOW | PROCMGR_AID_FORK, PROCMGR_ADN_NONROOT | PROCMGR_AOP_ALLOW | PROCMGR_AID_FORK, PROCMGR_AID_EOL);
    g_mem = (unsigned *)mmap(NULL, (size_t)g_pages * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_LAZY, -1, 0);
    for (i = 0; i < g_threads; i++) pthread_create(&t[i], NULL, work, (void *)(size_t)i);
    if (g_press) pthread_create(&a, NULL, press, NULL);
    pthread_create(&b, NULL, maps, NULL);
    while (now() - start < seconds) {
        if (!g_forks) { usleep(200000); continue; }
        {
            int st = 0;
            pid_t pid = fork();
            if (pid == 0) _exit(0);
            if (pid < 0) refused++;
            else { copies++; if (waitpid(pid, &st, 0) == pid && st) torn++; }
        }
        usleep((useconds_t)(1000000 / g_forks));
    }
    g_stop = 1;
    for (i = 0; i < g_threads; i++) pthread_join(t[i], NULL);
    if (g_press) pthread_join(a, NULL);
    pthread_join(b, NULL);
    stat("/proc", &s);
    printf("  %.0f s, %d threads over %d MB, up to %d pages at once, %d MB taken beside, %d copies (%d refused): %u pages given back, %u looked at, %u WRONG\n", seconds, g_threads, g_pages / 256, g_run, g_press,
           copies, refused, g_given, g_looked, g_wrong);
    (void)torn;
    return g_wrong != 0;
}
