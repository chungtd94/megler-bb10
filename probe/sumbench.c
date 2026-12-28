/*
 * What looking through a mapping's bytes costs on this phone: the sum of a write-back's chunk (bionic/mg_libc_mem.c, chunk_sum), memcpy, memcmp.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64;
#define MG_PAGE 4096u
static u64 chunk_sum(const u8 *base, u32 have, size_t n)
{
    u64 a = 0x243F6A8885A308D3ull ^ n, b = 0x13198A2E03707344ull ^ have, c = 0xA4093822299F31D0ull, d = 0x082EFA98EC4E6C89ull;
    size_t page;
#define SUM_IN(h, w) (h ^= (w), h = (h << 23 | h >> 41) * 0x9E3779B97F4A7C15ull)
    for (page = 0; page * MG_PAGE < n; page++) {
        const u8 *at = base + page * MG_PAGE;
        size_t left = n - page * MG_PAGE < MG_PAGE ? n - page * MG_PAGE : MG_PAGE;
        u64 w[4];
        if (!(have & (1u << page))) continue;
        for (; left; at += sizeof(w)) {
            const size_t now = left < sizeof(w) ? left : sizeof(w);
            if (now < sizeof(w)) memset(w, 0, sizeof(w));
            memcpy(w, at, now);
            SUM_IN(a, w[0]);
            SUM_IN(b, w[1]);
            SUM_IN(c, w[2]);
            SUM_IN(d, w[3]);
            left -= now;
        }
    }
    SUM_IN(a, b);
    SUM_IN(a, c);
    SUM_IN(a, d);
    a ^= a >> 32;
    return a ? a : 1;
}
#include <arm_neon.h>
static u64 chunk_sum_neon(const u8 *base, u32 have, size_t n)
{
    static const u32 k[4][4] = { { 0x243F6A88u, 0x85A308D3u, 0x13198A2Eu, 0x03707344u }, { 0xA4093822u, 0x299F31D0u, 0x082EFA98u, 0xEC4E6C89u },
                                 { 0x452821E6u, 0x38D01377u, 0xBE5466CFu, 0x34E90C6Cu }, { 0xC0AC29B7u, 0xC97C50DDu, 0x3F84D5B5u, 0xB5470917u } };
    uint32x4_t k0 = vld1q_u32(k[0]), k1 = vld1q_u32(k[1]), k2 = vld1q_u32(k[2]), k3 = vld1q_u32(k[3]);
    const uint32x4_t next = vdupq_n_u32(0x9E3779B1u);
    uint64x2_t a = vreinterpretq_u64_u32(k3), b = vreinterpretq_u64_u32(k2), c = vreinterpretq_u64_u32(k1), d = vreinterpretq_u64_u32(k0);
    u64 out[8], h = 0x9E3779B97F4A7C15ull ^ n ^ (u64)have << 32;
    size_t page; int i;
#define LANE(acc, key, at) { const uint32x4_t w = vld1q_u32((const u32 *)(const void *)(at)); const uint64x2_t x = vreinterpretq_u64_u32(veorq_u32(w, key)); const uint64x2_t v = vreinterpretq_u64_u32(w); \
        acc = vaddq_u64(vmlal_u32(acc, vmovn_u64(x), vshrn_n_u64(x, 32)), vextq_u64(v, v, 1)); key = vaddq_u32(key, next); }
    for (page = 0; page * MG_PAGE < n; page++) {
        const u8 *at = base + page * MG_PAGE;
        size_t left = n - page * MG_PAGE < MG_PAGE ? n - page * MG_PAGE : MG_PAGE;
        u8 last[64];
        if (!(have & (1u << page))) continue;
        for (; left; at += 64) {
            if (left < 64) {
                memset(last, 0, 64);
                memcpy(last, at, left);
                at = last;
                left = 64;
            }
            __builtin_prefetch(at + 320);
            LANE(a, k0, at);
            LANE(b, k1, at + 16);
            LANE(c, k2, at + 32);
            LANE(d, k3, at + 48);
            left -= 64;
        }
    }
    vst1q_u64(out, a); vst1q_u64(out + 2, b); vst1q_u64(out + 4, c); vst1q_u64(out + 6, d);
    for (i = 0; i < 8; i++) SUM_IN(h, out[i]);
    h ^= h >> 32;
    return h ? h : 1;
}
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
int main(void)
{
    const size_t all = 16u << 20;
    u8 *p = malloc(all), *q = malloc(65536);
    u64 x = 0; double t; size_t i; int k, r = 0;
    for (i = 0; i < all; i++) p[i] = (u8)(i * 31 + (i >> 9));
    for (k = 0; k < 3; k++) {
        t = now(); for (i = 0; i < all; i += 65536) x += chunk_sum(p + i, 0xffff, 65536); t = now() - t;
        printf("  sum     %6.1f us a chunk of 64 KB\n", t * 1000 / (all / 65536));
        t = now(); for (i = 0; i < all; i += 65536) x += chunk_sum_neon(p + i, 0xffff, 65536); t = now() - t;
        printf("  by NEON %6.1f us\n", t * 1000 / (all / 65536));
        t = now(); for (i = 0; i < all; i += 65536) memcpy(q, p + i, 65536); t = now() - t;
        printf("  memcpy  %6.1f us\n", t * 1000 / (all / 65536));
        t = now(); for (i = 0; i < all; i += 65536) { memcpy(q, p + i, 65536); r += memcmp(q, p + i, 65536); } t = now() - t;
        printf("  and memcmp  %6.1f us\n", t * 1000 / (all / 65536));
    }
    return (int)(x + r) & 1;
}
