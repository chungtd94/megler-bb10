/*
 * Whether a file's pages stay in BlackBerry 10's memory once the process that brought them has ended, its view never given back (exit, no munmap: with the last munmap they go):
 *   staying bring <file>...    every page of a view of each looked at in turn
 *   staying ask <file>...      the same, and how many were waited for: those that were not there. The view is left as well, so that asking changes nothing but what was gone
 * The pages of such a file are the phone's to take back whenever it needs memory (pages_clean of /proc/vm/stats, part of vmem_avail), which a copy in shared memory's are not.
 */
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/stat.h>
#include <sys/syspage.h>
#include <unistd.h>

static unsigned free_mb(void) { struct stat s; return stat("/proc", &s) == 0 ? (unsigned)(s.st_size >> 20) : 0; }

int main(int argc, char **argv)
{
    const double us = SYSPAGE_ENTRY(qtime)->cycles_per_sec / 1e6;
    const int ask = argc > 1 && !strcmp(argv[1], "ask");
    const unsigned before = free_mb();
    int i;
    for (i = 2; i < argc; i++) {
        struct stat st;
        const char *name = strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i];
        const int fd = open(argv[i], O_RDONLY);
        size_t at, n = 0, in = 0;
        double t = 0, there = 0, all;
        volatile char sum = 0;
        char *v;
        if (fd < 0 || fstat(fd, &st) != 0 || !st.st_size) { printf("%s: no\n", argv[i]); continue; }
        v = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (v == MAP_FAILED) { printf("%s: no view\n", name); continue; }
        all = ClockCycles() / us;
        for (at = 0; at < (size_t)st.st_size; at += 4096, n++) {
            const unsigned long long c = ClockCycles();
            double d;
            sum += v[at];
            d = (double)(ClockCycles() - c) / us;
            if (d > 60) in++, t += d;
            else there += d;
        }
        all = ClockCycles() / us - all;
        printf("%-34s %6.1f MB in %6.1f ms: %5u of %5u pages waited for, %.0f us each, the others %.1f\n", name, st.st_size / 1048576.0, all / 1000, (unsigned)in, (unsigned)n, in ? t / in : 0,
               n > in ? there / (double)(n - in) : 0);
        close(fd);
    }
    printf("(%s; the phone's available memory %u MB before, %u after)\n", ask ? "asked" : "brought", before, free_mb());
    fflush(stdout);
    _exit(0);
}
