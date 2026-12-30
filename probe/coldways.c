/*
 * The quickest way to have a file that is in nobody's memory yet, on BlackBerry 10: after coldfile, whose views come at 9 to 12 MB/s and whose reads at 25. Here a view's pages asked for a megabyte
 * at once (mlock); by two processes; reads by two threads, of one file and of two; reads into memory nothing has touched; and pieces of 4 to 40 KB here and there in turn, as an app's code and its
 * DEX files are met at its start, by views and by reads, and by reads that take the gaps along.
 *
 *   coldways <a file of 20 MB or more> <a file of 200 MB or more> [<the ways to try, letters>]
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { PAGE = 4096, MB = 1 << 20 };
static double ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}
static const char *file, *other;
static size_t size;
static char *buf;
static volatile char sink;

static void cold(void)
{
    int fd = open(file, O_RDONLY), o = open(other, O_RDONLY);
    size_t i;
    void *v = mmap(NULL, PAGE, PROT_READ, MAP_SHARED, fd, 0);
    munmap(v, PAGE);
    close(fd);
    for (i = 0; i < 400; i++) if (pread(o, buf, MB, (off_t)i * MB) <= 0) break;
    close(o);
}
static void said(const char *what, double t, size_t bytes) { printf("  %-64s %6.0f ms, %5.1f MB/s\n", what, t, bytes / 1048576.0 / t * 1000); fflush(stdout); }

static void touch(const char *v, size_t from, size_t to) { size_t i; for (i = from; i < to; i += PAGE) sink += v[i]; }
static void view(const char *what, int flags, size_t lock)
{
    int fd = open(file, O_RDONLY);
    size_t i;
    double t = ms();
    char *v = mmap(NULL, size, PROT_READ, flags, fd, 0);
    if (lock) for (i = 0; i < size; i += lock) { if (mlock(v + i, size - i < lock ? size - i : lock) != 0) { printf("  mlock: %s\n", strerror(errno)); break; } }
    touch(v, 0, size);
    said(what, ms() - t, size);
    munmap(v, size);
    close(fd);
}
static void view_by_two(void)
{
    double t = ms();
    int k, st;
    for (k = 0; k < 2; k++)
        if (fork() == 0) {
            int fd = open(file, O_RDONLY);
            char *v = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, 0);
            touch(v, k ? size / 2 & ~(size_t)(PAGE - 1) : 0, k ? size : size / 2);
            _exit(0);
        }
    for (k = 0; k < 2; k++) wait(&st);
    said("a view, by two processes, half each", ms() - t, size);
}
typedef struct part { const char *path; size_t from, to, piece; } part;
static void *part_read(void *a)
{
    part *p = a;
    int fd = open(p->path, O_RDONLY);
    char *b = malloc(p->piece);
    size_t i;
    for (i = p->from; i < p->to; i += p->piece) pread(fd, b, p->piece, (off_t)i);
    close(fd);
    free(b);
    return NULL;
}
static void reads(const char *what, size_t piece, int threads, int two_files)
{
    part p[4];
    pthread_t th[4];
    int k;
    double t = ms();
    for (k = 0; k < threads; k++) {
        p[k].path = two_files && k ? other : file;
        p[k].from = two_files ? 0 : size / threads * k & ~(size_t)(MB - 1);
        p[k].to = two_files ? size : k + 1 == threads ? size : size / threads * (k + 1) & ~(size_t)(MB - 1);
        p[k].piece = piece;
        pthread_create(&th[k], NULL, part_read, &p[k]);
    }
    for (k = 0; k < threads; k++) pthread_join(th[k], NULL);
    said(what, ms() - t, two_files ? size * threads : size);
}
static void read_new(void)
{
    int fd = open(file, O_RDONLY);
    size_t i;
    double t = ms();
    char *m = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, NOFD, 0);
    for (i = 0; i < size; i += MB) { size_t k; for (k = 0; k < MB && i + k < size; k += PAGE) m[i + k] = 1; pread(fd, m + i, size - i < MB ? size - i : MB, (off_t)i); }
    said("read into new memory, a megabyte at a time", ms() - t, size);
    munmap(m, size);
    close(fd);
}
/* Pieces of 1 to 9 pages with gaps of 1 to 13 between them: half of the file or less, as met by an app. how: 0 a view, 1 a read each, 2 reads that take gaps of up to 4 pages along, 3 a view, mlock of each */
static void pieces(const char *what, int how)
{
    int fd = open(file, O_RDONLY), n = 0;
    size_t at = 0, got = 0, all = 0;
    unsigned r = 12345;
    double t = ms();
    char *v = how == 1 || how == 2 ? NULL : mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0), *b = malloc(MB);
    size_t from = 0, to = 0;
    while (at < size) {
        size_t len = (1 + (r = r * 1103515245u + 12345u) / 65536 % 9) * PAGE, gap = (1 + (r = r * 1103515245u + 12345u) / 65536 % 13) * PAGE;
        if (at + len > size) len = size - at;
        if (!how) touch(v, at, at + len);
        else if (how == 3) { if (mlock(v + at, len) != 0 && !n) printf("  mlock: %s\n", strerror(errno)); all += len; }
        else if (how == 1) pread(fd, b, len, (off_t)at), all += len;
        else {
            if (to && at - to > 4 * PAGE) { pread(fd, b, to - from, (off_t)from); all += to - from; n++; from = at; }
            if (!to) from = at;
            to = at + len;
            if (to - from > MB - 16 * PAGE) { pread(fd, b, to - from, (off_t)from); all += to - from; n++; from = to; }
        }
        got += len;
        if (how != 2) n++;
        at += len + gap;
    }
    if (how == 2 && to > from) pread(fd, b, to - from, (off_t)from), all += to - from, n++;
    t = ms() - t;
    said(what, t, got);
    printf("      (%d pieces, %.1f MB of use of %.1f read)\n", n, got / 1048576.0, how ? all / 1048576.0 : got / 1048576.0);
    if (v) munmap(v, size);
    free(b);
    close(fd);
}

int main(int argc, char **argv)
{
    struct stat s;
    const char *ways = argc > 3 ? argv[3] : "vmpr2tnxyz";
    if (argc < 3 || stat(argv[1], &s) != 0) return 1;
    file = argv[1];
    other = argv[2];
    size = (size_t)s.st_size & ~(size_t)(PAGE - 1);
    if (size > 32u * MB) size = 32u * MB;
    buf = malloc(MB);
    printf("%s, its first %u MB, user %d\n", file, (unsigned)(size >> 20), (int)getuid());
    for (; *ways; ways++) {
        cold();
        switch (*ways) {
        case 'v': view("a view, each page in turn", MAP_SHARED, 0); break;
        case 'm': view("a view, mlock of a megabyte at a time", MAP_SHARED, MB); break;
        case 'p': view_by_two(); break;
        case 'r': reads("read, a megabyte at a time", MB, 1, 0); break;
        case '2': reads("read, a megabyte at a time, two threads, half each", MB, 2, 0); break;
        case 't': reads("read, a megabyte at a time, two threads, a file each", MB, 2, 1); break;
        case 'n': read_new(); break;
        case 'A': reads("read, 16 KB at a time", 16384, 1, 0); view("  ... and then each page of a view", MAP_PRIVATE, 0); break;
        case 'B': reads("read, 64 KB at a time", 65536, 1, 0); view("  ... and then each page of a view", MAP_PRIVATE, 0); break;
        case 'C': reads("read, 256 KB at a time", 262144, 1, 0); view("  ... and then each page of a view", MAP_PRIVATE, 0); break;
        case 'D': reads("read, a megabyte at a time", MB, 1, 0); view("  ... and then each page of a view", MAP_PRIVATE, 0); break;
        case 'Y': pieces("pieces here and there, a read for each", 1); pieces("  ... and then through a view", 0); break;
        case 'Z': pieces("pieces here and there, reads that take small gaps along", 2); pieces("  ... and then through a view", 0); break;
        case 'x': pieces("pieces here and there, through a view", 0); break;
        case 'y': pieces("pieces here and there, a read for each", 1); break;
        case 'w':
            pieces("pieces here and there, mlock of each in a view", 3);
            break;
        case 'z': pieces("pieces here and there, reads that take small gaps along", 2); break;
        }
    }
    return 0;
}
