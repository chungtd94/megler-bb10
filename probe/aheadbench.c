/*
 * A long file summed in reads of 8 KB, as Google Play services' check of the phone sums their own APK: with what core/src/host/mg_file_ahead.h reads ahead of the reader, its
 * next piece read by a thread meanwhile or not.
 *
 *   aheadbench <a file of 100 MB or more> [<MB of it, 100>]
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t i32;
typedef int64_t i64;
#define MG_PAGE 4096
#define MG_HOSTCB
#define BEFORE_SYSTEM_WRITE(p, n) do { } while (0)
static u64 mg_time_monotonic_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (u64)t.tv_sec * 1000000000ull + (u64)t.tv_nsec;
}
static i32 mg_atomic_add(volatile i32 *p, i32 n) { return __sync_fetch_and_add(p, n); }
typedef struct mg_thread { pthread_t t; } mg_thread;
static void (*g_fn)(void *);
static void *started(void *p) { g_fn(p); return NULL; }
static mg_thread *mg_thread_start(void (*fn)(void *), void *arg, size_t stack, const char *name)
{
    static mg_thread t;
    (void)stack; (void)name;
    g_fn = fn;
    return pthread_create(&t.t, NULL, started, arg) ? NULL : &t;
}
static void mg_thread_detach(mg_thread *t) { pthread_detach(t->t); }
static void touch_new(void *p, size_t n) { size_t at; for (at = 0; at < n; at += MG_PAGE) ((volatile u8 *)p)[at] = 0; }
static u32 g_copies;
#include "../core/src/host/mg_file_ahead.h"

static const u32 K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
static u32 h[8];
#define R(x, n) ((x) >> (n) | (x) << (32 - (n)))
static void sum(const u8 *p, size_t n)
{
    for (; n >= 64; p += 64, n -= 64) {
        u32 w[64], s[8];
        int i;
        for (i = 0; i < 16; i++) w[i] = (u32)p[4 * i] << 24 | (u32)p[4 * i + 1] << 16 | (u32)p[4 * i + 2] << 8 | p[4 * i + 3];
        for (; i < 64; i++) w[i] = w[i - 16] + (R(w[i - 15], 7) ^ R(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (R(w[i - 2], 17) ^ R(w[i - 2], 19) ^ w[i - 2] >> 10);
        memcpy(s, h, sizeof(s));
        for (i = 0; i < 64; i++) {
            const u32 a = s[7] + (R(s[4], 6) ^ R(s[4], 11) ^ R(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i];
            const u32 b = (R(s[0], 2) ^ R(s[0], 13) ^ R(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
            memmove(s + 1, s, 28);
            s[4] += a;
            s[0] = a + b;
        }
        for (i = 0; i < 8; i++) h[i] += s[i];
    }
}

static void pass(const char *what, const char *path, u64 size, bool next, bool summed)
{
    static u8 b[8192];
    file_ahead a;
    struct rusage r0, r1;
    const int fd = open(path, O_RDONLY);
    u64 at = 0, t;
    memset(&a, 0, sizeof(a));
    memset(h, 7, sizeof(h));
    g_next_off = !next;
    getrusage(RUSAGE_SELF, &r0);
    t = mg_time_monotonic_ns();
    while (at < size) {
        i64 r = ahead_from(&a, fd, b, sizeof(b), at, 0);
        if (r <= 0) break;
        if (summed) sum(b, (size_t)r);
        at += (u64)r;
    }
    t = mg_time_monotonic_ns() - t;
    getrusage(RUSAGE_SELF, &r1);
    ahead_gone(&a);
    close(fd);
    printf("%-40s %6.0f ms, %5.1f MB/s; %5.0f ms of the processors' time here (%08x)\n", what, t / 1e6, at * 1e3 / t,
           (r1.ru_utime.tv_sec - r0.ru_utime.tv_sec + r1.ru_stime.tv_sec - r0.ru_stime.tv_sec) * 1e3 + (r1.ru_utime.tv_usec - r0.ru_utime.tv_usec + r1.ru_stime.tv_usec - r0.ru_stime.tv_usec) / 1e3, (unsigned)h[0]);
}

int main(int argc, char **argv)
{
    const u64 size = (argc > 2 ? strtoull(argv[2], NULL, 10) : 100) * 1000000;
    static u8 b[1 << 20];
    u64 t;
    int i;
    if (argc < 2) return 1;
    t = mg_time_monotonic_ns();
    for (i = 0; i < 10; i++) sum(b, sizeof(b));
    t = mg_time_monotonic_ns() - t;
    printf("the sum alone: %.1f MB/s\n", 10.0 * sizeof(b) * 1e3 / t);
    pass("read alone, 64 KB at once", argv[1], size, false, false);
    pass("read and summed in turns", argv[1], size, false, true);
    pass("the next piece read meanwhile", argv[1], size, true, true);
    pass("read and summed in turns, again", argv[1], size, false, true);
    pass("the next piece read meanwhile, again", argv[1], size, true, true);
    return 0;
}
