/*
 * Whether a thread of the lowest priority that touches a file's pages one after another holds up the rest of its process on BlackBerry 10: with the processors taken by others, how
 * long a mapping made, touched and unmapped takes, and a page of another file, without that thread and with it.
 *
 *   lowfault <a big file> [another] [busy threads, 2] [seconds, 6] [what the low one does: file, memory (fresh pages of its own), map (mappings made and unmade); file] [its priority, 9]
 */
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static volatile int g_stop;
static volatile unsigned g_touched;
static const char *g_big, *g_other, *g_low = "file";
static int g_low_prio = 9;

static void prio(int p)
{
    struct sched_param s;
    memset(&s, 0, sizeof(s));
    s.sched_priority = p;
    pthread_setschedparam(pthread_self(), SCHED_RR, &s);
}

static void *busy(void *a)
{
    double t = now();
    (void)a;
    prio(10);
    /* (Busy for 9 ms of 10.) */
    while (!g_stop) {
        while (now() - t < 9) {}
        usleep(1000);
        t = now();
    }
    return NULL;
}

static void *low(void *a)
{
    struct stat s;
    int fd = open(g_big, O_RDONLY);
    volatile unsigned char *v, sum = 0;
    size_t i;
    (void)a;
    prio(g_low_prio);
    if (fd < 0 || fstat(fd, &s) != 0) return NULL;
    if (strcmp(g_low, "file")) {
        const int touch = !strcmp(g_low, "memory");
        close(fd);
        while (!g_stop) {
            unsigned char *p = (unsigned char *)mmap(NULL, 4 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_LAZY, -1, 0);
            if (p == MAP_FAILED) return NULL;
            for (i = 0; touch && i < (size_t)4 << 20 && !g_stop; i += 4096) {
                p[i] = 1;
                g_touched++;
            }
            munmap(p, 4 << 20);
            if (!touch) g_touched++;
        }
        return NULL;
    }
    v = (volatile unsigned char *)mmap(NULL, (size_t)s.st_size, PROT_READ | PROT_EXEC, MAP_PRIVATE | MAP_LAZY, fd, 0);
    if (v == MAP_FAILED) return NULL;
    for (i = 0; i < (size_t)s.st_size && !g_stop; i += 4096) {
        sum += v[i];
        g_touched++;
    }
    munmap((void *)v, (size_t)s.st_size);
    close(fd);
    return NULL;
}

static void run(const char *what, int with, int nbusy, double seconds)
{
    pthread_t b[8], l;
    double start, most[3] = { 0, 0, 0 }, all[3] = { 0, 0, 0 };
    int i, n = 0, over = 0, fd = open(g_other, O_RDONLY);
    struct stat s;
    size_t at = 0;
    g_stop = 0;
    g_touched = 0;
    for (i = 0; i < nbusy; i++) pthread_create(&b[i], NULL, busy, NULL);
    if (with) pthread_create(&l, NULL, low, NULL);
    prio(10);
    fstat(fd, &s);
    start = now();
    while (now() - start < seconds * 1000) {
        double t = now(), d;
        char *p = (char *)mmap(NULL, 65536, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_LAZY, -1, 0);
        p[0] = 1;
        p[40000] = 1;
        munmap(p, 65536);
        d = now() - t;
        all[0] += d;
        if (d > most[0]) most[0] = d;
        if (d > 5) over++;
        t = now();
        p = (char *)mmap(NULL, 65536, PROT_READ, MAP_PRIVATE | MAP_LAZY, fd, (off_t)at);
        if (p != MAP_FAILED) {
            *(volatile char *)p;
            munmap(p, 65536);
        }
        at += 1 << 20;
        if (at + 65536 > (size_t)s.st_size) at = 0;
        d = now() - t;
        all[1] += d;
        if (d > most[1]) most[1] = d;
        n++;
        usleep(2000);
    }
    g_stop = 1;
    for (i = 0; i < nbusy; i++) pthread_join(b[i], NULL);
    if (with) pthread_join(l, NULL);
    close(fd);
    printf("  %-34s %5d rounds: memory mapped, touched, unmapped %6.2f ms, %5.1f at most, %d over 5; a file's page %6.2f ms, %5.1f at most; the low one %u pages or mappings\n", what, n, all[0] / n, most[0], over,
           all[1] / n, most[1], g_touched);
}

int main(int argc, char **argv)
{
    const int nbusy = argc > 3 ? atoi(argv[3]) : 2;
    const double seconds = argc > 4 ? atof(argv[4]) : 6;
    int k;
    if (argc < 2) return 1;
    g_big = argv[1];
    g_other = argc > 2 ? argv[2] : argv[1];
    if (argc > 5) g_low = argv[5];
    if (argc > 6) g_low_prio = atoi(argv[6]);
    for (k = 0; k < 2; k++) {
        run("alone", 0, nbusy, seconds);
        run("beside the low one", 1, nbusy, seconds);
    }
    return 0;
}
