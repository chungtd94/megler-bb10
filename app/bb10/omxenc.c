/*
 * Megler on BlackBerry 10: the phone's own H.264 encoder, for an app that records or sends a film (megler_codec_host.encode_...: MediaCodec's encoders,
 * MediaRecorder's): Qualcomm's OMX.qcom.video.encoder.avc, by the OpenMAX IL core that omx.c opens.
 *
 * The component: input port 0 (whole pictures, NV12 or NV21, as its port says how they lie in memory), output port 1 (a picture's access unit in each
 * buffer, Annex B; the parameter sets first, in a buffer of their own flagged CODECCONFIG). Its callbacks only note what came back: a unit is copied out and
 * its buffer given back by whoever puts a picture in or takes a unit out, so nothing stands still where the app puts several in before it takes one.
 * Baseline and no B-frames, so that the units come in the pictures' order.
 *
 *     megler-player --tool encode <width> <height> <pictures> <file.h264>
 *
 * encodes a picture that moves, says what the component is and how long it took, for a look on a PC.
 */
#include "player.h"
#include "omx.h"

#include <stdio.h>
#include <stdlib.h>

#if defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

/*
 * Qualcomm's names for pictures: 0x7F000003 NV12, rows and lines a multiple of 16, the colours on a 2 KB boundary; 0x7F000004 in tiles, as the decoder gives them;
 * 0x7F000005 NV12, rows and lines a multiple of 32. Those three are what a BlackBerry Leap's takes.
 */
#define NV12_QCOM 0x7F000003
#define NV21_QCOM 0x7FA30C00             /* OMX_QCOM_COLOR_FormatYVU420SemiPlanar, Android's */
#define MOST_BUFFERS 16

typedef struct enc_unit {
    struct enc_unit *next;
    size_t size;
    int64_t time_us;
    bool key;
    uint8_t data[];
} enc_unit;

typedef struct omx_encoder {
    OMX_HANDLETYPE h;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    int state;
    bool failed, eos;
    OMX_BUFFERHEADERTYPE *in[MOST_BUFFERS], *out[MOST_BUFFERS];
    int nin, nout;
    int in_free[MOST_BUFFERS], nin_free;
    int filled[MOST_BUFFERS], nfilled;
    int width, height, stride, lines;
    size_t chroma_at;                    /* where the colours begin in an input buffer */
    bool vu;                             /* V before U */
    uint8_t *sets;                       /* the parameter sets, each behind its mark */
    size_t nsets;
    enc_unit *head, *tail, *given;       /* units to be taken; the one the caller looks at */
    uint8_t *part;                       /* a unit that came in more than one buffer, so far */
    size_t npart;
    int put, taken;
    size_t bytes;
    struct omx_encoder *other;
} omx_encoder;

static pthread_mutex_t g_all_lock = PTHREAD_MUTEX_INITIALIZER;
static omx_encoder *g_all;

static OMX_ERRORTYPE on_event(OMX_HANDLETYPE c, OMX_PTR app, OMX_EVENTTYPE e, OMX_U32 d1, OMX_U32 d2, OMX_PTR data)
{
    omx_encoder *x = (omx_encoder *)app;
    (void)c;
    (void)data;
    pthread_mutex_lock(&x->lock);
    if (e == OMX_EventCmdComplete && d1 == OMX_CommandStateSet) x->state = (int)d2;
    else if (e == OMX_EventError) {
        player_log("omx: the encoder said error %x (%x)", (unsigned)d1, (unsigned)d2);
        x->failed = true;
    }
    pthread_cond_broadcast(&x->cond);
    pthread_mutex_unlock(&x->lock);
    return OMX_ErrorNone;
}

static OMX_ERRORTYPE on_empty(OMX_HANDLETYPE c, OMX_PTR app, OMX_BUFFERHEADERTYPE *b)
{
    omx_encoder *x = (omx_encoder *)app;
    int i;
    (void)c;
    pthread_mutex_lock(&x->lock);
    for (i = 0; i < x->nin; i++) if (x->in[i] == b && x->nin_free < MOST_BUFFERS) x->in_free[x->nin_free++] = i;
    pthread_cond_broadcast(&x->cond);
    pthread_mutex_unlock(&x->lock);
    return OMX_ErrorNone;
}

static OMX_ERRORTYPE on_fill(OMX_HANDLETYPE c, OMX_PTR app, OMX_BUFFERHEADERTYPE *b)
{
    omx_encoder *x = (omx_encoder *)app;
    int i;
    (void)c;
    pthread_mutex_lock(&x->lock);
    for (i = 0; i < x->nout; i++) if (x->out[i] == b && x->nfilled < MOST_BUFFERS) x->filled[x->nfilled++] = i;
    pthread_cond_broadcast(&x->cond);
    pthread_mutex_unlock(&x->lock);
    return OMX_ErrorNone;
}

/* Whether the unit has a picture that stands alone (a NAL unit of type 5), and whether it begins with parameter sets (7). */
static void unit_kind(const uint8_t *d, size_t n, bool *key, bool *sets)
{
    size_t i;
    *key = *sets = false;
    for (i = 0; i + 3 < n; i++) {
        int type;
        if (d[i] || d[i + 1] || d[i + 2] != 1) continue;
        type = d[i + 3] & 31;
        if (type == 7) *sets = true;
        if (type == 5) *key = true;
        if (type == 5 || type == 1) return;
        i += 3;
    }
}

static void unit_add(omx_encoder *x, const uint8_t *d, size_t n, int64_t time_us)
{
    enc_unit *u;
    bool key, sets;
    size_t before;
    unit_kind(d, n, &key, &sets);
    before = key && !sets ? x->nsets : 0;
    u = (enc_unit *)malloc(sizeof(*u) + before + n);
    if (!u) return;
    if (before) memcpy(u->data, x->sets, before);
    memcpy(u->data + before, d, n);
    u->next = NULL;
    u->size = before + n;
    u->time_us = time_us;
    u->key = key;
    if (x->tail) x->tail->next = u;
    else x->head = u;
    x->tail = u;
    x->bytes += u->size;
}

/* What the component has filled so far, copied out and its buffers given back. The caller's thread; the lock is not held. */
static void collect(omx_encoder *x)
{
    for (;;) {
        OMX_BUFFERHEADERTYPE *b;
        bool over;
        pthread_mutex_lock(&x->lock);
        if (!x->nfilled) {
            pthread_mutex_unlock(&x->lock);
            return;
        }
        b = x->out[x->filled[0]];
        memmove(x->filled, x->filled + 1, sizeof(x->filled[0]) * (size_t)--x->nfilled);
        pthread_mutex_unlock(&x->lock);
        over = (b->nFlags & OMX_BUFFERFLAG_EOS) != 0;
        if (b->nFilledLen) {
            const uint8_t *d = b->pBuffer + b->nOffset;
            if (b->nFlags & OMX_BUFFERFLAG_CODECCONFIG) {
                uint8_t *more = (uint8_t *)realloc(x->sets, x->nsets + b->nFilledLen);
                if (more) {
                    memcpy(more + x->nsets, d, b->nFilledLen);
                    x->sets = more;
                    x->nsets += b->nFilledLen;
                }
            } else if (!x->npart && (b->nFlags & OMX_BUFFERFLAG_ENDOFFRAME)) unit_add(x, d, b->nFilledLen, b->nTimeStamp);
            else {
                uint8_t *more = (uint8_t *)realloc(x->part, x->npart + b->nFilledLen);
                if (more) {
                    memcpy(more + x->npart, d, b->nFilledLen);
                    x->part = more;
                    x->npart += b->nFilledLen;
                }
                if (b->nFlags & (OMX_BUFFERFLAG_ENDOFFRAME | OMX_BUFFERFLAG_EOS)) {
                    unit_add(x, x->part, x->npart, b->nTimeStamp);
                    x->npart = 0;
                }
            }
        }
        if (over) {
            pthread_mutex_lock(&x->lock);
            x->eos = true;
            pthread_mutex_unlock(&x->lock);
        }
        b->nFilledLen = 0;
        b->nFlags = 0;
        OMX_FillThisBuffer(x->h, b);
    }
}

static bool state_set(omx_encoder *x, OMX_STATETYPE s, int ms)
{
    bool ok;
    if (OMX_SendCommand(x->h, OMX_CommandStateSet, s, NULL) != OMX_ErrorNone) return false;
    pthread_mutex_lock(&x->lock);
    ok = WAIT_FOR(x, x->state == (int)s || x->failed, ms) && x->state == (int)s;
    pthread_mutex_unlock(&x->lock);
    return ok;
}

static void port_def(omx_encoder *x, int port, OMX_PARAM_PORTDEFINITIONTYPE *p)
{
    INIT(*p);
    p->nPortIndex = (OMX_U32)port;
    OMX_GetParameter(x->h, OMX_IndexParamPortDefinition, p);
}

/* The orders of a picture's bytes the component takes: NV12 of them, or NV21. False where neither is there. */
static bool order_of(omx_encoder *x, OMX_COLOR_FORMATTYPE *colour)
{
    OMX_VIDEO_PARAM_PORTFORMATTYPE f;
    char names[160] = "";
    bool nv12 = false, qcom = false, nv21 = false;
    int i;
    for (i = 0; i < 20; i++) {
        INIT(f);
        f.nPortIndex = 0;
        f.nIndex = (OMX_U32)i;
        if (OMX_GetParameter(x->h, OMX_IndexParamVideoPortFormat, &f) != OMX_ErrorNone) break;
        if (f.eColorFormat == OMX_COLOR_FormatYUV420SemiPlanar) nv12 = true;
        if ((unsigned)f.eColorFormat == NV12_QCOM) qcom = true;
        if ((unsigned)f.eColorFormat == NV21_QCOM) nv21 = true;
        if (strlen(names) + 12 < sizeof(names)) snprintf(names + strlen(names), sizeof(names) - strlen(names), " %x", (unsigned)f.eColorFormat);
    }
    {
        static bool said;
        if (!said) player_log("omx: the encoder's pictures may be of colour%s", names[0] ? names : " (not said)");
        said = true;
    }
    x->vu = !nv12 && !qcom && nv21;
    *colour = qcom ? (OMX_COLOR_FORMATTYPE)NV12_QCOM : x->vu ? (OMX_COLOR_FORMATTYPE)NV21_QCOM : OMX_COLOR_FormatYUV420SemiPlanar;
    return nv12 || qcom || nv21 || !i;
}

/* The smallest level of H.264 that has room for these pictures. */
static OMX_VIDEO_AVCLEVELTYPE level_of(int w, int h, int rate, int bits)
{
    static const struct { OMX_VIDEO_AVCLEVELTYPE level; int blocks, a_second, bits; } levels[] = {
        { OMX_VIDEO_AVCLevel1, 99, 1485, 64000 }, { OMX_VIDEO_AVCLevel11, 396, 3000, 192000 }, { OMX_VIDEO_AVCLevel12, 396, 6000, 384000 },
        { OMX_VIDEO_AVCLevel13, 396, 11880, 768000 }, { OMX_VIDEO_AVCLevel2, 396, 11880, 2000000 }, { OMX_VIDEO_AVCLevel21, 792, 19800, 4000000 },
        { OMX_VIDEO_AVCLevel22, 1620, 20250, 4000000 }, { OMX_VIDEO_AVCLevel3, 1620, 40500, 10000000 }, { OMX_VIDEO_AVCLevel31, 3600, 108000, 14000000 },
        { OMX_VIDEO_AVCLevel32, 5120, 216000, 20000000 }, { OMX_VIDEO_AVCLevel4, 8192, 245760, 20000000 },
    };
    const int blocks = ((w + 15) / 16) * ((h + 15) / 16);
    unsigned i;
    for (i = 0; i + 1 < sizeof(levels) / sizeof(levels[0]); i++)
        if (blocks <= levels[i].blocks && blocks * rate <= levels[i].a_second && bits <= levels[i].bits) break;
    return levels[i].level;
}

bool player_omxenc_limits(megler_codec_limits *l)
{
    if (!player_omx_available()) return false;
    l->max_width = 1920;
    l->max_height = 1088;
    l->max_rate = 30;
    l->hardware = true;
    return true;
}

static void let_go(omx_encoder *x)
{
    omx_encoder **at;
    enc_unit *u;
    int i;
    pthread_mutex_lock(&g_all_lock);
    for (at = &g_all; *at && *at != x; at = &(*at)->other) { }
    if (*at) *at = x->other;
    pthread_mutex_unlock(&g_all_lock);
    if (x->state == OMX_StateExecuting) state_set(x, OMX_StateIdle, 2000);
    if (x->state == OMX_StateIdle) OMX_SendCommand(x->h, OMX_CommandStateSet, OMX_StateLoaded, NULL);
    for (i = 0; i < x->nin; i++) OMX_FreeBuffer(x->h, 0, x->in[i]);
    for (i = 0; i < x->nout; i++) OMX_FreeBuffer(x->h, 1, x->out[i]);
    pthread_mutex_lock(&x->lock);
    WAIT_FOR(x, x->state == OMX_StateLoaded, 2000);
    pthread_mutex_unlock(&x->lock);
    player_omx_component_free(x->h);
    while ((u = x->head) != NULL) x->head = u->next, free(u);
    free(x->given);
    free(x->sets);
    free(x->part);
    pthread_mutex_destroy(&x->lock);
    pthread_cond_destroy(&x->cond);
    free(x);
}

static void *refused(omx_encoder *x, const char *what)
{
    player_log("omx: the phone's H.264 encoder: %s: the app has none", what);
    let_go(x);
    return NULL;
}

void *player_omxenc_open(const megler_codec_want *want)
{
    OMX_CALLBACKTYPE cb = { on_event, on_empty, on_fill };
    OMX_PARAM_PORTDEFINITIONTYPE in, out;
    OMX_VIDEO_PARAM_AVCTYPE avc;
    OMX_VIDEO_PARAM_BITRATETYPE rate;
    OMX_COLOR_FORMATTYPE colour;
    const int fps = want->rate > 0 && want->rate <= 120 ? want->rate : 30, bits = want->bits > 0 ? want->bits : want->width * want->height * 3;
    OMX_ERRORTYPE e1, e2, e3, e4;
    omx_encoder *x = (omx_encoder *)calloc(1, sizeof(*x));
    int i;
    if (!x) return NULL;
    pthread_mutex_init(&x->lock, NULL);
    pthread_cond_init(&x->cond, NULL);
    x->state = OMX_StateLoaded;
    if (player_omx_component(&x->h, "OMX.qcom.video.encoder.avc", x, &cb) != OMX_ErrorNone || !x->h) {
        player_log("omx: the phone's H.264 encoder not had (another app may hold it)");
        pthread_mutex_destroy(&x->lock);
        pthread_cond_destroy(&x->cond);
        free(x);
        return NULL;
    }
    pthread_mutex_lock(&g_all_lock);
    x->other = g_all;
    g_all = x;
    pthread_mutex_unlock(&g_all_lock);
    x->width = want->width;
    x->height = want->height;
    if (!order_of(x, &colour)) return refused(x, "takes no pictures this makes");
    port_def(x, 0, &in);
    in.format.video.nFrameWidth = (OMX_U32)want->width;
    in.format.video.nFrameHeight = (OMX_U32)want->height;
    in.format.video.nStride = (want->width + 15) & ~15;
    in.format.video.nSliceHeight = (OMX_U32)((want->height + 15) & ~15);
    in.format.video.xFramerate = (OMX_U32)fps << 16;
    in.format.video.eCompressionFormat = OMX_VIDEO_CodingUnused;
    in.format.video.eColorFormat = colour;
    e1 = OMX_SetParameter(x->h, OMX_IndexParamPortDefinition, &in);
    port_def(x, 1, &out);
    out.format.video.nFrameWidth = (OMX_U32)want->width;
    out.format.video.nFrameHeight = (OMX_U32)want->height;
    out.format.video.nBitrate = (OMX_U32)bits;
    out.format.video.xFramerate = (OMX_U32)fps << 16;
    out.format.video.eCompressionFormat = OMX_VIDEO_CodingAVC;
    out.format.video.eColorFormat = OMX_COLOR_FormatUnused;
    e2 = OMX_SetParameter(x->h, OMX_IndexParamPortDefinition, &out);
    INIT(avc);
    avc.nPortIndex = 1;
    OMX_GetParameter(x->h, OMX_IndexParamVideoAvc, &avc);
    avc.eProfile = OMX_VIDEO_AVCProfileBaseline;
    avc.eLevel = level_of(want->width, want->height, fps, bits);
    avc.nPFrames = want->key_every > 0 ? (OMX_U32)want->key_every - 1 : 65535;
    avc.nBFrames = 0;
    /* (The rest as the component has it: Baseline's own. It refuses all of them where one is another, the Hadamard transform among them.) */
    e3 = OMX_SetParameter(x->h, OMX_IndexParamVideoAvc, &avc);
    INIT(rate);
    rate.nPortIndex = 1;
    rate.eControlRate = OMX_Video_ControlRateVariable;
    rate.nTargetBitrate = (OMX_U32)bits;
    e4 = OMX_SetParameter(x->h, OMX_IndexParamVideoBitrate, &rate);
    if (e1 != OMX_ErrorNone || e2 != OMX_ErrorNone || e3 != OMX_ErrorNone || e4 != OMX_ErrorNone)
        player_log("omx: the encoder on what it was asked for: pictures %x, stream %x, H.264 %x, bits %x", (unsigned)e1, (unsigned)e2, (unsigned)e3, (unsigned)e4);
    if (e1 != OMX_ErrorNone || e2 != OMX_ErrorNone) return refused(x, "does not take this size");
    /* How its pictures lie in memory, by what it says and by how large it wants their buffers: the colours on a 2 KB boundary where there is room for that. */
    port_def(x, 0, &in);
    port_def(x, 1, &out);
    x->stride = in.format.video.nStride >= want->width ? (int)in.format.video.nStride : (want->width + 15) & ~15;
    x->lines = (int)in.format.video.nSliceHeight >= want->height ? (int)in.format.video.nSliceHeight : (want->height + 15) & ~15;
    x->chroma_at = (size_t)x->stride * (size_t)x->lines;
    {
        const size_t even = (x->chroma_at + 2047) & ~(size_t)2047, colours = x->chroma_at / 2;
        if (even != x->chroma_at && in.nBufferSize >= even + colours) x->chroma_at = even;
        if (in.nBufferSize < x->chroma_at + colours) return refused(x, "wants smaller pictures than these are");
    }
    if (OMX_SendCommand(x->h, OMX_CommandStateSet, OMX_StateIdle, NULL) != OMX_ErrorNone) return refused(x, "did not go to Idle");
    for (i = 0; i < (int)in.nBufferCountActual && i < MOST_BUFFERS; i++) {
        if (OMX_AllocateBuffer(x->h, &x->in[i], 0, x, in.nBufferSize) != OMX_ErrorNone) return refused(x, "has no room for its pictures");
        x->nin = i + 1;
        x->in_free[x->nin_free++] = i;
    }
    for (i = 0; i < (int)out.nBufferCountActual && i < MOST_BUFFERS; i++) {
        if (OMX_AllocateBuffer(x->h, &x->out[i], 1, x, out.nBufferSize) != OMX_ErrorNone) return refused(x, "has no room for its stream");
        x->nout = i + 1;
    }
    pthread_mutex_lock(&x->lock);
    if (!WAIT_FOR(x, x->state == OMX_StateIdle || x->failed, 3000) || x->failed) {
        pthread_mutex_unlock(&x->lock);
        return refused(x, "did not reach Idle");
    }
    pthread_mutex_unlock(&x->lock);
    if (!state_set(x, OMX_StateExecuting, 3000)) return refused(x, "did not begin");
    for (i = 0; i < x->nout; i++) OMX_FillThisBuffer(x->h, x->out[i]);
    player_log("omx: the phone's H.264 encoder up (its ports: rows of %d, %d lines): %dx%d at %d a second, %d bits a second, one in %d alone; its pictures %s in rows of %d, %d lines, the colours at %u of %u bytes, %d buffers; "
               "its stream in %d of %u", (int)in.format.video.nStride, (int)in.format.video.nSliceHeight, x->width, x->height, fps, bits, want->key_every, x->vu ? "NV21" : "NV12", x->stride, x->lines, (unsigned)x->chroma_at, (unsigned)in.nBufferSize, x->nin,
               x->nout, (unsigned)out.nBufferSize);
    return x;
}

/* A row of colours, U and V in turn, the other way round where the component wants V first. */
static void colours(uint8_t *to, const uint8_t *from, int n, bool swap)
{
    int i = 0;
    if (!swap) {
        memcpy(to, from, (size_t)n);
        return;
    }
#if defined(__ARM_NEON__)
    for (; i + 16 <= n; i += 16) vst1q_u8(to + i, vrev16q_u8(vld1q_u8(from + i)));
#endif
    for (; i + 1 < n; i += 2) to[i] = from[i + 1], to[i + 1] = from[i];
}

/* An input buffer of the component's own again, what it has ready taken out meanwhile; NULL where none came in two seconds. */
static OMX_BUFFERHEADERTYPE *room(omx_encoder *x)
{
    int waited;
    for (waited = 0; waited < 200; waited++) {
        OMX_BUFFERHEADERTYPE *b = NULL;
        collect(x);
        pthread_mutex_lock(&x->lock);
        if (!x->failed && WAIT_FOR(x, x->nin_free > 0 || x->nfilled || x->failed, 10) && x->nin_free) b = x->in[x->in_free[--x->nin_free]];
        if (x->failed) waited = 200;
        pthread_mutex_unlock(&x->lock);
        if (b) return b;
    }
    player_log("omx: the encoder %s", x->failed ? "failed" : "gave no room for a picture in two seconds");
    return NULL;
}

bool player_omxenc_put(void *enc, const megler_codec_picture *p, bool key)
{
    omx_encoder *x = (omx_encoder *)enc;
    OMX_BUFFERHEADERTYPE *b;
    int y;
    if (p->format != MEGLER_CODEC_NV12 || p->width != x->width || p->height != x->height || !(b = room(x))) return false;
    /* (The lines past the picture's, which are cut off again: its last one, for a sharp edge there would cost bits.) */
    for (y = 0; y < x->lines; y++) memcpy(b->pBuffer + (size_t)y * (size_t)x->stride, p->data + (ptrdiff_t)(y < x->height ? y : x->height - 1) * p->stride, (size_t)x->width);
    for (y = 0; y < x->lines / 2; y++)
        colours(b->pBuffer + x->chroma_at + (size_t)y * (size_t)x->stride, p->chroma + (ptrdiff_t)(y < x->height / 2 ? y : x->height / 2 - 1) * p->chroma_stride, x->width, x->vu);
    b->nOffset = 0;
    b->nFilledLen = (OMX_U32)(x->chroma_at + (size_t)x->stride * (size_t)x->lines / 2);
    b->nTimeStamp = p->time_us;
    b->nFlags = OMX_BUFFERFLAG_ENDOFFRAME;
    if (key && x->put) {
        OMX_CONFIG_INTRAREFRESHVOPTYPE k;
        INIT(k);
        k.nPortIndex = 1;
        k.IntraRefreshVOP = OMX_TRUE;
        OMX_SetConfig(x->h, OMX_IndexConfigVideoIntraVOPRefresh, &k);
    }
    x->put++;
    if (OMX_EmptyThisBuffer(x->h, b) != OMX_ErrorNone) {
        player_log("omx: the encoder did not take a picture");
        return false;
    }
    collect(x);
    return true;
}

void player_omxenc_end(void *enc)
{
    omx_encoder *x = (omx_encoder *)enc;
    OMX_BUFFERHEADERTYPE *b = x->eos || !x->put ? NULL : room(x);
    int waited;
    if (!b) return;
    b->nOffset = b->nFilledLen = 0;
    b->nFlags = OMX_BUFFERFLAG_EOS;
    OMX_EmptyThisBuffer(x->h, b);
    for (waited = 0; waited < 200 && !x->eos && !x->failed; waited++) {
        pthread_mutex_lock(&x->lock);
        WAIT_FOR(x, x->nfilled || x->failed, 10);
        pthread_mutex_unlock(&x->lock);
        collect(x);
    }
    if (!x->eos) player_log("omx: the encoder's end did not come in two seconds");
}

bool player_omxenc_pull(void *enc, megler_codec_unit *u)
{
    omx_encoder *x = (omx_encoder *)enc;
    collect(x);
    free(x->given);
    if (!(x->given = x->head)) return false;
    x->head = x->given->next;
    if (!x->head) x->tail = NULL;
    x->taken++;
    u->data = x->given->data;
    u->size = x->given->size;
    u->time_us = x->given->time_us;
    u->key = x->given->key;
    return true;
}

void player_omxenc_bits(void *enc, int bits)
{
    omx_encoder *x = (omx_encoder *)enc;
    OMX_VIDEO_CONFIG_BITRATETYPE r;
    INIT(r);
    r.nPortIndex = 1;
    r.nEncodeBitrate = (OMX_U32)bits;
    if (OMX_SetConfig(x->h, OMX_IndexConfigVideoBitrate, &r) != OMX_ErrorNone) player_log("omx: the encoder keeps its bits a second: %d refused", bits);
}

void player_omxenc_close(void *enc)
{
    omx_encoder *x = (omx_encoder *)enc;
    player_log("omx: the encoder closed after %d pictures: %d units taken, %u KB", x->put, x->taken, (unsigned)(x->bytes / 1024));
    let_go(x);
}

bool player_omxenc_any(void) { return g_all != NULL; }

/* The process ends: what is open is the phone's again (omx.c's player_omx_end, on a thread nobody waits for longer than a moment). */
void player_omxenc_give_back(void)
{
    omx_encoder *x;
    pthread_mutex_lock(&g_all_lock);
    for (x = g_all; x; x = x->other) {
        int i;
        if (x->state == OMX_StateExecuting) state_set(x, OMX_StateIdle, 400);
        if (x->state == OMX_StateIdle && OMX_SendCommand(x->h, OMX_CommandStateSet, OMX_StateLoaded, NULL) == OMX_ErrorNone) {
            for (i = 0; i < x->nin; i++) OMX_FreeBuffer(x->h, 0, x->in[i]);
            for (i = 0; i < x->nout; i++) OMX_FreeBuffer(x->h, 1, x->out[i]);
            pthread_mutex_lock(&x->lock);
            WAIT_FOR(x, x->state == OMX_StateLoaded, 400);
            pthread_mutex_unlock(&x->lock);
        }
        player_omx_component_free(x->h);
    }
    g_all = NULL;
    pthread_mutex_unlock(&g_all_lock);
}

/* ------------------------------------------------------------------------------------------------- --tool encode */

static double ms_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000 + (double)t.tv_nsec / 1e6;
}

int player_omxenc_try(int w, int h, int pictures, const char *file)
{
    megler_codec_want want = { w, h, 30, w * h * 4, 30, MEGLER_CODEC_BT601 };
    megler_codec_picture p;
    megler_codec_unit u;
    uint8_t *nv12 = (uint8_t *)malloc((size_t)w * (size_t)h * 3 / 2);
    FILE *f = fopen(file, "wb");
    void *e = f && nv12 && w > 0 && h > 0 && !((w | h) & 1) ? player_omxenc_open(&want) : NULL;
    int i, x, y, units = 0, keys = 0;
    double from, longest = 0;
    if (!e) {
        printf("encode: no encoder for %dx%d\n", w, h);
        return 1;
    }
    memset(&p, 0, sizeof(p));
    p.format = MEGLER_CODEC_NV12;
    p.width = w;
    p.height = h;
    p.data = nv12;
    p.chroma = nv12 + (size_t)w * (size_t)h;
    p.stride = p.chroma_stride = w;
    from = ms_now();
    for (i = 0; i < pictures; i++) {
        double t;
        /* (Bars that go by to the left on a slope of grey, and colours by the corner: what is out of place is seen.) */
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) nv12[y * w + x] = (uint8_t)(((x + i * 4) / 32 % 2 ? 40 : 0) + 16 + (x + y) * 160 / (w + h));
        for (y = 0; y < h / 2; y++) for (x = 0; x < w / 2; x++) {
            uint8_t *c = nv12 + w * h + y * w + 2 * x;
            c[0] = (uint8_t)(x < w / 4 ? 90 : 160);
            c[1] = (uint8_t)(y < h / 4 ? 90 : 170);
        }
        p.time_us = i * 33333ll;
        t = ms_now();
        if (!player_omxenc_put(e, &p, i == pictures / 2)) break;
        t = ms_now() - t;
        if (t > longest) longest = t;
        if (i == pictures / 2) player_omxenc_bits(e, want.bits / 2);
        while (player_omxenc_pull(e, &u)) fwrite(u.data, 1, u.size, f), units++, keys += u.key;
    }
    player_omxenc_end(e);
    while (player_omxenc_pull(e, &u)) fwrite(u.data, 1, u.size, f), units++, keys += u.key;
    printf("encode: %dx%d: %d pictures of %d put, %d units out, %d of them alone, %ld bytes, in %.0f ms (the longest wait for one %.1f)\n", w, h, i, pictures, units, keys, ftell(f), ms_now() - from, longest);
    player_omxenc_close(e);
    fclose(f);
    free(nv12);
    return units == pictures ? 0 : 1;
}
