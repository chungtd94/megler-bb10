/*
 * What a signal does to the calls of a socket on QNX, whose server is the network's stack: a hundred megabytes over the loopback, received by a thread that is sent a signal every so many microseconds, as the
 * layer's own come (the collector's, the processor's profile). How many recvmsg, sendto and fcntl came back with EINTR, and whether what was received is what was sent when each such call is made again.
 *
 *   sockintr [microseconds between signals, 500] [megabytes, 100]
 */
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static volatile int g_over;
static pthread_t g_reader, g_writer;
static int g_every = 500;
static long long g_all;
static int g_send_intr, g_sends;

static void nothing(int s) { (void)s; }

static void *signals(void *u)
{
    (void)u;
    while (!g_over) {
        usleep((useconds_t)g_every);
        pthread_kill(g_reader, SIGUSR1);
        pthread_kill(g_writer, SIGUSR1);
    }
    return NULL;
}

static unsigned char byte_at(long long at) { return (unsigned char)((at * 2654435761u) >> 13); }

static void *writer(void *u)
{
    const int fd = *(int *)u;
    static unsigned char b[16384];
    long long at = 0;
    while (at < g_all) {
        int n = sizeof(b), k, put = 0;
        for (k = 0; k < n; k++) b[k] = byte_at(at + k);
        while (put < n) {
            const ssize_t r = sendto(fd, b + put, (size_t)(n - put), MSG_NOSIGNAL, NULL, 0);
            g_sends++;
            if (r < 0 && errno == EINTR) { g_send_intr++; continue; }
            if (r <= 0) { printf("sendto: %s\n", strerror(errno)); return NULL; }
            put += (int)r;
        }
        at += n;
    }
    shutdown(fd, SHUT_WR);
    return NULL;
}

int main(int argc, char **argv)
{
    static unsigned char b[16384];
    struct sockaddr_in a;
    socklen_t an = sizeof(a);
    struct sigaction sa;
    struct timespec t0, t1;
    pthread_t s;
    int l, in, out, intr = 0, again = 0, calls = 0, fc = 0, fcs = 0, bad = 0, on = 1;
    long long at = 0;
    if (argc > 1) g_every = atoi(argv[1]);
    g_all = (long long)(argc > 2 ? atoi(argv[2]) : 100) << 20;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = nothing;
    sigaction(SIGUSR1, &sa, NULL);
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    l = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    if (bind(l, (struct sockaddr *)&a, sizeof(a)) || listen(l, 1) || getsockname(l, (struct sockaddr *)&a, &an)) { printf("no socket: %s\n", strerror(errno)); return 1; }
    out = socket(AF_INET, SOCK_STREAM, 0);
    if (connect(out, (struct sockaddr *)&a, sizeof(a))) { printf("connect: %s\n", strerror(errno)); return 1; }
    in = accept(l, NULL, NULL);
    fcntl(in, F_SETFL, O_NONBLOCK);
    g_reader = pthread_self();
    clock_gettime(CLOCK_MONOTONIC, &t0);
    pthread_create(&g_writer, NULL, writer, &out);
    pthread_create(&s, NULL, signals, NULL);
    for (;;) {
        struct iovec v;
        struct msghdr m;
        ssize_t r;
        int k;
        memset(&m, 0, sizeof(m));
        v.iov_base = b;
        v.iov_len = sizeof(b);
        m.msg_iov = &v;
        m.msg_iovlen = 1;
        r = recvmsg(in, &m, MSG_DONTWAIT);
        calls++;
        if (r < 0 && errno == EINTR) { intr++; continue; }
        if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            again++;
            fcs++;
            if (fcntl(in, F_GETFL, 0) < 0 && errno == EINTR) fc++;
            continue;
        }
        if (r <= 0) { if (r < 0) printf("recvmsg: %s\n", strerror(errno)); break; }
        for (k = 0; k < r; k++) if (b[k] != byte_at(at + k)) bad++;
        at += r;
    }
    g_over = 1;
    clock_gettime(CLOCK_MONOTONIC, &t1);
    printf("%lld MB in %.1f s, a signal every %d us: of %d recvmsg %d broken into (%d had nothing yet), of %d sendto %d, of %d fcntl %d; %d bytes wrong, %lld missing\n", at >> 20,
           (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9, g_every, calls, intr, again, g_sends, g_send_intr, fcs, fc, bad, g_all - at);
    return bad || at != g_all;
}
