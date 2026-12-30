/*
 * How many streams the phone plays at once: opened one after another, as the player opens its own (app/bb10/audio.c), until one is refused; and how long an opening takes. Silent.
 *
 *   qsachannels [at most, 40]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/asoundlib.h>
#include <time.h>

static long long now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000ll + t.tv_nsec / 1000;
}

int main(int argc, char **argv)
{
    static snd_pcm_t *open[64];
    const int most = argc > 1 && atoi(argv[1]) < 64 ? atoi(argv[1]) : 40;
    int n, k;
    for (n = 0; n < most; n++) {
        snd_pcm_channel_params_t p;
        int card = 0, device = 0, r;
        const long long t = now_us();
        long long t1;
        if ((r = snd_pcm_open_preferred(&open[n], &card, &device, SND_PCM_OPEN_PLAYBACK)) < 0) { printf("%d open; the next is not opened: %s\n", n, snd_strerror(r)); break; }
        t1 = now_us();
        memset(&p, 0, sizeof(p));
        p.channel = SND_PCM_CHANNEL_PLAYBACK;
        p.mode = SND_PCM_MODE_BLOCK;
        p.start_mode = SND_PCM_START_GO;
        p.stop_mode = SND_PCM_STOP_ROLLOVER;
        p.format.interleave = 1;
        p.format.format = SND_PCM_SFMT_S16_LE;
        p.format.rate = 44100;
        p.format.voices = 2;
        p.buf.block.frag_size = 1764;
        p.buf.block.frags_min = 1;
        p.buf.block.frags_max = 8;
        if ((r = snd_pcm_plugin_params(open[n], &p)) < 0) {
            printf("%d open on card %d, device %d; the next is refused: %s, why %u\n", n, card, device, snd_strerror(r), (unsigned)p.why_failed);
            snd_pcm_close(open[n]);
            break;
        }
        snd_pcm_plugin_prepare(open[n], SND_PCM_CHANNEL_PLAYBACK);
        printf("%d: opened in %.1f ms, made in %.1f\n", n + 1, (double)(t1 - t) / 1e3, (double)(now_us() - t1) / 1e3);
    }
    for (k = 0; k < n; k++) snd_pcm_close(open[k]);
    return 0;
}
