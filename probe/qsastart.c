/*
 * How a playback stream of QSA's is to be begun so that it goes on evenly: opened over and over, silence written as the player writes it, and said of each time whether
 * the writer stood still later on, what was ahead at the least, and QSA's count of underruns after the beginning. By the way it starts -- at the first data, with the
 * queue full, or told to with so many fragments in it --, the fragments asked for, and how much the writer keeps ahead of what is heard (0: QSA's own blocking).
 *
 * With a pause of so many ms before the tenth write: how it goes on once the queue has run dry -- left alone, or begun anew (flushed, prepared, told to go again).
 *
 *   qsastart <data|full|go> <fragments at most> <ms kept ahead> <bytes a write> <times> [writes, 80] [fragments before go, 3] [the pause, 0] [begun anew: 1, or so many ms after the flush]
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

static int level_ms(snd_pcm_t *pcm, long long written, int *under, int *status)
{
    snd_pcm_channel_status_t a;
    memset(&a, 0, sizeof(a));
    a.channel = SND_PCM_CHANNEL_PLAYBACK;
    snd_pcm_plugin_status(pcm, &a);
    if (under) *under = a.underrun;
    if (status) *status = a.status;
    return (int)((unsigned)written - a.scount) / 4 * 10 / 441;
}

int main(int argc, char **argv)
{
    static char silence[65536];
    const char *how = argc > 1 ? argv[1] : "data";
    const int frags = argc > 2 ? atoi(argv[2]) : 5, keep = argc > 3 ? atoi(argv[3]) : 0, piece = argc > 4 ? atoi(argv[4]) : 1764, times = argc > 5 ? atoi(argv[5]) : 8;
    const int writes = argc > 6 ? atoi(argv[6]) : 80, before_go = argc > 7 ? atoi(argv[7]) : 3;
    const int pause_ms = argc > 8 ? atoi(argv[8]) : 0, anew = argc > 9 ? atoi(argv[9]) : 0;
    int k, even = 0;
    for (k = 0; k < times; k++) {
        snd_pcm_t *pcm = NULL;
        snd_pcm_channel_params_t p;
        int card = 0, device = 0, r, i, under = 0, under0 = 0, status = 0, least = 9999, most = 0, sum = 0, n = 0, gone = 0;
        long long written = 0, longest = 0;
        if ((r = snd_pcm_open_preferred(&pcm, &card, &device, SND_PCM_OPEN_PLAYBACK)) < 0) { printf("open: %s\n", snd_strerror(r)); return 1; }
        memset(&p, 0, sizeof(p));
        p.channel = SND_PCM_CHANNEL_PLAYBACK;
        p.mode = SND_PCM_MODE_BLOCK;
        p.start_mode = !strcmp(how, "full") ? SND_PCM_START_FULL : !strcmp(how, "go") ? SND_PCM_START_GO : SND_PCM_START_DATA;
        p.stop_mode = SND_PCM_STOP_ROLLOVER;
        p.format.interleave = 1;
        p.format.format = SND_PCM_SFMT_S16_LE;
        p.format.rate = 44100;
        p.format.voices = 2;
        p.buf.block.frag_size = 1764;
        p.buf.block.frags_min = 1;
        p.buf.block.frags_max = frags;
        if ((r = snd_pcm_plugin_params(pcm, &p)) < 0) { printf("params: %s\n", snd_strerror(r)); return 1; }
        snd_pcm_plugin_prepare(pcm, SND_PCM_CHANNEL_PLAYBACK);
        for (i = 0; i < writes; i++) {
            long long t;
            size_t done = 0;
            int lv;
            if (pause_ms && i == 10) {
                usleep((useconds_t)pause_ms * 1000);
                if (anew) {
                    snd_pcm_plugin_flush(pcm, SND_PCM_CHANNEL_PLAYBACK);
                    if (anew > 1) usleep((useconds_t)anew * 1000);
                    snd_pcm_plugin_prepare(pcm, SND_PCM_CHANNEL_PLAYBACK);
                    written = gone = 0;
                } else {
                    /* (What is written is behind what was played by now: counted on from there.) */
                    lv = level_ms(pcm, written, NULL, NULL);
                    if (lv < 0) written -= (long long)lv * 441 / 10 * 4;
                }
            }
            while (keep && gone && (lv = level_ms(pcm, written, NULL, NULL) - keep) > 0) usleep((useconds_t)(lv < 5 ? lv : 5) * 1000);
            t = now_us();
            while (done < (size_t)piece) {
                const ssize_t w = snd_pcm_plugin_write(pcm, silence + done, (size_t)piece - done);
                if (w <= 0) break;
                done += (size_t)w;
            }
            t = now_us() - t;
            written += (long long)done;
            if (!strcmp(how, "go") && !gone && written >= 3764 * before_go) { snd_pcm_playback_go(pcm); gone = 1; }
            lv = level_ms(pcm, written, &under, &status);
            if (status == SND_PCM_STATUS_RUNNING) gone = 1;
            if (i == writes / 4) under0 = under;
            if (i > writes / 4) {
                if (t > longest) longest = t;
                if (lv < least) least = lv;
                if (lv > most) most = lv;
                sum += lv, n++;
            }
        }
        printf("%s %d keep %d piece %d: ahead %d to %d ms, %d on the average; the longest write %lld ms; %d underruns at the beginning, %d after\n", how, frags, keep, piece, least, most,
               n ? sum / n : 0, longest / 1000, under0, under - under0);
        if (longest < 40000 && under == under0) even++;
        snd_pcm_plugin_flush(pcm, SND_PCM_CHANNEL_PLAYBACK);
        snd_pcm_close(pcm);
        usleep(30000 + (useconds_t)(k * 7919 % 21) * 1000);
    }
    printf("== %s %d keep %d piece %d: %d of %d even\n", how, frags, keep, piece, even, times);
    return 0;
}
