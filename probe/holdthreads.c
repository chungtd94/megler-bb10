/*
 * Whether the kernel holds a process's threads where they are and lets them go on, as a compile that gives way to an app in front asks for (app/bb10/aot.c, player_compile_rests): five that
 * count, write a file, allocate and wait on a condition; held for a second three times, with the memory the phone has to give before, meanwhile and after.
 */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>

static volatile unsigned g_n[5];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;

static void *run(void *arg)
{
    const int k = (int)(size_t)arg;
    char path[64], b[4096];
    int fd = -1;
    memset(b, k, sizeof(b));
    snprintf(path, sizeof(path), "/tmp/holdthreads.%d.%d", (int)getpid(), k);
    if (k == 1) { fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600); unlink(path); }
    for (;;) {
        if (k == 1) { pwrite(fd, b, sizeof(b), (off_t)(g_n[k] % 256) * 4096); }
        else if (k == 2) { void *p = malloc(100000 + g_n[k] % 5000); memset(p, 1, 4096); free(p); }
        else if (k == 3) {
            struct timespec t;
            clock_gettime(CLOCK_REALTIME, &t);
            t.tv_nsec += 1000000;
            if (t.tv_nsec >= 1000000000) t.tv_nsec -= 1000000000, t.tv_sec++;
            pthread_mutex_lock(&g_lock);
            pthread_cond_timedwait(&g_cond, &g_lock, &t);
            pthread_mutex_unlock(&g_lock);
        } else if (k == 4) usleep(1000);
        g_n[k]++;
    }
    return NULL;
}

int main(void)
{
    int i, k;
    for (k = 0; k < 5; k++) {
        pthread_t t;
        pthread_create(&t, NULL, run, (void *)(size_t)k);
    }
    for (i = 0; i < 3; i++) {
        unsigned a[5], b[5], c[5];
        struct stat s;
        int held, on;
        usleep(500000);
        held = ThreadCtl(_NTO_TCTL_THREADS_HOLD, 0);
        for (k = 0; k < 5; k++) a[k] = g_n[k];
        usleep(1000000);
        for (k = 0; k < 5; k++) b[k] = g_n[k];
        stat("/proc", &s);
        on = ThreadCtl(_NTO_TCTL_THREADS_CONT, 0);
        usleep(500000);
        for (k = 0; k < 5; k++) c[k] = g_n[k];
        printf("held %d, let go %d (%s): counted meanwhile %u %u %u %u %u, after it %u %u %u %u %u; %u MB to give\n", held, on, held == -1 ? strerror(errno) : "fine", b[0] - a[0], b[1] - a[1],
               b[2] - a[2], b[3] - a[3], b[4] - a[4], c[0] - b[0], c[1] - b[1], c[2] - b[2], c[3] - b[3], c[4] - b[4], (unsigned)(s.st_size >> 20));
    }
    _exit(0);
}
