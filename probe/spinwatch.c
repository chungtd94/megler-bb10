/*
 * Who keeps the phone's processors from everybody else: an app's threads looked at every half a second by their processor time; where two of them (or one) have had nearly all of it for a
 * second or more, the list, and what each of them does: its registers and the code its stack points into, some times over. For a stall that is over before anybody could look (SSH itself is kept waiting
 * meanwhile): to be run above all else, `on -p 25`.
 *
 *   spinwatch <pid, or 0: the player that comes next> <seconds> [percent of a core, 165] [times each, 8] [how many such moments, 3] [half seconds in a row, 2]
 */
#define main stackof_main
#include "stackof.c"
#undef main
#include <stdbool.h>
#include <time.h>

#define MOST 1600
typedef struct { unsigned long long was; unsigned took; int prio, real, state, policy; char name[40]; } thread_said;
static thread_said g_t[MOST];

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

static void name_of(int pid, int tid, char *out, size_t size)
{
    struct { struct _thread_name n; char b[128]; } nm;
    memset(&nm, 0, sizeof(nm));
    nm.n.new_name_len = -1;
    nm.n.name_buf_len = sizeof(nm.b);
    out[0] = 0;
    if (ThreadCtlExt(pid, tid, _NTO_TCTL_NAME, &nm) == -1) snprintf(out, size, "(%s)", strerror(errno));
    else snprintf(out, size, "%s", nm.n.name_buf);
}

static int look(int fd)
{
    procfs_status st;
    int n = 0, last = 0;
    memset(&st, 0, sizeof(st));
    for (st.tid = 1; st.tid < MOST && devctl(fd, DCMD_PROC_TIDSTATUS, &st, sizeof(st), 0) == EOK; st.tid++) {
        thread_said *t = &g_t[st.tid];
        for (; last < st.tid; last++) g_t[last].took = 0;
        last = st.tid + 1;
        n = st.tid;
        t->took = t->was && st.sutime > t->was ? (unsigned)((st.sutime - t->was) / 1000) : 0;
        t->was = st.sutime ? st.sutime : 1;
        t->prio = st.priority;
        t->real = st.real_priority;
        t->state = st.state;
        t->policy = st.policy;
    }
    return n;
}

static void stack_of(int fd, int tid, int times, unsigned *w, int kb)
{
    int k, i;
    for (k = 0; k < times; k++) {
        procfs_status st;
        procfs_greg g;
        procfs_run r;
        pthread_t t = tid;
        int got = 0, said = 0;
        memset(&g, 0, sizeof(g));
        if (devctl(fd, DCMD_PROC_STOP, &st, sizeof(st), 0) != EOK) { printf("not stopped: %s\n", strerror(errno)); return; }
        if (devctl(fd, DCMD_PROC_CURTHREAD, &t, sizeof(t), 0) == EOK && devctl(fd, DCMD_PROC_GETGREG, &g, sizeof(g), 0) == EOK)
            for (got = 0; got < kb * 1024; got += 1024)
                if (lseek(fd, (off_t)(g.arm.gpr[13] + got), SEEK_SET) < 0 || read(fd, (char *)w + got, 1024) != 1024) break;
        memset(&r, 0, sizeof(r));
        devctl(fd, DCMD_PROC_RUN, &r, sizeof(r), 0);
        printf("== %d.%d r0 %x r1 %x r2 %x r3 %x r7 %x r12 %x\n", tid, k, g.arm.gpr[0], g.arm.gpr[1], g.arm.gpr[2], g.arm.gpr[3], g.arm.gpr[7], g.arm.gpr[12]);
        say("pc", g.arm.gpr[15] | ((g.arm.spsr >> 5) & 1));
        say("lr", g.arm.gpr[14]);
        for (i = 0; i < got / 4 && said < 60; i++) {
            const place *p = w[i] < 0x10000 ? NULL : place_of(w[i] & ~1u);
            char at[16];
            if (!p || !((p->prot & 4) || ((w[i] & 1) && (strstr(p->path, "classes.") || strstr(p->path, ".odex") || strstr(p->path, ".oat") || strstr(p->path, ".so"))))) continue;
            snprintf(at, sizeof(at), "sp+%x", i * 4);
            say(at, w[i]);
            said++;
        }
        usleep(7000);
    }
}

int main(int argc, char **argv)
{
    int pid = argc > 1 ? atoi(argv[1]) : 0;
    const int seconds = argc > 2 ? atoi(argv[2]) : 60, much = argc > 3 ? atoi(argv[3]) : 165, times = argc > 4 ? atoi(argv[4]) : 8;
    const int row = argc > 6 ? atoi(argv[6]) : 2;
    int moments = argc > 5 ? atoi(argv[5]) : 3, fd = -1, n, i, k, hot = 0;
    unsigned *w = (unsigned *)malloc(24 * 1024);
    const double began = now_ms();
    double at = began, before;
    char path[64];
    while (!pid && now_ms() - began < seconds * 1e3) { pid = pid_of("megler-player"); if (!pid) usleep(200000); }
    snprintf(path, sizeof(path), "/proc/%d/as", pid);
    if ((fd = open(path, O_RDWR)) < 0) { printf("no process %d\n", pid); return 1; }
    printf("process %d\n", pid);
    before = now_ms();
    n = look(fd);
    printf("a look at %d threads takes %.1f ms\n", n, now_ms() - before);
    fflush(stdout);
    while (moments > 0 && now_ms() - began < seconds * 1e3) {
        int a = 0, b = 0;
        double span;
        usleep(500000);
        before = at;
        at = now_ms();
        span = at - before;
        if (!(n = look(fd))) { printf("the process ended\n"); break; }
        for (i = 1; i <= n; i++) {
            if (g_t[i].took > g_t[a].took) { b = a; a = i; }
            else if (i != a && g_t[i].took > g_t[b].took) b = i;
        }
        if ((g_t[a].took + g_t[b].took) / 10.0 / span < much) { hot = 0; continue; }
        if (++hot < row) continue;
        hot = 0;
        moments--;
        printf("---- after %.1f s: threads %d and %d had %.0f %% and %.0f %% of a core for %.0f ms, %d threads\n", (at - began) / 1e3, a, b, g_t[a].took / 10.0 / span, g_t[b].took / 10.0 / span, span, n);
        for (i = 1; i <= n; i++) {
            if (g_t[i].took / 10.0 / span < 0.4) continue;
            name_of(pid, i, g_t[i].name, sizeof(g_t[i].name));
            printf("  %4d %-20s %6.1f %%  priority %d (its own %d), policy %d, state %d\n", i, g_t[i].name, g_t[i].took / 10.0 / span, g_t[i].prio, g_t[i].real, g_t[i].policy, g_t[i].state);
        }
        fflush(stdout);
        g_n = 0;
        places(pid);
        stack_of(fd, a, times, w, 24);
        if (b) stack_of(fd, b, times, w, 24);
        for (i = 1, k = 0; i <= n && k < 6; i++)
            if (i != a && i != b && g_t[i].took / 10.0 / span >= 1.0) { stack_of(fd, i, 1, w, 24); k++; }
        fflush(stdout);
        look(fd);
        at = now_ms();
    }
    return 0;
}
