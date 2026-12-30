/*
 * Two questions about the memory of a phone with BlackBerry 10. Whether a page of a file that a program has mapped and read shows what is written to the file afterwards through a descriptor, as POSIX has it
 * and Linux does -- Alex Nguyen saw on a Classic that it does not, until msync with MS_INVALIDATE (pull request 6) --, for each kind of place an app's files are in; and whether msync tells of memory that is
 * not there (ENOMEM), for which the core of megler-w10m wants to ask it (mg_mem_there). Nothing is shown, and what is written is taken away.
 *
 *   mapview [<folder>...]        (without one: Megler's shared folder, /tmp and the memory's own objects)
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define PAGE 4096

static const char *said(int r) { return r == 0 ? "0" : errno == ENOMEM ? "ENOMEM" : errno == EINVAL ? "EINVAL" : strerror(errno); }

static void views(const char *where, int fd, int other)
{
    static const struct { const char *name; int flags; } kinds[] = { { "shared", MAP_SHARED }, { "private", MAP_PRIVATE } };
    unsigned char page[PAGE];
    size_t k;
    if (fd < 0) { printf("%-44s cannot be made: %s\n", where, strerror(errno)); return; }
    for (k = 0; k < 2; k++) {
        const volatile unsigned char *p;
        int step, now[4];
        memset(page, 1, sizeof(page));
        if (pwrite(fd, page, PAGE, 0) != PAGE || pwrite(fd, page, PAGE, PAGE) != PAGE) { printf("%-44s cannot be written: %s\n", where, strerror(errno)); return; }
        p = (const volatile unsigned char *)mmap(NULL, 2 * PAGE, PROT_READ, kinds[k].flags, fd, 0);
        if (p == (const volatile unsigned char *)MAP_FAILED) { printf("%-44s no %s view: %s\n", where, kinds[k].name, strerror(errno)); continue; }
        (void)p[0];                              /* (the first page is read, the second not) */
        for (step = 0; step < 2; step++) {
            memset(page, 2 + step, sizeof(page));
            if (pwrite(step ? other : fd, page, PAGE, 0) != PAGE) printf("not written: %s\n", strerror(errno));
            now[step * 2] = p[0];
            if (msync((void *)p, PAGE, MS_INVALIDATE) != 0) printf("msync of a view: %s\n", strerror(errno));
            now[step * 2 + 1] = p[0];
        }
        printf("%-44s %-7s written 2: %d, after msync %d; written 3 by another descriptor: %d, after msync %d; a page not read before: %d\n", where, kinds[k].name, now[0], now[1], now[2], now[3], p[PAGE]);
        munmap((void *)p, 2 * PAGE);
    }
}

static void file(const char *folder)
{
    char path[600];
    int fd, other;
    snprintf(path, sizeof(path), "%s/mapview-%d", folder, (int)getpid());
    fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
    other = open(path, O_RDWR);
    views(folder, fd, other);
    if (fd >= 0) close(fd), unlink(path);
    if (other >= 0) close(other);
}

int main(int argc, char **argv)
{
    char *m;
    int i, fd, r;
    if (argc > 1) for (i = 1; i < argc; i++) file(argv[i]);
    else {
        file("/accounts/1000/shared/misc/megler");
        file("/tmp");
        shm_unlink("/mapview");
        fd = shm_open("/mapview", O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd >= 0) ftruncate(fd, 2 * PAGE);
        views("a memory object", fd, fd);
        if (fd >= 0) close(fd), shm_unlink("/mapview");
    }
    m = (char *)mmap(NULL, 5 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (m == (char *)MAP_FAILED) return 1;
    m[0] = m[2 * PAGE] = 1;
    munmap(m + PAGE, PAGE);
    mprotect(m + 3 * PAGE, PAGE, PROT_NONE);
    errno = 0; r = msync(m, PAGE, MS_ASYNC); printf("msync, MS_ASYNC: a page there %s", said(r));
    errno = 0; r = msync(m + PAGE, PAGE, MS_ASYNC); printf(", one that is not %s", said(r));
    errno = 0; r = msync(m, 3 * PAGE, MS_ASYNC); printf(", three with that one %s", said(r));
    errno = 0; r = msync(m + 3 * PAGE, PAGE, MS_ASYNC); printf(", one nobody may read %s", said(r));
    errno = 0; r = msync(m + 4 * PAGE, PAGE, MS_ASYNC); printf(", one not touched yet %s\n", said(r));
    errno = 0; r = msync(m + PAGE, PAGE, MS_SYNC); printf("msync, MS_SYNC: one that is not there %s", said(r));
    errno = 0; r = msync(m + PAGE, PAGE, MS_INVALIDATE); printf("; MS_INVALIDATE: %s\n", said(r));
    return 0;
}
