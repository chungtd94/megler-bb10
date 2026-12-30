/*
 * A file's copy in shared memory (mg_ram_files_root) given back while the app that has it mapped goes on: the file's own view put in its place, at the same address
 * (mmap, MAP_FIXED). Whether a thread that reads there meanwhile ever finds nothing or another byte, how long one takes, what of the phone's memory comes back once the
 * object has no name and no view, and what a page costs afterwards.   backtofile <a file of some MB> [turns]
 */
#include <fcntl.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/stat.h>
#include <sys/syspage.h>
#include <time.h>
#include <unistd.h>

static volatile const unsigned char *g_at;
static size_t g_pages;
static uint32_t *g_sum;
static volatile int g_stop;
static volatile unsigned g_reads, g_wrong, g_faults;
static double ms_of;
static double ms(void) { return ClockCycles() / ms_of; }
static unsigned free_mb(void) { struct stat s; return stat("/proc", &s) == 0 ? (unsigned)(s.st_size >> 20) : 0; }

static uint32_t sum_of(const volatile unsigned char *p)
{
    const volatile uint32_t *w = (const volatile uint32_t *)p;
    uint32_t s = 0;
    int i;
    for (i = 0; i < 1024; i += 64) s = s * 31 + w[i];
    return s;
}

static __thread sigjmp_buf g_back;
static void on_fault(int sig, siginfo_t *si, void *u)
{
    (void)sig; (void)si; (void)u;
    __sync_add_and_fetch(&g_faults, 1);
    siglongjmp(g_back, 1);
}

static void *reader(void *arg)
{
    uint32_t x = (uint32_t)(uintptr_t)arg * 2654435761u + 1;
    while (!g_stop) {
        size_t p;
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        p = x % g_pages;
        if (sigsetjmp(g_back, 1)) continue;
        if (sum_of(g_at + p * 4096) != g_sum[p]) __sync_add_and_fetch(&g_wrong, 1);
        g_reads++;
    }
    return NULL;
}

int main(int argc, char **argv)
{
    const int turns = argc > 2 ? atoi(argv[2]) : 40;
    struct sigaction sa;
    struct stat st;
    pthread_t t[2];
    double t0, copied, there = 0, back = 0, there_most = 0, back_most = 0;
    unsigned before, with, without;
    char *copy;
    size_t i;
    int fd, shm, k;
    ms_of = SYSPAGE_ENTRY(qtime)->cycles_per_sec / 1e3;
    setbuf(stdout, NULL);
    fd = argc > 1 ? open(argv[1], O_RDONLY) : -1;
    if (fd < 0 || fstat(fd, &st) != 0 || st.st_size < 1 << 20) { printf("no such file\n"); return 1; }
    g_pages = (size_t)st.st_size / 4096;
    before = free_mb();
    shm = shm_open("/megler-probe-backtofile", O_RDWR | O_CREAT | O_EXCL, 0600);
    if (shm < 0 || ftruncate(shm, st.st_size) != 0) { printf("no shared memory\n"); return 1; }
    copy = mmap(NULL, (size_t)st.st_size, PROT_READ | PROT_WRITE, MAP_SHARED, shm, 0);
    t0 = ms();
    for (i = 0; i < (size_t)st.st_size;) { ssize_t n = pread(fd, copy + i, (size_t)st.st_size - i < 262144 ? (size_t)st.st_size - i : 262144, (off_t)i); if (n <= 0) break; i += (size_t)n; }
    copied = ms() - t0;
    g_sum = malloc(g_pages * 4);
    for (i = 0; i < g_pages; i++) g_sum[i] = sum_of((unsigned char *)copy + i * 4096);
    munmap(copy, (size_t)st.st_size);
    g_at = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_SHARED, shm, 0);
    with = free_mb();
    printf("%s, %.1f MB: copied in %.0f ms; the phone's free memory %u MB before, %u with the copy\n", strrchr(argv[1], '/') + 1, st.st_size / 1048576.0, copied, before, with);
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_fault;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    for (k = 0; k < 2; k++) pthread_create(&t[k], NULL, reader, (void *)(uintptr_t)(k + 1));
    for (k = 0; k < turns; k++) {
        double d;
        usleep(20000);
        t0 = ms();
        if (mmap((void *)g_at, (size_t)st.st_size, PROT_READ, MAP_SHARED | MAP_FIXED, fd, 0) != (void *)g_at) { printf("no view of the file\n"); break; }
        d = ms() - t0; back += d; if (d > back_most) back_most = d;
        usleep(20000);
        t0 = ms();
        if (k + 1 < turns && mmap((void *)g_at, (size_t)st.st_size, PROT_READ, MAP_SHARED | MAP_FIXED, shm, 0) != (void *)g_at) { printf("no view of the copy\n"); break; }
        d = ms() - t0; there += d; if (d > there_most) there_most = d;
    }
    g_stop = 1;
    for (k = 0; k < 2; k++) pthread_join(t[k], NULL);
    printf("%d turns: the file's view put there in %.2f ms (%.2f at most), the copy's in %.2f (%.2f); %u reads meanwhile, %u of another byte, %u faults\n", turns, back / turns, back_most,
           there / turns, there_most, g_reads, g_wrong, g_faults);
    with = free_mb();
    shm_unlink("/megler-probe-backtofile");
    close(shm);
    usleep(300000);
    without = free_mb();
    printf("the copy without a name and a view: %u MB free, %u before that\n", without, with);
    t0 = ms();
    for (i = 0, k = 0; i < g_pages; i += 7, k++) if (sum_of(g_at + i * 4096) != g_sum[i]) g_wrong++;
    printf("%d pages of the file here and there: %.2f ms each; %u of another byte in all\n", k, (ms() - t0) / k, g_wrong);
    return 0;
}
