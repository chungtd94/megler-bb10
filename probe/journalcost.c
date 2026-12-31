/*
 * What a database's journal costs on BlackBerry 10, an app's transaction each: made, written and removed (SQLite's DELETE), opened, written and cut to nothing (TRUNCATE), the same kept open, and kept open with its
 * header wiped (PERSIST); alone, and while three other threads open and read files as a starting app's do. No fsync: the player has those done later. journalcost <a folder of the app's to work in> [how often]
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static double ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static char dir[900], db[1000], journal[1000], other[1000];
static volatile int stop;
static volatile unsigned rounds;
static char page[4104];

/* What else goes on: a file opened, 64 KB of it read, closed. */
static void *busy(void *a)
{
    static __thread char b[65536];
    unsigned k = (unsigned)(size_t)a;
    while (!stop) {
        int f = open(other, O_RDONLY);
        if (f >= 0) {
            pread(f, b, sizeof(b), (off_t)(k++ % 512) * 65536);
            close(f);
        }
        __sync_fetch_and_add(&rounds, 1);
    }
    return NULL;
}

/* SQLite's writes for a transaction of two pages: the journal's header, a page's number, itself and its sum each. */
static int pages(int j)
{
    return pwrite(j, page, 512, 0) == 512 && pwrite(j, page, 4, 4096) == 4 && pwrite(j, page, 4096, 4100) == 4096 && pwrite(j, page, 4, 8196) == 4 && pwrite(j, page, 4, 8200) == 4 &&
           pwrite(j, page, 4096, 8204) == 4096 && pwrite(j, page, 4, 12300) == 4;
}

static int transaction(int kind, int d, int *kept)
{
    int j = *kept, ok;
    if (j < 0 && (j = open(journal, O_RDWR | O_CREAT, 0600)) < 0) return 0;
    ok = pages(j) && pwrite(d, page, 4096, 0) == 4096 && pwrite(d, page, 4096, 8192) == 4096;
    if (kind == 1 || kind == 2) ok = ok && ftruncate(j, 0) == 0;
    if (kind == 3) ok = ok && pwrite(j, page + 512, 28, 0) == 28;
    if (kind >= 2) *kept = j;
    else close(j);
    if (kind == 0) ok = ok && unlink(journal) == 0;
    return ok;
}

static void costs(int n)
{
    static const char *const kinds[] = { "made and removed (DELETE)", "opened and cut (TRUNCATE)", "kept open and cut", "kept open, header wiped (PERSIST)" };
    int kind, i;
    for (kind = 0; kind < 4; kind++) {
        int d = open(db, O_RDWR | O_CREAT, 0600), kept = -1, bad = 0;
        double all = 0, most = 0;
        unlink(journal);
        if (kind) { transaction(1, d, &kept); kept = -1; }
        for (i = 0; i < n; i++) {
            const double t0 = ms();
            double t;
            if (!transaction(kind, d, &kept)) bad++;
            t = ms() - t0;
            all += t;
            if (t > most) most = t;
        }
        printf("  %-36s %7.2f ms, %7.1f at most%s\n", kinds[kind], all / n, most, bad ? " (FAILED)" : "");
        if (kept >= 0) close(kept);
        close(d);
        unlink(journal);
    }
}

int main(int argc, char **argv)
{
    const int n = argc > 2 ? atoi(argv[2]) : 100;
    pthread_t t[3];
    int f, i;
    snprintf(dir, sizeof(dir), "%s/journalcost", argc > 1 ? argv[1] : ".");
    mkdir(dir, 0700);
    snprintf(db, sizeof(db), "%s/some.db", dir);
    snprintf(journal, sizeof(journal), "%s/some.db-journal", dir);
    snprintf(other, sizeof(other), "%s/other", dir);
    memset(page, 7, 512);
    if ((f = open(other, O_RDWR | O_CREAT, 0600)) < 0) { perror(other); return 1; }
    for (i = 0; i < 512 * 16; i++) if (write(f, page, 4096) != 4096) break;
    close(f);
    f = open(db, O_RDWR | O_CREAT, 0600);
    for (i = 0; i < 16; i++) if (write(f, page, 4096) != 4096) break;
    close(f);
    printf("%d transactions each, alone:\n", n);
    costs(n);
    for (i = 0; i < 3; i++) pthread_create(&t[i], NULL, busy, (void *)(size_t)(i * 100));
    printf("beside three threads that open and read files:\n");
    costs(n);
    stop = 1;
    for (i = 0; i < 3; i++) pthread_join(t[i], NULL);
    printf("they went round %u times\n", rounds);
    unlink(db);
    unlink(other);
    rmdir(dir);
    return 0;
}
