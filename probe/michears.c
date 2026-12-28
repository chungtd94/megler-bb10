/*
 * michears [rate] [channels] [seconds]: what the phone's microphone gives an app that opens it as Megler does (app/bb10/devices.c, m_start): how loud each fifth of a second is, when the
 * first sample that is not zero comes after the opening, and how long each read waited. A recording begun by an app has none of what was said before that.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/asoundlib.h>

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000 + (double)t.tv_nsec / 1e6;
}

int main(int argc, char **argv)
{
    const int rate = argc > 1 ? atoi(argv[1]) : 16000, channels = argc > 2 ? atoi(argv[2]) : 1, seconds = argc > 3 ? atoi(argv[3]) : 3;
    static short buf[2 * 48000];
    snd_pcm_t *mic = NULL;
    snd_pcm_channel_params_t p;
    snd_pcm_channel_setup_t setup;
    int card = 0, device = 0, r, max = 0, all = 0, reads = 0;
    long long frames = 0, said = 0;
    double sum = 0, longest = 0, first = -1, t0 = now_ms();
    if ((r = snd_pcm_open_preferred(&mic, &card, &device, SND_PCM_OPEN_CAPTURE)) < 0) {
        printf("no microphone: %s\n", snd_strerror(r));
        return 1;
    }
    memset(&p, 0, sizeof(p));
    p.channel = SND_PCM_CHANNEL_CAPTURE;
    p.mode = SND_PCM_MODE_BLOCK;
    p.start_mode = SND_PCM_START_DATA;
    p.stop_mode = SND_PCM_STOP_ROLLOVER;
    p.format.interleave = 1;
    p.format.format = SND_PCM_SFMT_S16_LE;
    p.format.rate = rate;
    p.format.voices = channels;
    p.buf.block.frag_size = rate / 50 * 2 * channels;
    p.buf.block.frags_min = 1;
    p.buf.block.frags_max = 8;
    if ((r = snd_pcm_plugin_params(mic, &p)) < 0) {
        printf("refused: %s, why %u\n", snd_strerror(r), p.why_failed);
        return 1;
    }
    memset(&setup, 0, sizeof(setup));
    setup.channel = SND_PCM_CHANNEL_CAPTURE;
    snd_pcm_plugin_setup(mic, &setup);
    snd_pcm_plugin_prepare(mic, SND_PCM_CHANNEL_CAPTURE);
    printf("card %d device %d, %d Hz, %d channels, %d fragments of %d bytes; open after %.0f ms\n", card, device, rate, channels, (int)setup.buf.block.frags, (int)setup.buf.block.frag_size, now_ms() - t0);
    while (frames < (long long)rate * seconds) {
        const double t = now_ms();
        const int want = setup.buf.block.frag_size > 0 && setup.buf.block.frag_size <= (int)sizeof(buf) ? setup.buf.block.frag_size : 2048;
        const int n = (int)snd_pcm_plugin_read(mic, buf, (size_t)want);
        int i;
        if (now_ms() - t > longest) longest = now_ms() - t;
        if (n <= 0) {
            snd_pcm_channel_status_t st;
            memset(&st, 0, sizeof(st));
            st.channel = SND_PCM_CHANNEL_CAPTURE;
            snd_pcm_plugin_status(mic, &st);
            printf("  a read of %d (errno %d), the stream's state %d: made ready again\n", n, errno, st.status);
            snd_pcm_plugin_prepare(mic, SND_PCM_CHANNEL_CAPTURE);
            if (++reads > 50) break;
            continue;
        }
        for (i = 0; i < n / 2; i++) {
            const int x = buf[i] < 0 ? -buf[i] : buf[i];
            if (x && first < 0) first = now_ms() - t0;
            if (x > max) max = x;
            sum += (double)x;
            all++;
        }
        frames += n / 2 / channels;
        if (frames - said >= rate / 5) {
            printf("  %5.0f ms: %6lld frames; the loudest %5d, the average %6.1f; the longest read %.0f ms\n", now_ms() - t0, frames, max, all ? sum / all : 0, longest);
            said = frames;
            max = all = 0;
            sum = longest = 0;
        }
    }
    printf("the first sample that is not zero after %.0f ms\n", first);
    snd_pcm_close(mic);
    return 0;
}
