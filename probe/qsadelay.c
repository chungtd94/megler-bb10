/*
 * What QSA says of a playback stream while it is fed as the player feeds it (app/bb10/audio.c: the preferred device, block mode, fragments of 10 ms, five at most):
 * after each write of 10 ms of silence the plugin's status and the channel's own, and the place in the hardware's buffer where one is given; and how much sound was
 * written by then beside the time that went by -- what is written and not yet heard cannot be less than that.
 *
 * And whether the C library's sound calls leave the registers of floating point that a caller may count on (d8 to d15, AAPCS) as they were: snd_pcm_plugin_write
 * does not, where it makes 44100 Hz the hardware's 48000 (the times of this probe's first form came out as nonsense).
 *
 *   qsadelay [writes [each [fragments at most [the write before a pause, its length in ms [so many ms kept ahead by the writer itself [bytes a write]]]]]]
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/asoundlib.h>
#include <time.h>
#include <unistd.h>

static long long now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000ll + t.tv_nsec / 1000;
}

/* d8 to d15 given numbers of their own, and what they hold afterwards. */
static void put(void)
{
    static const unsigned long long v[8] = { 0x1111111111111111ull, 0x2222222222222222ull, 0x3333333333333333ull, 0x4444444444444444ull,
                                             0x5555555555555555ull, 0x6666666666666666ull, 0x7777777777777777ull, 0x8888888888888888ull };
    __asm__ volatile("vldmia %0, {d8-d15}" : : "r"(v) : "d8", "d9", "d10", "d11", "d12", "d13", "d14", "d15");
}
static unsigned changed(void)
{
    unsigned long long v[8];
    unsigned bits = 0, i;
    __asm__ volatile("vstmia %0, {d8-d15}" : : "r"(v) : "memory");
    for (i = 0; i < 8; i++)
        if (v[i] != 0x1111111111111111ull * (i + 1)) bits |= 1u << (8 + i);
    return bits;
}

int main(int argc, char **argv)
{
    const int writes = argc > 1 ? atoi(argv[1]) : 60, rate = 44100;
    static char silence[1764 * 4];
    snd_pcm_t *pcm = NULL;
    snd_pcm_channel_params_t p;
    snd_pcm_channel_setup_t s;
    int card = 0, device = 0, r, i;
    long long written = 0, t0 = 0;
    unsigned spoilt = 0;
    const int each = argc > 2, frags = argc > 3 ? atoi(argv[3]) : 5;
    const int pause_at = argc > 4 ? atoi(argv[4]) : -1, pause_ms = argc > 5 ? atoi(argv[5]) : 0, keep = argc > 6 ? atoi(argv[6]) : 0,
              piece = argc > 7 ? atoi(argv[7]) : 1764;
    long long longest = 0, before_said = 0;
    int last = 0;
    if ((r = snd_pcm_open_preferred(&pcm, &card, &device, SND_PCM_OPEN_PLAYBACK)) < 0) { printf("open: %s\n", snd_strerror(r)); return 1; }
    memset(&p, 0, sizeof(p));
    p.channel = SND_PCM_CHANNEL_PLAYBACK;
    p.mode = SND_PCM_MODE_BLOCK;
    p.start_mode = SND_PCM_START_DATA;
    p.stop_mode = SND_PCM_STOP_ROLLOVER;
    p.format.interleave = 1;
    p.format.format = SND_PCM_SFMT_S16_LE;
    p.format.rate = rate;
    p.format.voices = 2;
    p.buf.block.frag_size = rate / 100 * 4;
    p.buf.block.frags_min = 1;
    p.buf.block.frags_max = frags;
    if ((r = snd_pcm_plugin_params(pcm, &p)) < 0) { printf("params: %s\n", snd_strerror(r)); return 1; }
    memset(&s, 0, sizeof(s));
    s.channel = SND_PCM_CHANNEL_PLAYBACK;
    snd_pcm_plugin_setup(pcm, &s);
    printf("plugin's setup: fragments %d of %d bytes, at least %d, at most %d\n", (int)s.buf.block.frags, (int)s.buf.block.frag_size, (int)s.buf.block.frags_min, (int)s.buf.block.frags_max);
    memset(&s, 0, sizeof(s));
    s.channel = SND_PCM_CHANNEL_PLAYBACK;
    if (snd_pcm_channel_setup(pcm, &s) == 0)
        printf("the channel's: fragments %d of %d bytes, at least %d, at most %d, %d Hz, %d voices, format %d\n", (int)s.buf.block.frags, (int)s.buf.block.frag_size,
               (int)s.buf.block.frags_min, (int)s.buf.block.frags_max, (int)s.format.rate, (int)s.format.voices, (int)s.format.format);
    snd_pcm_plugin_prepare(pcm, SND_PCM_CHANNEL_PLAYBACK);
    for (i = 0; i < writes; i++) {
        snd_pcm_channel_status_t a, b;
        size_t done = 0;
        long long before;
        if (i == pause_at) {
            printf("\n(nothing written for %d ms)\n", pause_ms);
            usleep((useconds_t)pause_ms * 1000);
        }
        /* (Written no sooner than so little is ahead: how it goes when the writer keeps the time itself.) */
        while (keep && i > 8) {
            snd_pcm_channel_status_t k;
            int left;
            memset(&k, 0, sizeof(k));
            k.channel = SND_PCM_CHANNEL_PLAYBACK;
            snd_pcm_plugin_status(pcm, &k);
            left = (int)((unsigned)written - k.scount) / 4 * 10 / (rate / 100) - keep;
            if (left <= 0) break;
            usleep((useconds_t)(left < 5 ? left : 5) * 1000);
        }
        before = now_us();
        long long took, ahead;
        while (done < (size_t)piece) {
            ssize_t w;
            put();
            w = snd_pcm_plugin_write(pcm, silence + done, (size_t)piece - done);
            spoilt |= changed();
            if (w <= 0) break;
            done += (size_t)w;
        }
        if (!t0) t0 = before;
        written += (long long)done;
        memset(&a, 0, sizeof(a));
        memset(&b, 0, sizeof(b));
        a.channel = b.channel = SND_PCM_CHANNEL_PLAYBACK;
        snd_pcm_plugin_status(pcm, &a);
        snd_pcm_channel_status(pcm, &b);
        took = now_us() - before;
        if (i > 12 && took > longest) longest = took;
        (void)before_said;
        ahead = written * 1000000 / 4 / rate - (now_us() - t0);
        /* (Every write in short: what is ahead by the clock and by what QSA has taken from the queue, in ms, and its count of underruns.) */
        if (each) printf("%lld/%lld%s%s", ahead / 1000, (long long)(unsigned)((unsigned)written - a.scount) * 1000 / 4 / rate, a.underrun != last ? "!" : "", i % 20 == 19 ? "\n" : " ");
        else if (i < 12 || i % 20 == 0)
            printf("%3d: wrote %d in %lld us; ahead %lld us | plugin: status %d scount %u frag %d count %d free %d under %d sub %u | channel: scount %u frag %d count %d free %d\n",
                   i, (int)done, took, ahead, (int)a.status, (unsigned)a.scount, (int)a.frag, (int)a.count, (int)a.free, (int)a.underrun, (unsigned)a.subbuffered,
                   (unsigned)b.scount, (int)b.frag, (int)b.count, (int)b.free);
        last = a.underrun;
    }
    printf("\nthe longest write %lld us; %d underruns by QSA's count\n", longest, last);
    printf("registers snd_pcm_plugin_write left other than they were:");
    for (i = 8; i < 16; i++)
        if (spoilt >> i & 1) printf(" d%d", i);
    printf("%s\n", spoilt ? "" : " none");
    snd_pcm_plugin_flush(pcm, SND_PCM_CHANNEL_PLAYBACK);
    snd_pcm_close(pcm);
    return 0;
}
