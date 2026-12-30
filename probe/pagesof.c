/*
 * What of a process is in memory now, page by page (DCMD_PROC_PAGEDATA): pagesof <pid|0 for itself> prints each run of pages as "vaddr size flags paddr" (hex),
 * after a line with how many and how long the question took. With /proc/<pid>/pmap, which says whose each address is, that is what an app really holds: rsv there is
 * what was promised, and rss_* in /proc/<pid>/vmstat stay 0 on BlackBerry 10. Root asks about others.
 */
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/procfs.h>
#include <sys/syspage.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    const double ms = SYSPAGE_ENTRY(qtime)->cycles_per_sec / 1e3;
    char path[64], *touched;
    int pid = argc > 1 ? atoi(argv[1]) : 0, fd, k = 0, i, r;
    size_t room = 200000;
    procfs_mapinfo *m;
    double t;
    if (!pid) {
        pid = getpid();
        touched = mmap(NULL, 1 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, NOFD, 0);
        for (i = 0; i < 40; i++) touched[i * 4096] = 1;
        printf("(its own: 40 of 256 pages touched at %p)\n", touched);
    }
    snprintf(path, sizeof(path), "/proc/%d/as", pid);
    fd = open(path, O_RDONLY);
    m = mmap(NULL, room * sizeof(*m), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, NOFD, 0);
    if (fd < 0 || m == MAP_FAILED) { printf("no %s: %s\n", path, strerror(errno)); return 1; }
    t = ClockCycles() / ms;
    r = devctl(fd, DCMD_PROC_PAGEDATA, m, room * sizeof(*m), &k);
    t = ClockCycles() / ms - t;
    printf("pages of %d: %d runs, %.1f ms, %s\n", pid, k, t, strerror(r));
    if (r != EOK) return 1;
    for (i = 0; i < k && (size_t)i < room; i++)
        printf("%llx %llx %x %llx\n", (long long)m[i].vaddr, (long long)m[i].size, (unsigned)m[i].flags, (long long)m[i].paddr);
    return 0;
}
