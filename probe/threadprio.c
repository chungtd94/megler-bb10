/*
 * The priority of one thread of a running process set from outside (root): threadprio <pid> <tid> <priority>. To see whether an app that does not answer is one whose thread for the screen's events
 * stands below all the others (TikTok Lite on the Leap, 2026-12-29).
 */
#include <errno.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>

int main(int c, char **v)
{
    struct sched_param was, p;
    int policy;
    if (c < 4) return 2;
    policy = SchedGet(atoi(v[1]), atoi(v[2]), &was);
    if (policy < 0) { printf("no such thread: %s\n", strerror(errno)); return 1; }
    printf("it was at %d (now %d), policy %d\n", was.sched_priority, was.sched_curpriority, policy);
    memset(&p, 0, sizeof(p));
    p.sched_priority = atoi(v[3]);
    if (SchedSet(atoi(v[1]), atoi(v[2]), SCHED_RR, &p) == -1) { printf("not set: %s\n", strerror(errno)); return 1; }
    policy = SchedGet(atoi(v[1]), atoi(v[2]), &was);
    printf("it is at %d, policy %d\n", was.sched_priority, policy);
    return 0;
}
