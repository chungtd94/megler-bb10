/*
 * What keeps an app busy that does not answer any more, from outside: its threads by the processor time they took over a second, and the stacks of the busiest (and of those named), the maps
 * read once. (stackof looks at one thread, and reads the maps for each: ten seconds of a large app's.)
 *
 *   busyof <pid> [ms between, 1000] [how many of the busiest, 3] [times each, 5] [a part of another thread's name]...
 */
#define main stackof_main
#include "stackof.c"
#undef main
#include <stdbool.h>
#include <time.h>

#define MOST 1200
typedef struct { unsigned long long was, took; int prio, real, state, policy; char name[40]; } thread_said;
static thread_said g_t[MOST];

static int look(int fd, int pid, bool first)
{
    procfs_status st;
    int n = 0;
    memset(&st, 0, sizeof(st));
    for (st.tid = 1; st.tid < MOST && devctl(fd, DCMD_PROC_TIDSTATUS, &st, sizeof(st), 0) == EOK; st.tid++) {
        thread_said *t = &g_t[st.tid];
        n = st.tid;
        if (first) t->was = st.sutime;
        else t->took = st.sutime > t->was ? st.sutime - t->was : 0;
        t->prio = st.priority;
        t->real = st.real_priority;
        t->state = st.state;
        t->policy = st.policy;
        if (first) {
            struct { struct _thread_name n; char b[128]; } nm;
            memset(&nm, 0, sizeof(nm));
            nm.n.new_name_len = -1;
            nm.n.name_buf_len = sizeof(nm.b);
            if (ThreadCtlExt(pid, st.tid, _NTO_TCTL_NAME, &nm) != -1) snprintf(t->name, sizeof(t->name), "%s", nm.n.name_buf);
        }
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
        for (i = 0; i < got / 4 && said < 70; i++) {
            const place *p = w[i] < 0x10000 ? NULL : place_of(w[i] & ~1u);
            char at[16];
            if (!p || !((p->prot & 4) || ((w[i] & 1) && (strstr(p->path, "classes.") || strstr(p->path, ".odex") || strstr(p->path, ".oat") || strstr(p->path, ".so"))))) continue;
            snprintf(at, sizeof(at), "sp+%x", i * 4);
            say(at, w[i]);
            said++;
        }
        usleep(23000);
    }
}

int main(int argc, char **argv)
{
    const int pid = argc > 1 ? atoi(argv[1]) : 0, ms = argc > 2 ? atoi(argv[2]) : 1000, most = argc > 3 ? atoi(argv[3]) : 3, times = argc > 4 ? atoi(argv[4]) : 5;
    unsigned *w = (unsigned *)malloc(32 * 1024);
    char path[64];
    int fd, n, i, k, order[MOST];
    if (!pid) return 1;
    snprintf(path, sizeof(path), "/proc/%d/as", pid);
    if ((fd = open(path, O_RDWR)) < 0) { printf("no process %d\n", pid); return 1; }
    look(fd, pid, true);
    usleep(ms * 1000);
    n = look(fd, pid, false);
    for (i = 0; i < n; i++) order[i] = i + 1;
    for (i = 1; i < n; i++)
        for (k = i; k > 0 && g_t[order[k]].took > g_t[order[k - 1]].took; k--) { const int s = order[k]; order[k] = order[k - 1]; order[k - 1] = s; }
    printf("%d threads; by their time in %d ms\n", n, ms);
    for (i = 0; i < n && i < 14; i++) {
        const thread_said *t = &g_t[order[i]];
        if (!t->took) break;
        printf("  %4d %-18s %6.1f %%  priority %d (its own %d), policy %d, state %d\n", order[i], t->name, (double)t->took / 1e4 / ms, t->prio, t->real, t->policy, t->state);
    }
    fflush(stdout);
    places(pid);
    for (i = 0; i < most && i < n; i++) stack_of(fd, order[i], times, w, 32);
    for (k = 5; k < argc; k++)
        for (i = 1; i <= n; i++)
            if (strstr(g_t[i].name, argv[k])) { printf("-- %s\n", g_t[i].name); stack_of(fd, i, 1, w, 32); break; }
    return 0;
}
