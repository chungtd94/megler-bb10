/*
 * Megler on BlackBerry 10: a Java app's MediaCodec and MediaPlayer (megler_codec_host, megler_media_host), decoded by
 * FFmpeg (tools/build-ffmpeg-qnx.sh) in software with its NEON code -- BB10's own decoders draw what they decode into a
 * window of their own (mm-renderer) and give an app no pictures. The W10M shell does both with Media Foundation
 * (player/CodecHost.cpp, MediaHost.cpp there).
 *
 *   MediaCodec   H.264 and H.265 access units in, pictures out as NV12 (FFmpeg's YUV 4:2:0 interleaved; 10-bit H.265 cut
 *                to 8), in display order (FFmpeg reorders: `reorder` 0); AAC and MP3 in, 16-bit sound out, two channels at
 *                most. Two threads a decoder. Said to the app: pictures up to 1280 x 720 at 30 a second, which the Leap's
 *                two cores decode -- ExoPlayer then picks 720p where a stream has more. H.264 is the phone's own decoder's
 *                (omx.c) where it can be had, FFmpeg's from the last key frame on where that one fails.
 *                VP9 and VP8 are FFmpeg's too, in as many threads as the phone has processors, though the core has libvpx
 *                for them: a picture of this file's goes to the display as it is (video.c), one of the core's through a
 *                bitmap and the app's surface, with a new frame of the views for each -- five a second of 720x1280 on a
 *                Passport, all of them decoded in time. (And FFmpeg's NEON code for them is assembly, libvpx's here is C.)
 *   MediaPlayer  a file the app plays (MP4, Matroska/WebM, Ogg, MP3, AAC, WAV, FLAC): its first video and audio streams,
 *                pictures as RGBA, sound as the file's own 16-bit.
 */
#include "player.h"
#include "video.h"
#include "../../core/src/vpx/mg_vpx.h"
#if defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __QNXNTO__
#include <sys/syspage.h>
#else
#include <unistd.h>
#endif

/* The memory of decoded pictures (player.h), a header of 64 bytes before each with its size; none is kept once no decoder is open. */
#define SPARE_FRAMES 5
static pthread_mutex_t g_frames_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned char *g_spare[SPARE_FRAMES];
static int g_decoders;

unsigned char *player_frame_mem(size_t n)
{
    unsigned char *p = NULL;
    int i;
    pthread_mutex_lock(&g_frames_lock);
    for (i = 0; i < SPARE_FRAMES && !p; i++)
        if (g_spare[i] && *(size_t *)(g_spare[i] - 64) == n) p = g_spare[i], g_spare[i] = NULL;
    pthread_mutex_unlock(&g_frames_lock);
    if (p) return p;
    p = (unsigned char *)malloc(n + 64);
    if (!p) return NULL;
    *(size_t *)p = n;
    return p + 64;
}

void player_frame_free(unsigned char *p)
{
    unsigned char *old = p;
    int i;
    if (!p) return;
    pthread_mutex_lock(&g_frames_lock);
    if (g_decoders > 0) {
        for (i = 0; i < SPARE_FRAMES && g_spare[i]; i++) {}
        /* (No place: the first of another size goes -- the pictures' size changed --, else this one.) */
        if (i == SPARE_FRAMES)
            for (i = 0; i < SPARE_FRAMES && *(size_t *)(g_spare[i] - 64) == *(size_t *)(p - 64); i++) {}
        if (i < SPARE_FRAMES) old = g_spare[i], g_spare[i] = p;
    }
    pthread_mutex_unlock(&g_frames_lock);
    if (old) free(old - 64);
}

static void decoders_open(int more)
{
    unsigned char *gone[SPARE_FRAMES] = { NULL };
    int i;
    pthread_mutex_lock(&g_frames_lock);
    g_decoders += more;
    if (g_decoders <= 0) {
        memcpy(gone, g_spare, sizeof(gone));
        memset(g_spare, 0, sizeof(g_spare));
    }
    pthread_mutex_unlock(&g_frames_lock);
    for (i = 0; i < SPARE_FRAMES; i++) if (gone[i]) free(gone[i] - 64);
}

#if defined(MG_HAVE_FFMPEG)

#include "libavcodec/avcodec.h"
#include "libavformat/avformat.h"
#include "libavutil/imgutils.h"

/* ---------------------------------------------------------------------------------------------------- pictures, sound */

typedef struct picture {
    struct picture *next;
    megler_codec_picture pic;
    uint8_t *mem;
    player_vframe *frame;              /* or one of video.c's */
} picture;

/* A row of chroma: each U beside its V. */
static void pairs(uint8_t *d, const uint8_t *u, const uint8_t *v, int n)
{
    int x = 0;
#if defined(__ARM_NEON__)
    for (; x + 16 <= n; x += 16) {
        uint8x16x2_t c;
        c.val[0] = vld1q_u8(u + x);
        c.val[1] = vld1q_u8(v + x);
        vst2q_u8(d + 2 * x, c);
    }
#endif
    for (; x < n; x++) d[2 * x] = u[x], d[2 * x + 1] = v[x];
}

/* A decoded frame as NV12, 8 bits, FFmpeg's going back at once: where the display and the graphics processor have it (video.c, its luma 16 to 235), or in the
   shell's own memory. */
static picture *nv12_of(const AVFrame *f, player_vpool **pool)
{
    int w = f->width & ~1, h = f->height & ~1, to, x, y, k;
    bool ten = f->format == AV_PIX_FMT_YUV420P10LE;
    picture *p;
    uint8_t *luma, *chroma, *row = NULL;
    if (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P && !ten) return NULL;
    p = (picture *)calloc(1, sizeof(*p));
    if (f->color_range != AVCOL_RANGE_JPEG && f->format != AV_PIX_FMT_YUVJ420P) p->frame = player_video_new(pool, w, h);
    if (p->frame) {
        luma = p->frame->luma;
        chroma = p->frame->chroma;
        to = p->frame->stride;
    } else {
        p->mem = player_frame_mem((size_t)w * h * 3 / 2);
        if (!p->mem) { free(p); return NULL; }
        luma = p->mem;
        chroma = p->mem + (size_t)w * h;
        to = w;
    }
    /* (A picture of the display's and the graphics processor's has BT.601's colours: video.h. The shell's own is as it was decoded, and says what it is.) */
    if (p->frame && player_video_is_709(f->colorspace == AVCOL_SPC_UNSPECIFIED ? 0 : f->colorspace == AVCOL_SPC_BT709 ? 1 : 5, w, h)) row = (uint8_t *)malloc((size_t)w * 3);
    for (y = 0; y < h; y += 2) {
        const uint8_t *from[2];
        uint8_t *d = row ? row : chroma + (size_t)(y / 2) * to;
        if (ten) {
            const uint16_t *u = (const uint16_t *)(f->data[1] + (size_t)(y / 2) * f->linesize[1]);
            const uint16_t *v = (const uint16_t *)(f->data[2] + (size_t)(y / 2) * f->linesize[2]);
            for (x = 0; x < w / 2; x++) { d[2 * x] = (uint8_t)(u[x] >> 2); d[2 * x + 1] = (uint8_t)(v[x] >> 2); }
        } else {
            pairs(d, f->data[1] + (size_t)(y / 2) * f->linesize[1], f->data[2] + (size_t)(y / 2) * f->linesize[2], w / 2);
        }
        for (k = 0; k < 2; k++) {
            uint8_t *l = row ? row + (size_t)w * (1 + k) : luma + (size_t)(y + k) * to;
            from[k] = f->data[0] + (size_t)(y + k) * f->linesize[0];
            if (ten) {
                const uint16_t *s = (const uint16_t *)from[k];
                for (x = 0; x < w; x++) l[x] = (uint8_t)(s[x] >> 2);
                from[k] = l;
            } else if (!row) {
                memcpy(l, from[k], (size_t)w);
            }
        }
        if (row) player_video_rows_709(from[0], from[1], row, luma + (size_t)y * to, luma + (size_t)(y + 1) * to, chroma + (size_t)(y / 2) * to, w);
    }
    free(row);
    p->pic.width = w;
    p->pic.height = h;
    if (p->frame) {
        p->pic.format = MEGLER_CODEC_GPU;
    } else {
        p->pic.format = MEGLER_CODEC_NV12;
        p->pic.data = luma;
        p->pic.chroma = chroma;
        p->pic.stride = w;
        p->pic.chroma_stride = w;
    }
    p->pic.matrix = f->colorspace == AVCOL_SPC_BT709 ? MEGLER_CODEC_BT709
                    : (f->colorspace == AVCOL_SPC_BT470BG || f->colorspace == AVCOL_SPC_SMPTE170M) ? MEGLER_CODEC_BT601 : 0;
    p->pic.full_range = f->color_range == AVCOL_RANGE_JPEG || f->format == AV_PIX_FMT_YUVJ420P;
    p->pic.time_us = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
    return p;
}

/* A decoded block of sound as 16-bit, interleaved, at most `max_ch` channels (the first ones). How many frames. */
static int s16_of(const AVFrame *f, int16_t **buf, int *cap, int max_ch)
{
    int ch = f->channels < max_ch ? f->channels : max_ch, n = f->nb_samples, i, c;
    bool planar = av_sample_fmt_is_planar((enum AVSampleFormat)f->format);
    enum AVSampleFormat packed = av_get_packed_sample_fmt((enum AVSampleFormat)f->format);
    if (ch < 1) return 0;
    if (*cap < n * ch) {
        int16_t *nb = (int16_t *)realloc(*buf, sizeof(int16_t) * (size_t)n * ch);
        if (!nb) return 0;
        *buf = nb;
        *cap = n * ch;
    }
    for (c = 0; c < ch; c++) {
        for (i = 0; i < n; i++) {
            const uint8_t *base = planar ? f->extended_data[c] : f->extended_data[0];
            int idx = planar ? i : i * f->channels + c;
            int v;
            switch (packed) {
            case AV_SAMPLE_FMT_FLT: { float x = ((const float *)base)[idx]; v = (int)(x * 32767.0f); break; }
            case AV_SAMPLE_FMT_DBL: { double x = ((const double *)base)[idx]; v = (int)(x * 32767.0); break; }
            case AV_SAMPLE_FMT_S16: v = ((const int16_t *)base)[idx]; break;
            case AV_SAMPLE_FMT_S32: v = ((const int32_t *)base)[idx] >> 16; break;
            case AV_SAMPLE_FMT_U8: v = ((int)((const uint8_t *)base)[idx] - 128) << 8; break;
            default: v = 0; break;
            }
            (*buf)[i * ch + c] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
    }
    return n;
}

/* ------------------------------------------------------------------------------------------------------- MediaCodec */

typedef struct decoder {
    int kind;
    void *omx;                         /* the phone's own H.264 decoder (omx.c), which does everything where it is had */
    AVCodecContext *ctx;
    AVFrame *frame;
    picture *head, *tail;
    int16_t *sound;                    /* the block pull_sound gave last */
    int sound_cap;
    int16_t *pending;                  /* decoded and not yet pulled */
    int pending_frames, pending_cap, pending_rate, pending_ch;
    int64_t pending_time;
    bool drained;
    player_vpool *pool;                /* video.c's, of its pictures */
    /* H.264, which the phone's own decoder does where it can. What it was opened with, and the stream's parameter sets as they last came: another is made of these. */
    bool phone;
    int width, height;
    uint8_t *sets;
    size_t sets_size;
    void *asked;                       /* the phone's decoder that was asked for and is not there yet (player_omx_ask), and those sets as they were then */
    uint8_t *asked_sets;
    size_t asked_size;
    /* What came since the last key frame of which the app has had a picture, that one first: another decoder goes on from there (take_over). */
    struct unit { uint8_t *data; size_t size; int64_t time_us; bool key; } *kept;
    int nkept, kept_cap, keys;
    size_t kept_bytes;
    bool waits;                        /* none could be opened: what comes before the next key frame shows nothing */
    int64_t seen;                      /* the time of the last picture the app has had, NEVER where none */
} decoder;

static bool is_vpx(int kind) { return kind == MEGLER_CODEC_VP9 || kind == MEGLER_CODEC_VP8; }
static bool has_pictures(int kind) { return kind == MEGLER_CODEC_H264 || kind == MEGLER_CODEC_H265 || is_vpx(kind); }

static int g_threads;                  /* --tool decode's, where it asks for so many */

static int processors(void)
{
#ifdef __QNXNTO__
    const int n = _syspage_ptr->num_cpu;
#else
    const int n = (int)sysconf(_SC_NPROCESSORS_ONLN);
#endif
    return g_threads ? g_threads : n < 2 ? 2 : n > 4 ? 4 : n;
}

/* The flag codec-libvpx in the app's own folder: VP9 and VP8 are the core's libvpx's, as before 0.1.0.82. */
static bool vpx_here(enum AVCodecID id)
{
    static int libvpx = -1;
    if (libvpx < 0) libvpx = player_own_flag("codec-libvpx");
    return !libvpx && avcodec_find_decoder(id) != NULL;
}

#define NEVER INT64_MIN
#define SEEN 1                         /* a packet's place in its file, which FFmpeg hands on to the picture made of it: one that the app has had already */
#define KEPT_UNITS 1200
#define KEPT_BYTES (16u << 20)

static bool MEGLER_CB c_supports(void *user, int kind)
{
    (void)user;
    switch (kind) {
    case MEGLER_CODEC_H264: return avcodec_find_decoder(AV_CODEC_ID_H264) != NULL;
    case MEGLER_CODEC_H265: return avcodec_find_decoder(AV_CODEC_ID_HEVC) != NULL;
    case MEGLER_CODEC_VP9: return vpx_here(AV_CODEC_ID_VP9);
    case MEGLER_CODEC_VP8: return vpx_here(AV_CODEC_ID_VP8);
    case MEGLER_CODEC_AAC: return avcodec_find_decoder(AV_CODEC_ID_AAC) != NULL;
    case MEGLER_CODEC_MP3: return avcodec_find_decoder(AV_CODEC_ID_MP3) != NULL;
    }
    return false;
}

/* The first slice's type of an H.264 access unit in Annex-B (5: a key frame's), 0 none; the parameter sets in front of it kept in `d`. */
static int unit_begins(decoder *d, const uint8_t *data, size_t size)
{
    size_t i, from = 0, to = 0;
    int slice = 0;
    for (i = 0; i + 3 < size && !slice; i++) {
        int type;
        if (data[i] || data[i + 1] || data[i + 2] != 1) continue;
        type = data[i + 3] & 31;
        if (type == 7 && !to) from = i, to = size;
        if (type == 1 || type == 5) {
            slice = type;
            if (to) to = i;
        }
        i += 2;
    }
    if (to > from && (d->sets_size != to - from || memcmp(d->sets, data + from, to - from) != 0)) {
        uint8_t *sets = (uint8_t *)malloc(to - from);
        if (sets) {
            memcpy(sets, data + from, to - from);
            free(d->sets);
            d->sets = sets;
            d->sets_size = to - from;
        }
    }
    return slice;
}

/* None is kept: a key frame comes, or the app goes elsewhere in its stream. */
static void forget_units(decoder *d)
{
    while (d->nkept) free(d->kept[--d->nkept].data);
    d->kept_bytes = 0;
    d->keys = 0;
}

/* The unit whose picture the app had last (-1: none that is kept), and the key frames around it: the one it is made from, and the next. Pictures of what stands before a key frame are all shown before its. */
static int last_seen(const decoder *d, int *from, int *to)
{
    int i, k;
    for (i = d->nkept - 1; i >= 0 && d->kept[i].time_us != d->seen; i--) {}
    if (i < 0) return -1;
    for (k = i; k > 0 && !d->kept[k].key; k--) {}
    *from = k;
    for (k = i + 1; k < d->nkept && !d->kept[k].key; k++) {}
    *to = k;
    return i;
}

/* `slice` is what unit_begins said of it. (More than fits, with no key frame for so long: nothing, and the next one is waited for.) */
static void keep_unit(decoder *d, const uint8_t *data, size_t size, int64_t time_us, int slice)
{
    uint8_t *copy;
    int from, to, i;
    if (!d->nkept && slice != 5) return;
    /* (A key frame's picture was shown: what was before that key frame is nobody's any more.) */
    if (d->keys > 1 && last_seen(d, &from, &to) >= 0 && from > 0) {
        for (i = 0; i < from; i++) {
            d->keys -= d->kept[i].key;
            d->kept_bytes -= d->kept[i].size;
            free(d->kept[i].data);
        }
        memmove(d->kept, d->kept + from, sizeof(*d->kept) * (size_t)(d->nkept -= from));
    }
    if (d->nkept == KEPT_UNITS || d->kept_bytes + size > KEPT_BYTES) {
        forget_units(d);
        if (slice != 5) return;
    }
    if (d->nkept == d->kept_cap) {
        const int cap = d->kept_cap ? d->kept_cap * 2 : 64;
        struct unit *more = (struct unit *)realloc(d->kept, sizeof(*more) * (size_t)cap);
        if (more) {
            d->kept = more;
            d->kept_cap = cap;
        }
    }
    copy = d->nkept < d->kept_cap ? (uint8_t *)malloc(size + !size) : NULL;
    if (!copy) {
        forget_units(d);
        return;
    }
    memcpy(copy, data, size);
    d->kept[d->nkept].data = copy;
    d->kept[d->nkept].size = size;
    d->kept[d->nkept].key = slice == 5;
    d->keys += slice == 5;
    d->kept[d->nkept++].time_us = time_us;
    d->kept_bytes += size;
}

static bool ffmpeg_open(decoder *d, const megler_codec_format *fmt);

static void format_of(const decoder *d, megler_codec_format *fmt)
{
    memset(fmt, 0, sizeof(*fmt));
    fmt->width = d->width;
    fmt->height = d->height;
    fmt->config = d->sets;
    fmt->config_size = d->sets_size;
}

/* The phone's decoder asked for, for the stream as it is described by now. */
static void ask_phone(decoder *d, const megler_codec_format *fmt, bool first)
{
    d->asked = player_omx_ask(fmt, first);
    d->asked_size = 0;
    free(d->asked_sets);
    d->asked_sets = d->asked && d->sets_size ? (uint8_t *)malloc(d->sets_size) : NULL;
    if (d->asked_sets) memcpy(d->asked_sets, d->sets, d->asked_size = d->sets_size);
}

static void *codec_open(void *user, int kind, const megler_codec_format *fmt)
{
    decoder *d = (decoder *)calloc(1, sizeof(*d));
    (void)user;
    if (!d) return NULL;
    d->kind = kind;
    d->width = fmt->width;
    d->height = fmt->height;
    d->seen = NEVER;
    /* (H.264 by the phone's own decoder where it is had: omx.c; FFmpeg where not) */
    if (kind == MEGLER_CODEC_H264 && player_omx_available()) {
        d->phone = true;
        if (fmt->config && fmt->config_size) unit_begins(d, fmt->config, fmt->config_size);
        ask_phone(d, fmt, true);
        /* (One that is not there in a moment is taken at a key frame: phone_again.) */
        if (d->asked && player_omx_answered(d->asked, true, &d->omx)) d->asked = NULL;
    }
    if (!d->omx && !ffmpeg_open(d, fmt)) {
        if (d->asked) player_omx_unask(d->asked);
        free(d->asked_sets);
        free(d->sets);
        free(d);
        return NULL;
    }
    return d;
}

static void queue_picture(decoder *d, picture *p)
{
    p->next = NULL;
    if (d->tail) d->tail->next = p;
    else d->head = p;
    d->tail = p;
}

static bool ffmpeg_push(decoder *d, const uint8_t *data, size_t size, int64_t time_us, bool seen);
static void take_out(decoder *d);

/*
 * The phone's decoder has failed, or takes nothing more (omx.c said how): on a Passport of 2026-12-28 at one video in three, as it began or in the middle. FFmpeg goes on in its place at once, given all
 * that came since the last key frame, of which it shows what the app has not had: before, nothing was shown until the next key frame, which in TikTok's and YouTube's videos is seconds away, and a decoder
 * that had only stopped taking anything stood for as long as the app went on asking it. At a later key frame the phone's own is tried again (phone_again).
 */
static bool take_over(decoder *d)
{
    megler_codec_format fmt;
    megler_codec_picture pic;
    picture *p;
    const int n = d->nkept;
    int i, from_key = 0, to_key = 0, last;
    const int64_t had = d->seen;
    struct timespec from, to;
    clock_gettime(CLOCK_MONOTONIC, &from);
    /* (What the failed one had ready is good. An omx.c picture is laid out as a picture.) */
    while ((p = (picture *)player_omx_pull(d->omx, &pic)) != NULL) queue_picture(d, p);
    if (d->tail) d->seen = d->tail->pic.time_us;
    last = last_seen(d, &from_key, &to_key);
    player_omx_abandon(d->omx);
    d->omx = NULL;
    d->drained = false;
    format_of(d, &fmt);
    if ((d->waits = !ffmpeg_open(d, &fmt))) {
        d->seen = had;
        return false;
    }
    for (i = 0; i < n; i++) {
        const bool seen = last >= 0 && (i < from_key || (i < to_key && d->kept[i].time_us <= d->seen));
        /* (What was shown, and nothing else is made of, need not be decoded.) */
        d->ctx->skip_frame = seen ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
        ffmpeg_push(d, d->kept[i].data, d->kept[i].size, d->kept[i].time_us, seen);
    }
    d->seen = had;
    d->ctx->skip_frame = AVDISCARD_DEFAULT;
    clock_gettime(CLOCK_MONOTONIC, &to);
    player_log("codec: FFmpeg goes on where the phone's decoder stopped: %d access units since the last key frame, in %d ms", n,
               (int)((to.tv_sec - from.tv_sec) * 1000 + (to.tv_nsec - from.tv_nsec) / 1000000));
    return true;
}

/*
 * A key frame comes, and the phone's decoder is not being used, though it could. It is asked for, and FFmpeg goes on: the phone's comes in its own time (omx.c), and takes over at a key frame after that, once
 * what FFmpeg has is out. Where there is neither, it is waited for a moment.
 */
static void phone_again(decoder *d)
{
    megler_codec_format fmt;
    void *omx = NULL;
    bool there;
    format_of(d, &fmt);
    if (!d->asked) ask_phone(d, &fmt, false);
    there = d->asked && player_omx_answered(d->asked, d->waits, &omx);
    if (there) d->asked = NULL;
    /* (One can fail as it waits here, with nothing but the configuration: 7 of 9 of the Passports' failures came within 0.13 s. FFmpeg goes on as if none had come.) */
    if (omx && player_omx_failed(omx)) {
        player_omx_abandon(omx);
        omx = NULL;
    }
    if (!omx) {
        if (d->waits) d->waits = !ffmpeg_open(d, &fmt);
        return;
    }
    if (d->ctx) {
        avcodec_send_packet(d->ctx, NULL);
        take_out(d);
        avcodec_free_context(&d->ctx);
        av_frame_free(&d->frame);
        player_video_pool_done(&d->pool);          /* (the next one's pictures are of the same size: it takes these) */
    }
    d->drained = false;
    d->waits = false;
    d->omx = omx;
    /* (Described anew since it was asked for: another size's pictures.) */
    if (d->sets_size && (d->sets_size != d->asked_size || memcmp(d->sets, d->asked_sets, d->sets_size) != 0)) player_omx_push(omx, d->sets, d->sets_size, 0, true);
    player_log("codec: the phone's decoder again, from a key frame on");
}

static bool ffmpeg_open(decoder *d, const megler_codec_format *fmt)
{
    const int kind = d->kind;
    enum AVCodecID id = kind == MEGLER_CODEC_H264 ? AV_CODEC_ID_H264 : kind == MEGLER_CODEC_H265 ? AV_CODEC_ID_HEVC
                        : kind == MEGLER_CODEC_VP9 ? AV_CODEC_ID_VP9 : kind == MEGLER_CODEC_VP8 ? AV_CODEC_ID_VP8
                        : kind == MEGLER_CODEC_AAC ? AV_CODEC_ID_AAC : kind == MEGLER_CODEC_MP3 ? AV_CODEC_ID_MP3 : AV_CODEC_ID_NONE;
    const AVCodec *codec = id == AV_CODEC_ID_NONE ? NULL : avcodec_find_decoder(id);
    if (!codec) return false;
    d->ctx = avcodec_alloc_context3(codec);
    d->frame = av_frame_alloc();
    d->ctx->pkt_timebase = (AVRational){ 1, 1000000 };
    if (has_pictures(kind)) {
        d->ctx->width = fmt->width;
        d->ctx->height = fmt->height;
        d->ctx->thread_count = is_vpx(kind) ? processors() : 2;
        d->ctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    } else {
        d->ctx->sample_rate = fmt->sample_rate;
        d->ctx->channels = fmt->channels;
        d->ctx->request_sample_fmt = AV_SAMPLE_FMT_S16;
    }
    if (fmt->config && fmt->config_size) {
        d->ctx->extradata = (uint8_t *)av_mallocz(fmt->config_size + AV_INPUT_BUFFER_PADDING_SIZE);
        memcpy(d->ctx->extradata, fmt->config, fmt->config_size);
        d->ctx->extradata_size = (int)fmt->config_size;
    }
    if (avcodec_open2(d->ctx, codec, NULL) < 0) {
        player_log("codec: %s not opened", codec->name);
        avcodec_free_context(&d->ctx);
        av_frame_free(&d->frame);
        return false;
    }
    player_log("codec: %s opened (%dx%d, %d Hz, %d channels, %u bytes of configuration)", codec->name, fmt->width, fmt->height,
               fmt->sample_rate, fmt->channels, (unsigned)fmt->config_size);
    return true;
}

/* What the decoder has ready taken out: pictures queued, sound added to what waits. */
static void take_out(decoder *d)
{
    while (avcodec_receive_frame(d->ctx, d->frame) == 0) {
        if (has_pictures(d->kind)) {
            picture *p = d->frame->pkt_pos == SEEN ? NULL : nv12_of(d->frame, &d->pool);
            if (p) queue_picture(d, p);
        } else {
            int16_t *tmp = NULL;
            int cap = 0, n = s16_of(d->frame, &tmp, &cap, 2), ch = d->frame->channels < 2 ? d->frame->channels : 2;
            if (n > 0) {
                if (!d->pending_frames) {
                    d->pending_time = d->frame->best_effort_timestamp != AV_NOPTS_VALUE ? d->frame->best_effort_timestamp : d->frame->pts;
                    d->pending_rate = d->frame->sample_rate;
                    d->pending_ch = ch;
                }
                if (d->pending_cap < (d->pending_frames + n) * ch) {
                    d->pending_cap = (d->pending_frames + n) * ch * 2;
                    d->pending = (int16_t *)realloc(d->pending, sizeof(int16_t) * (size_t)d->pending_cap);
                }
                memcpy(d->pending + (size_t)d->pending_frames * ch, tmp, sizeof(int16_t) * (size_t)n * ch);
                d->pending_frames += n;
            }
            free(tmp);
        }
        av_frame_unref(d->frame);
    }
}

static bool MEGLER_CB c_push(void *user, void *dec, const uint8_t *data, size_t size, int64_t time_us)
{
    decoder *d = (decoder *)dec;
    (void)user;
    if (d->phone) {
        const int slice = unit_begins(d, data, size);
        if (slice == 5 && !d->omx && (d->waits || d->asked || player_omx_well())) phone_again(d);
        keep_unit(d, data, size, time_us, slice);
        if (d->waits) return true;
    }
    if (d->omx) {
        if (d->drained) {
            player_omx_flush(d->omx);
            d->drained = false;
        }
        return (!player_omx_failed(d->omx) && player_omx_push(d->omx, data, size, time_us, false)) || take_over(d);
    }
    return ffmpeg_push(d, data, size, time_us, false);
}

static bool ffmpeg_push(decoder *d, const uint8_t *data, size_t size, int64_t time_us, bool seen)
{
    AVPacket *pkt = av_packet_alloc();
    int r;
    if (d->drained) {
        avcodec_flush_buffers(d->ctx);
        d->drained = false;
    }
    if (av_new_packet(pkt, (int)size) < 0) { av_packet_free(&pkt); return false; }
    memcpy(pkt->data, data, size);
    pkt->pts = pkt->dts = time_us;
    pkt->pos = seen ? SEEN : -1;
    for (;;) {
        r = avcodec_send_packet(d->ctx, pkt);
        if (r != AVERROR(EAGAIN)) break;
        take_out(d);
    }
    av_packet_free(&pkt);
    take_out(d);
    if (r < 0 && r != AVERROR_INVALIDDATA) {
        char e[128];
        av_strerror(r, e, sizeof(e));
        player_log("codec: %s took no sample of %u bytes: %s", d->ctx->codec->name, (unsigned)size, e);
        return false;
    }
    return true;
}

static void MEGLER_CB c_drain(void *user, void *dec)
{
    decoder *d = (decoder *)dec;
    (void)user;
    if (d->omx && (player_omx_failed(d->omx) || !player_omx_drain(d->omx))) take_over(d);
    if (d->omx || d->waits) {
        d->drained = true;
        return;
    }
    avcodec_send_packet(d->ctx, NULL);
    take_out(d);
    d->drained = true;
}

static void *MEGLER_CB c_pull_picture(void *user, void *dec, megler_codec_picture *out)
{
    decoder *d = (decoder *)dec;
    picture *p = d->head;
    (void)user;
    if (p) {
        d->head = p->next;
        if (!d->head) d->tail = NULL;
        *out = p->pic;
    } else if (d->omx) {
        /* (an omx.c picture is laid out as a picture: c_release_picture frees either) */
        p = (picture *)player_omx_pull(d->omx, out);
    }
    if (p) d->seen = out->time_us;
    return p;
}

static void MEGLER_CB c_release_picture(void *user, void *pic)
{
    picture *p = (picture *)pic;
    (void)user;
    if (!p) return;
    if (p->frame) player_video_release(p->frame);
    else player_frame_free(p->mem);
    free(p);
}

static bool MEGLER_CB c_read_picture(void *user, void *pic, megler_codec_picture *out)
{
    picture *p = (picture *)pic;
    (void)user;
    if (!p || !p->frame) return false;
    player_video_read(p->frame, out);
    return true;
}

static int MEGLER_CB c_show_picture(void *user, void *pic, int texture_id)
{
    picture *p = (picture *)pic;
    (void)user;
    return p && p->frame ? player_video_show(p->frame, texture_id) : 0;
}

/*
 * megler_codec_host.put_planes: a picture of an app's own decoder (TikTok's of H.265, which writes YV12 into its view's window), copied where a decoder's of
 * this file's are and shown as those: under the views the app is not drawn again for it.
 */
static int MEGLER_CB c_put_planes(void *user, void **keep, const megler_codec_planes *p, int texture_id)
{
    player_vpool **pool = (player_vpool **)keep;
    player_vframe *f;
    uint8_t *row = NULL;
    int y, shown;
    (void)user;
    if (!p) {
        player_video_pool_done(pool);
        return 0;
    }
    if (((p->width | p->height) & 1) || !(f = player_video_new(pool, p->width, p->height))) return 0;
    if (p->matrix && player_video_is_709(p->matrix == MEGLER_CODEC_BT709 ? 1 : 5, p->width, p->height)) row = (uint8_t *)malloc((size_t)p->width);
    for (y = 0; y < p->height; y += 2) {
        const uint8_t *l = p->y + (size_t)y * p->y_stride, *u = p->u + (size_t)(y / 2) * p->uv_stride, *v = p->v + (size_t)(y / 2) * p->uv_stride;
        uint8_t *to = f->luma + (size_t)y * f->stride, *c = f->chroma + (size_t)(y / 2) * f->stride;
        pairs(row ? row : c, u, v, p->width / 2);
        if (row) {
            player_video_rows_709(l, l + p->y_stride, row, to, to + f->stride, c, p->width);
        } else {
            memcpy(to, l, (size_t)p->width);
            memcpy(to + f->stride, l + p->y_stride, (size_t)p->width);
        }
    }
    free(row);
    shown = player_video_show(f, texture_id);
    player_video_release(f);
    return shown;
}

static bool MEGLER_CB c_pull_sound(void *user, void *dec, megler_codec_sound *out)
{
    decoder *d = (decoder *)dec;
    (void)user;
    if (!d->pending_frames) return false;
    free(d->sound);
    d->sound = d->pending;
    d->sound_cap = d->pending_cap;
    out->samples = d->sound;
    out->frames = d->pending_frames;
    out->channels = d->pending_ch;
    out->sample_rate = d->pending_rate;
    out->time_us = d->pending_time;
    d->pending = NULL;
    d->pending_cap = 0;
    d->pending_frames = 0;
    return true;
}

static void MEGLER_CB c_flush(void *user, void *dec)
{
    decoder *d = (decoder *)dec;
    (void)user;
    forget_units(d);
    d->seen = NEVER;
    if (d->omx) player_omx_flush(d->omx);
    else if (d->ctx) avcodec_flush_buffers(d->ctx);
    d->drained = false;
    while (d->head) {
        picture *p = d->head;
        d->head = p->next;
        c_release_picture(NULL, p);
    }
    d->tail = NULL;
    d->pending_frames = 0;
}

static void *MEGLER_CB c_open(void *user, int kind, const megler_codec_format *fmt)
{
    void *d = codec_open(user, kind, fmt);
    if (d) decoders_open(1);
    return d;
}

static void codec_close(void *user, void *dec);
static void MEGLER_CB c_close(void *user, void *dec)
{
    codec_close(user, dec);
    decoders_open(-1);
}

static void codec_close(void *user, void *dec)
{
    decoder *d = (decoder *)dec;
    if (d->omx) player_omx_close(d->omx);
    d->omx = NULL;
    if (d->asked) player_omx_unask(d->asked);
    c_flush(user, dec);
    free(d->asked_sets);
    free(d->sets);
    free(d->kept);
    player_video_pool_done(&d->pool);
    avcodec_free_context(&d->ctx);
    av_frame_free(&d->frame);
    free(d->sound);
    free(d->pending);
    free(d);
}

static bool MEGLER_CB c_limits(void *user, int kind, megler_codec_limits *l)
{
    (void)user;
    if (!has_pictures(kind)) return false;
    /* (H.264 by the phone's own decoder: 1080p at 30, MSM8960's; omx.c. VP9 and VP8 in 1080p too where there are four processors, a Passport's.) */
    if ((kind == MEGLER_CODEC_H264 && player_omx_available()) || (is_vpx(kind) && processors() >= 4)) {
        l->max_width = 1920;
        l->max_height = 1088;
        l->max_rate = 30;
        l->hardware = kind == MEGLER_CODEC_H264;
        return true;
    }
    l->max_width = 1280;
    l->max_height = 720;
    l->max_rate = 30;
    l->hardware = false;
    return true;
}

/* Encoders: H.264, the phone's own (omxenc.c); of any other kind there is none. */
static bool MEGLER_CB c_encode_limits(void *user, int kind, megler_codec_limits *l) { (void)user; return kind == MEGLER_CODEC_H264 && player_omxenc_limits(l); }
static void *MEGLER_CB c_encode_open(void *user, int kind, const megler_codec_want *want) { (void)user; return kind == MEGLER_CODEC_H264 ? player_omxenc_open(want) : NULL; }
static bool MEGLER_CB c_encode(void *user, void *enc, const megler_codec_picture *p, bool key) { (void)user; return player_omxenc_put(enc, p, key); }
static void MEGLER_CB c_encode_end(void *user, void *enc) { (void)user; player_omxenc_end(enc); }
static bool MEGLER_CB c_encode_pull(void *user, void *enc, megler_codec_unit *u) { (void)user; return player_omxenc_pull(enc, u); }
static void MEGLER_CB c_encode_close(void *user, void *enc) { (void)user; player_omxenc_close(enc); }
static void MEGLER_CB c_encode_bits(void *user, void *enc, int bits) { (void)user; player_omxenc_bits(enc, bits); }

megler_codec_host player_codec_host(void)
{
    megler_codec_host h;
    memset(&h, 0, sizeof(h));
    h.supports = c_supports;
    h.open = c_open;
    h.push = c_push;
    h.drain = c_drain;
    h.pull_picture = c_pull_picture;
    h.release_picture = c_release_picture;
    h.read_picture = c_read_picture;
    h.show_picture = c_show_picture;
    h.put_planes = c_put_planes;
    h.pull_sound = c_pull_sound;
    h.flush = c_flush;
    h.close = c_close;
    h.limits = c_limits;
    h.encode_limits = c_encode_limits;
    h.encode_open = c_encode_open;
    h.encode = c_encode;
    h.encode_end = c_encode_end;
    h.encode_pull = c_encode_pull;
    h.encode_close = c_encode_close;
    h.encode_bits = c_encode_bits;
    h.reorder = 0;
    return h;
}

/* ----------------------------------------------------------------------------------------------------- --tool decode */

static double seconds(clockid_t clock)
{
    struct timespec t;
    clock_gettime(clock, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/*
 * megler-player --tool decode <film.ivf>: how long this phone takes for a film of VP9 or VP8 (ffmpeg -c:v libvpx-vp9 ... film.ivf), as fast as it goes: through the core's libvpx, then through FFmpeg in one
 * thread, two, and as many as there are processors; each picture turned into NV12 in plain memory, as an app's waits to be shown.
 */
int player_codec_try(const char *path)
{
    FILE *f = fopen(path, "rb");
    uint8_t head[32], *data = NULL;
    long size = 0;
    int way, kind, all;
    if (!f || fread(head, 1, 32, f) != 32 || memcmp(head, "DKIF", 4) || fseek(f, 0, SEEK_END) || (size = ftell(f)) <= 44 || !(data = (uint8_t *)malloc((size_t)size)) || fseek(f, 0, SEEK_SET) ||
        fread(data, 1, (size_t)size, f) != (size_t)size) {
        printf("decode: %s is no .ivf film\n", path);
        if (f) fclose(f);
        free(data);
        return 1;
    }
    fclose(f);
    kind = !memcmp(data + 8, "VP80", 4) ? MEGLER_CODEC_VP8 : MEGLER_CODEC_VP9;
    all = processors();
    printf("decode: %s, %.4s, %dx%d; %d threads at the most\n", path, (const char *)data + 8, data[12] | data[13] << 8, data[14] | data[15] << 8, all);
    for (way = 0; way < 4; way++) {
        mg_vpx *v = NULL;
        void *d = NULL;
        megler_codec_format fmt;
        uint8_t *nv12 = NULL;
        size_t room = 0;
        double wall, cpu, longest = 0;
        long at = 32;
        int n = 0, bad = 0, end;
        g_threads = way == 0 || way == 3 ? all : way;
        if (way == 3 && all <= 2) break;
        memset(&fmt, 0, sizeof(fmt));
        if (way == 0) v = mg_vpx_open(kind == MEGLER_CODEC_VP9, all);
        else d = c_open(NULL, kind, &fmt);
        if (!v && !d) { printf("decode: no decoder\n"); break; }
        wall = seconds(CLOCK_MONOTONIC);
        cpu = seconds(CLOCK_PROCESS_CPUTIME_ID);
        for (end = 0; !end;) {
            const long bytes = at + 12 <= size ? (long)(data[at] | data[at + 1] << 8 | data[at + 2] << 16 | (uint32_t)data[at + 3] << 24) : 0;
            const double from = seconds(CLOCK_MONOTONIC);
            double took;
            end = bytes <= 0 || at + 12 + bytes > size;
            if (v) {
                mg_vpx_picture p;
                bool shown = false;
                if (!end && !mg_vpx_decode(v, data + at + 12, (size_t)bytes, &p, &shown)) bad++;
                if (shown) {
                    const int w = (p.width + 1) & ~1;
                    const size_t need = (size_t)w * (size_t)(p.height + 1) * 3 / 2;
                    if (need > room) {
                        free(nv12);
                        nv12 = (uint8_t *)malloc(room = need);
                    }
                    if (nv12) mg_vpx_nv12(&p, nv12, w, nv12 + (size_t)w * (size_t)p.height, w);
                    n++;
                }
            } else {
                megler_codec_picture pic;
                void *p;
                if (end) c_drain(NULL, d);
                else if (!c_push(NULL, d, data + at + 12, (size_t)bytes, n)) bad++;
                while ((p = c_pull_picture(NULL, d, &pic)) != NULL) {
                    c_release_picture(NULL, p);
                    n++;
                }
            }
            at += 12 + bytes;
            took = seconds(CLOCK_MONOTONIC) - from;
            if (took > longest) longest = took;
        }
        wall = seconds(CLOCK_MONOTONIC) - wall;
        cpu = seconds(CLOCK_PROCESS_CPUTIME_ID) - cpu;
        printf("decode: %s, %d thread%s: %d pictures (%d samples refused), %.2f ms each, %.1f a second; %.2f ms of the processors' time each; the longest %.1f ms\n", v ? "libvpx" : "FFmpeg", g_threads,
               g_threads > 1 ? "s" : "", n, bad, n ? wall * 1000 / n : 0, wall > 0 ? n / wall : 0, n ? cpu * 1000 / n : 0, longest * 1000);
        mg_vpx_close(v);
        if (d) c_close(NULL, d);
        free(nv12);
    }
    g_threads = 0;
    free(data);
    return 0;
}

/* ------------------------------------------------------------------------------------------------------- MediaPlayer */

typedef struct pkt_queue {
    AVPacket *items[256];
    int head, count;
} pkt_queue;

typedef struct media {
    AVFormatContext *fmt;
    int vi, ai;                        /* the streams, -1 for none */
    AVCodecContext *vc, *ac;
    AVFrame *frame;
    pkt_queue vq, aq;
    int16_t *left;                     /* sound decoded and not yet read */
    int left_frames, left_pos, left_cap, channels;
    int64_t left_time;
    bool video_end, audio_end;
} media;

static void q_push(pkt_queue *q, AVPacket *p)
{
    if (q->count == 256) { av_packet_free(&p); return; }
    q->items[(q->head + q->count++) % 256] = p;
}

static AVPacket *q_pop(pkt_queue *q)
{
    AVPacket *p;
    if (!q->count) return NULL;
    p = q->items[q->head];
    q->head = (q->head + 1) % 256;
    q->count--;
    return p;
}

static void q_clear(pkt_queue *q)
{
    AVPacket *p;
    while ((p = q_pop(q))) av_packet_free(&p);
}

/* The next packet of stream `want` (vi or ai): from its queue, else read from the file, the other stream's kept. */
static AVPacket *next_packet(media *m, int want)
{
    pkt_queue *mine = want == m->vi ? &m->vq : &m->aq;
    for (;;) {
        AVPacket *p = q_pop(mine);
        if (p) return p;
        p = av_packet_alloc();
        if (av_read_frame(m->fmt, p) < 0) { av_packet_free(&p); return NULL; }
        if (p->stream_index == want) return p;
        if (p->stream_index == m->vi) q_push(&m->vq, p);
        else if (p->stream_index == m->ai) q_push(&m->aq, p);
        else av_packet_free(&p);
    }
}

static AVCodecContext *open_stream(AVFormatContext *f, int i)
{
    const AVCodec *codec = avcodec_find_decoder(f->streams[i]->codecpar->codec_id);
    AVCodecContext *c;
    if (!codec) return NULL;
    c = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(c, f->streams[i]->codecpar);
    c->pkt_timebase = f->streams[i]->time_base;
    c->thread_count = 2;
    if (avcodec_open2(c, codec, NULL) < 0) { avcodec_free_context(&c); return NULL; }
    return c;
}

static void *MEGLER_CB m_open(void *user, const char *path, megler_media_info *info)
{
    media *m;
    AVFormatContext *f = NULL;
    (void)user;
    if (avformat_open_input(&f, path, NULL, NULL) < 0) { player_log("media: %s not opened", path); return NULL; }
    if (avformat_find_stream_info(f, NULL) < 0) { avformat_close_input(&f); return NULL; }
    m = (media *)calloc(1, sizeof(*m));
    m->fmt = f;
    m->vi = av_find_best_stream(f, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    m->ai = av_find_best_stream(f, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (m->vi >= 0 && !(m->vc = open_stream(f, m->vi))) m->vi = -1;
    if (m->ai >= 0 && !(m->ac = open_stream(f, m->ai))) m->ai = -1;
    if (m->vi < 0 && m->ai < 0) {
        avformat_close_input(&f);
        free(m);
        return NULL;
    }
    m->frame = av_frame_alloc();
    memset(info, 0, sizeof(*info));
    if (m->vc) {
        AVRational r = f->streams[m->vi]->avg_frame_rate;
        info->width = m->vc->width & ~1;
        info->height = m->vc->height & ~1;
        info->frame_rate_num = r.num ? r.num : 30;
        info->frame_rate_den = r.num ? r.den : 1;
    }
    if (m->ac) {
        info->sample_rate = m->ac->sample_rate;
        info->channels = m->ac->channels > 2 ? 2 : m->ac->channels;
        m->channels = info->channels;
    }
    info->duration_us = f->duration != AV_NOPTS_VALUE ? f->duration : 0;
    player_log("media: %s: %s%s%dx%d, %d Hz x %d, %lld ms", path, m->vc ? m->vc->codec->name : "", m->ac ? " " : "",
               info->width, info->height, info->sample_rate, info->channels, (long long)(info->duration_us / 1000));
    return m;
}

static int64_t us_of(const AVFrame *fr, AVRational tb)
{
    int64_t t = fr->best_effort_timestamp != AV_NOPTS_VALUE ? fr->best_effort_timestamp : fr->pts;
    return t == AV_NOPTS_VALUE ? 0 : av_rescale_q(t, tb, (AVRational){ 1, 1000000 });
}

static uint8_t clamp8(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

static int MEGLER_CB m_read_video(void *user, void *h, uint8_t *rgba, int64_t *time_us)
{
    media *m = (media *)h;
    (void)user;
    if (!m->vc) return 0;
    for (;;) {
        int r = avcodec_receive_frame(m->vc, m->frame);
        if (r == 0) {
            AVFrame *f = m->frame;
            int w = m->vc->width & ~1, ht = m->vc->height & ~1, x, y;
            if (f->format == AV_PIX_FMT_YUV420P || f->format == AV_PIX_FMT_YUVJ420P) {
                for (y = 0; y < ht; y++) {
                    const uint8_t *py = f->data[0] + (size_t)y * f->linesize[0];
                    const uint8_t *pu = f->data[1] + (size_t)(y / 2) * f->linesize[1], *pv = f->data[2] + (size_t)(y / 2) * f->linesize[2];
                    uint8_t *o = rgba + (size_t)y * w * 4;
                    for (x = 0; x < w; x++) {
                        int c = ((int)py[x] - 16) * 298, d = (int)pu[x / 2] - 128, e = (int)pv[x / 2] - 128;
                        o[0] = clamp8((c + 409 * e + 128) >> 8);
                        o[1] = clamp8((c - 100 * d - 208 * e + 128) >> 8);
                        o[2] = clamp8((c + 516 * d + 128) >> 8);
                        o[3] = 255;
                        o += 4;
                    }
                }
            }
            *time_us = us_of(f, m->fmt->streams[m->vi]->time_base);
            av_frame_unref(f);
            return 1;
        }
        if (r == AVERROR_EOF) return 0;
        {
            AVPacket *p = m->video_end ? NULL : next_packet(m, m->vi);
            if (!p) {
                if (m->video_end) return 0;
                m->video_end = true;
                avcodec_send_packet(m->vc, NULL);
                continue;
            }
            r = avcodec_send_packet(m->vc, p);
            av_packet_free(&p);
            if (r < 0 && r != AVERROR(EAGAIN) && r != AVERROR_INVALIDDATA) return -1;
        }
    }
}

static int MEGLER_CB m_read_audio(void *user, void *h, int16_t *samples, int max_frames, int64_t *time_us)
{
    media *m = (media *)h;
    (void)user;
    if (!m->ac) return 0;
    while (m->left_pos >= m->left_frames) {
        int r = avcodec_receive_frame(m->ac, m->frame);
        if (r == 0) {
            m->left_frames = s16_of(m->frame, &m->left, &m->left_cap, m->channels);
            m->left_pos = 0;
            m->left_time = us_of(m->frame, m->fmt->streams[m->ai]->time_base);
            av_frame_unref(m->frame);
            continue;
        }
        if (r == AVERROR_EOF) return 0;
        {
            AVPacket *p = m->audio_end ? NULL : next_packet(m, m->ai);
            if (!p) {
                if (m->audio_end) return 0;
                m->audio_end = true;
                avcodec_send_packet(m->ac, NULL);
                continue;
            }
            r = avcodec_send_packet(m->ac, p);
            av_packet_free(&p);
            if (r < 0 && r != AVERROR(EAGAIN) && r != AVERROR_INVALIDDATA) return -1;
        }
    }
    {
        int n = m->left_frames - m->left_pos;
        if (n > max_frames) n = max_frames;
        memcpy(samples, m->left + (size_t)m->left_pos * m->channels, sizeof(int16_t) * (size_t)n * m->channels);
        *time_us = m->left_time + (int64_t)m->left_pos * 1000000 / (m->ac->sample_rate ? m->ac->sample_rate : 44100);
        m->left_pos += n;
        return n;
    }
}

static bool MEGLER_CB m_seek(void *user, void *h, int64_t time_us)
{
    media *m = (media *)h;
    (void)user;
    if (av_seek_frame(m->fmt, -1, time_us, AVSEEK_FLAG_BACKWARD) < 0) return false;
    q_clear(&m->vq);
    q_clear(&m->aq);
    if (m->vc) avcodec_flush_buffers(m->vc);
    if (m->ac) avcodec_flush_buffers(m->ac);
    m->left_frames = m->left_pos = 0;
    m->video_end = m->audio_end = false;
    return true;
}

static void MEGLER_CB m_close(void *user, void *h)
{
    media *m = (media *)h;
    (void)user;
    q_clear(&m->vq);
    q_clear(&m->aq);
    if (m->vc) avcodec_free_context(&m->vc);
    if (m->ac) avcodec_free_context(&m->ac);
    av_frame_free(&m->frame);
    avformat_close_input(&m->fmt);
    free(m->left);
    free(m);
}

megler_media_host player_media_host(void)
{
    megler_media_host h;
    memset(&h, 0, sizeof(h));
    h.open = m_open;
    h.read_video = m_read_video;
    h.read_audio = m_read_audio;
    h.seek = m_seek;
    h.close = m_close;
    return h;
}
#else
#include <string.h>
megler_codec_host player_codec_host(void) { megler_codec_host h; memset(&h, 0, sizeof(h)); return h; }
int player_codec_try(const char *path) { printf("decode: %s: built without FFmpeg\n", path); return 1; }
megler_media_host player_media_host(void) { megler_media_host h; memset(&h, 0, sizeof(h)); return h; }
#endif
