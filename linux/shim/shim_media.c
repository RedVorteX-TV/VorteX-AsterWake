// AMediaCodec / AMediaFormat on Linux: H.264 ("video/avc") and AAC ("audio/mp4a-latm") decoded by the system's FFmpeg (libavcodec), opened at run time; any other type gives
// NULL, as for a type the device has no decoder for, so the host's own paths run (dav1d and libvpx for AV1 / VP9). Without libavcodec H.264 and AAC stay off as before.
// The host's callers (dm/host/plat/movie_avc_android.c, dm/host/android/aac_android.c) use MediaCodec synchronously: one input buffer is taken, filled and queued, and outputs are
// taken until none is ready. Here that is done in step: a queued input is sent to libavcodec at once and every frame it gives is kept as an output buffer.
// No FFmpeg header is used: libavcodec's structs change between versions, so only fields whose place has not moved since FFmpeg 4 are touched (AVPacket's pts / data / size, AVFrame's
// data / linesize / width / height / nb_samples / format, AVCodec's type, AVCodecParameters' type / id / extradata), and the rest goes through functions and AVOptions.
// Video pictures come out in presentation order; their times are the queued inputs' times in increasing order (B-frames reorder, the times of the pictures do not), so AVFrame's pts,
// whose place moved, is not read. NX_AVCODEC=0 turns the decoders off (H.264 and AAC then stay off, as before 2026-12-12)
#include <media/NdkMediaCodec.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- AMediaFormat: ints and buffers by name
struct AMediaFormat { struct { char name[40]; int32_t v; } i[32]; int n; struct { char name[16]; uint8_t *p; size_t n; } b[4]; int nb; char mime[48]; };
#define K(n, s) const char *AMEDIAFORMAT_KEY_##n = s
K(CHANNEL_COUNT, "channel-count"); K(COLOR_FORMAT, "color-format"); K(COLOR_RANGE, "color-range"); K(COLOR_STANDARD, "color-standard"); K(DISPLAY_CROP, "crop"); K(HEIGHT, "height");
K(IS_ADTS, "is-adts"); K(MAX_INPUT_SIZE, "max-input-size"); K(MIME, "mime"); K(PCM_ENCODING, "pcm-encoding"); K(SAMPLE_RATE, "sample-rate"); K(SLICE_HEIGHT, "slice-height");
K(STRIDE, "stride"); K(WIDTH, "width");
AMediaFormat *AMediaFormat_new(void) { return calloc(1, sizeof(AMediaFormat)); }
media_status_t AMediaFormat_delete(AMediaFormat *f) { if (f) for (int k = 0; k < f->nb; k++) free(f->b[k].p); free(f); return AMEDIA_OK; }
const char *AMediaFormat_toString(AMediaFormat *f) { (void)f; return "{}"; }
bool AMediaFormat_getInt32(AMediaFormat *f, const char *name, int32_t *out) { for (int k = 0; f && k < f->n; k++) if (!strcmp(f->i[k].name, name)) { *out = f->i[k].v; return true; } return false; }
bool AMediaFormat_getRect(AMediaFormat *f, const char *name, int32_t *l, int32_t *t, int32_t *r, int32_t *b) { (void)f; (void)name; (void)l; (void)t; (void)r; (void)b; return false; }
void AMediaFormat_setInt32(AMediaFormat *f, const char *name, int32_t v) {
    if (!f) return;
    for (int k = 0; k < f->n; k++) if (!strcmp(f->i[k].name, name)) { f->i[k].v = v; return; }
    if (f->n < 32) { strncpy(f->i[f->n].name, name, sizeof f->i[0].name - 1); f->i[f->n++].v = v; }
}
void AMediaFormat_setString(AMediaFormat *f, const char *name, const char *value) { if (f && value && !strcmp(name, "mime")) snprintf(f->mime, sizeof f->mime, "%s", value); }
void AMediaFormat_setBuffer(AMediaFormat *f, const char *name, const void *data, size_t size) {
    if (!f || !data) return;
    int k = 0; while (k < f->nb && strcmp(f->b[k].name, name)) k++;
    if (k == f->nb) { if (f->nb == 4) return; f->nb++; snprintf(f->b[k].name, sizeof f->b[k].name, "%s", name); } else free(f->b[k].p);
    f->b[k].p = malloc(size ? size : 1); f->b[k].n = f->b[k].p ? size : 0; if (f->b[k].p) memcpy(f->b[k].p, data, size);
}
static const uint8_t *fmt_buf(const AMediaFormat *f, const char *name, size_t *n) { for (int k = 0; f && k < f->nb; k++) if (!strcmp(f->b[k].name, name)) { *n = f->b[k].n; return f->b[k].p; } *n = 0; return NULL; }

// ---- libavcodec, opened once
static struct {
    int tried, ok; char so[32];
    void *(*find_by_name)(const char *); void *(*alloc_ctx)(const void *); int (*open2)(void *, const void *, void **); void (*free_ctx)(void **);
    int (*send)(void *, const void *); int (*recv)(void *, void *); void (*flush)(void *);
    void *(*pkt_alloc)(void); void (*pkt_free)(void **); void *(*frm_alloc)(void); void (*frm_free)(void **); void (*frm_unref)(void *);
    void *(*par_alloc)(void); void (*par_free)(void **); int (*par_to_ctx)(void *, const void *); void *(*mallocz)(size_t);
    int (*opt_set)(void *, const char *, const char *, int); int (*opt_get_int)(void *, const char *, int, int64_t *); int (*opt_get_chl)(void *, const char *, int, void *);
} AV;
#define AVERROR_EAGAIN (-11)
#define AVERROR_EOF (-(int)(('E') | ('O' << 8) | ('F' << 16) | ((unsigned)' ' << 24)))
static int av_load(void) {
    if (AV.tried) return AV.ok;
    AV.tried = 1;
    const char *e = getenv("NX_AVCODEC"); if (e && *e == '0') return 0;
    void *h = NULL;
    for (int v = 62; v >= 58 && !h; v--) { snprintf(AV.so, sizeof AV.so, "libavcodec.so.%d", v); h = dlopen(AV.so, RTLD_NOW | RTLD_LOCAL); }
    if (!h) { fprintf(stderr, "[dm] [RED] movie: no libavcodec (FFmpeg 4-8) on this system: H.264 movies and AAC sound stay off\n"); return 0; }
    #define S(f, n) if (!(*(void **)&AV.f = dlsym(h, n))) { fprintf(stderr, "[dm] [RED] movie: %s has no %s: H.264 movies and AAC sound stay off\n", AV.so, n); return 0; }
    S(find_by_name, "avcodec_find_decoder_by_name") S(alloc_ctx, "avcodec_alloc_context3") S(open2, "avcodec_open2") S(free_ctx, "avcodec_free_context")
    S(send, "avcodec_send_packet") S(recv, "avcodec_receive_frame") S(flush, "avcodec_flush_buffers")
    S(pkt_alloc, "av_packet_alloc") S(pkt_free, "av_packet_free") S(frm_alloc, "av_frame_alloc") S(frm_free, "av_frame_free") S(frm_unref, "av_frame_unref")
    S(par_alloc, "avcodec_parameters_alloc") S(par_free, "avcodec_parameters_free") S(par_to_ctx, "avcodec_parameters_to_context") S(mallocz, "av_mallocz")
    S(opt_set, "av_opt_set") S(opt_get_int, "av_opt_get_int")
    #undef S
    *(void **)&AV.opt_get_chl = dlsym(h, "av_opt_get_chlayout");   // FFmpeg 5.1 on; older ones answer "ac"
    return AV.ok = 1;
}
// fields that stayed in place (FFmpeg 4.0 - 8.x, 64-bit)
#define PKT_PTS(p) (*(int64_t *)((char *)(p) + 8))
#define PKT_DATA(p) (*(uint8_t **)((char *)(p) + 24))
#define PKT_SIZE(p) (*(int *)((char *)(p) + 32))
#define FRM_DATA(f, i) (((uint8_t **)(f))[i])
#define FRM_LINE(f, i) (((int *)((char *)(f) + 64))[i])
#define FRM_W(f) (*(int *)((char *)(f) + 104))
#define FRM_H(f) (*(int *)((char *)(f) + 108))
#define FRM_NS(f) (*(int *)((char *)(f) + 112))
#define FRM_FMT(f) (*(int *)((char *)(f) + 116))
#define CODEC_TYPE(c) (*(int *)((char *)(c) + 16))
#define CODEC_ID(c) (*(int *)((char *)(c) + 20))
enum { PIX_YUV420P = 0, PIX_YUVJ420P = 12, PIX_NV12 = 23 };
enum { SMP_S16 = 1, SMP_S32 = 2, SMP_FLT = 3, SMP_S16P = 6, SMP_S32P = 7, SMP_FLTP = 8 };

// ---- AMediaCodec
#define NOUT 24
struct AMediaCodec {
    int audio; const void *codec; void *ctx, *pkt, *frm; char name[64];
    uint8_t *in; size_t in_cap; int in_busy;
    uint8_t *csd; size_t csd_n; int csd_sent;                     // video: SPS / PPS in Annex B, put before the first access unit (also given as extradata)
    struct { uint8_t *p; size_t n; int64_t pts; uint32_t flags; } out[NOUT]; int nout, held;   // held: outputs handed to the caller and not released yet (the first `held`)
    int64_t pend[64]; int npend;                                   // video: the inputs' times not given to a picture yet (sorted)
    int fw, fh, fcf, frange, fch, frate, fmt_sent, eos_in, eos_out, red;
};
static const char *const *names_for(const char *mime, int *audio) {
    static const char *const avc[] = {"h264", "libopenh264", NULL}, *const aac[] = {"aac", "libfdk_aac", NULL};
    if (!strcmp(mime, "video/avc")) { *audio = 0; return avc; }
    if (!strcmp(mime, "audio/mp4a-latm")) { *audio = 1; return aac; }
    return NULL;
}
AMediaCodec *AMediaCodec_createDecoderByType(const char *mime) {
    int audio = 0; const char *const *nm = mime ? names_for(mime, &audio) : NULL;
    if (!nm || !av_load()) return NULL;
    const void *codec = NULL; const char *n = NULL;
    for (; *nm && !codec; nm++) { codec = AV.find_by_name(*nm); n = *nm; }
    if (!codec) { fprintf(stderr, "[dm] [RED] movie: %s has no decoder for %s\n", AV.so, mime); return NULL; }
    AMediaCodec *c = calloc(1, sizeof *c); if (!c) return NULL;
    c->audio = audio; c->codec = codec; snprintf(c->name, sizeof c->name, "%s %s", AV.so, n);
    return c;
}
static void out_clear(AMediaCodec *c) { for (int k = 0; k < c->nout; k++) free(c->out[k].p); c->nout = c->held = 0; }
static void close_ctx(AMediaCodec *c) {
    if (c->ctx) AV.free_ctx(&c->ctx);
    if (c->pkt) AV.pkt_free(&c->pkt);
    if (c->frm) AV.frm_free(&c->frm);
}
media_status_t AMediaCodec_delete(AMediaCodec *c) { if (!c) return AMEDIA_OK; close_ctx(c); out_clear(c); free(c->in); free(c->csd); free(c); return AMEDIA_OK; }
media_status_t AMediaCodec_configure(AMediaCodec *c, const AMediaFormat *f, ANativeWindow *s, AMediaCrypto *y, uint32_t flags) {
    (void)s; (void)y; (void)flags;
    if (!c || !f) return AMEDIA_ERROR_INVALID_OBJECT;
    close_ctx(c);
    int32_t v = 0;
    c->in_cap = AMediaFormat_getInt32((AMediaFormat *)f, "max-input-size", &v) && v > 0 ? (size_t)v : 1 << 20;
    if (c->in_cap < (1 << 20)) c->in_cap = 1 << 20;
    free(c->in); c->in = malloc(c->in_cap); if (!c->in) return AMEDIA_ERROR_UNKNOWN;
    if (!(c->ctx = AV.alloc_ctx(c->codec)) || !(c->pkt = AV.pkt_alloc()) || !(c->frm = AV.frm_alloc())) { close_ctx(c); return AMEDIA_ERROR_UNKNOWN; }
    // extradata through AVCodecParameters (its type / id / extradata / extradata_size come first in every version): AAC's AudioSpecificConfig, or the H.264 SPS and PPS
    size_t n0 = 0, n1 = 0; const uint8_t *b0 = fmt_buf(f, "csd-0", &n0), *b1 = fmt_buf(f, "csd-1", &n1);
    free(c->csd); c->csd = NULL; c->csd_n = 0; c->csd_sent = 0;
    if (n0 + n1) {
        void *par = AV.par_alloc();
        uint8_t *x = AV.mallocz(n0 + n1 + 64);
        if (par && x) {
            if (n0) memcpy(x, b0, n0); if (n1) memcpy(x + n0, b1, n1);
            *(int *)par = CODEC_TYPE(c->codec); *(int *)((char *)par + 4) = CODEC_ID(c->codec);
            *(uint8_t **)((char *)par + 16) = x; *(int *)((char *)par + 24) = (int)(n0 + n1);
            if (AV.par_to_ctx(c->ctx, par) < 0 && !c->red++) fprintf(stderr, "[dm] [RED] movie: %s: the codec configuration was not taken\n", c->name);
        }
        if (par) AV.par_free(&par);   // (frees x too)
        if (!c->audio && (c->csd = malloc(n0 + n1))) { if (n0) memcpy(c->csd, b0, n0); if (n1) memcpy(c->csd + n0, b1, n1); c->csd_n = n0 + n1; }
    }
    if (!c->audio) AV.opt_set(c->ctx, "threads", "3", 0);   // (frame threads: two pictures of delay, within the callers' 8 pending; MediaCodec has some too)
    if (AV.open2(c->ctx, c->codec, NULL) < 0) { fprintf(stderr, "[dm] [RED] movie: %s refuses the configuration\n", c->name); close_ctx(c); return AMEDIA_ERROR_UNSUPPORTED; }
    c->fw = AMediaFormat_getInt32((AMediaFormat *)f, "width", &v) ? v : 0; c->fh = AMediaFormat_getInt32((AMediaFormat *)f, "height", &v) ? v : 0;
    c->frate = AMediaFormat_getInt32((AMediaFormat *)f, "sample-rate", &v) ? v : 0; c->fch = AMediaFormat_getInt32((AMediaFormat *)f, "channel-count", &v) ? v : 0;
    c->fmt_sent = 0; c->eos_in = c->eos_out = 0; c->npend = 0; out_clear(c);
    return AMEDIA_OK;
}
media_status_t AMediaCodec_start(AMediaCodec *c) { return c && c->ctx ? AMEDIA_OK : AMEDIA_ERROR_INVALID_OBJECT; }
media_status_t AMediaCodec_stop(AMediaCodec *c) { (void)c; return AMEDIA_OK; }
media_status_t AMediaCodec_flush(AMediaCodec *c) {
    if (!c || !c->ctx) return AMEDIA_OK;
    AV.flush(c->ctx); out_clear(c); c->npend = 0; c->eos_in = c->eos_out = 0; c->in_busy = 0;
    return AMEDIA_OK;
}
static int push_out(AMediaCodec *c, uint8_t *p, size_t n, int64_t pts, uint32_t flags) {
    if (c->nout == NOUT) { if (!c->red++) fprintf(stderr, "[dm] [RED] movie: %s: output queue full, a picture dropped\n", c->name); free(p); return 0; }
    c->out[c->nout].p = p; c->out[c->nout].n = n; c->out[c->nout].pts = pts; c->out[c->nout].flags = flags; c->nout++;
    return 1;
}
static int64_t next_pts(AMediaCodec *c) {   // the smallest time not given to a picture yet
    if (!c->npend) return 0;
    int64_t t = c->pend[0]; memmove(c->pend, c->pend + 1, (size_t)--c->npend * sizeof c->pend[0]); return t;
}
static void keep_video(AMediaCodec *c, void *f) {
    int fmt = FRM_FMT(f), w = FRM_W(f), h = FRM_H(f);
    if (w <= 0 || h <= 0) return;
    if (fmt != PIX_YUV420P && fmt != PIX_YUVJ420P && fmt != PIX_NV12) { if (!c->red++) fprintf(stderr, "[dm] [RED] movie: %s gives pixel format %d, which the host cannot read: no pictures\n", c->name, fmt); next_pts(c); return; }
    int nv12 = fmt == PIX_NV12, cw = (w + 1) / 2, chh = (h + 1) / 2;
    size_t n = (size_t)w * h + (size_t)cw * chh * 2;
    uint8_t *p = malloc(n); if (!p) return;
    for (int y = 0; y < h; y++) memcpy(p + (size_t)y * w, FRM_DATA(f, 0) + (size_t)y * FRM_LINE(f, 0), (size_t)w);
    uint8_t *u = p + (size_t)w * h;
    if (nv12) for (int y = 0; y < chh; y++) memcpy(u + (size_t)y * cw * 2, FRM_DATA(f, 1) + (size_t)y * FRM_LINE(f, 1), (size_t)cw * 2);
    else for (int y = 0; y < chh; y++) {
        memcpy(u + (size_t)y * cw, FRM_DATA(f, 1) + (size_t)y * FRM_LINE(f, 1), (size_t)cw);
        memcpy(u + (size_t)cw * chh + (size_t)y * cw, FRM_DATA(f, 2) + (size_t)y * FRM_LINE(f, 2), (size_t)cw);
    }
    int cf = nv12 ? 21 : 19, range = fmt == PIX_YUVJ420P;
    if (!c->fmt_sent || w != c->fw || h != c->fh || cf != c->fcf || range != c->frange) { c->fw = w; c->fh = h; c->fcf = cf; c->frange = range; c->fmt_sent = 1; push_out(c, NULL, 0, -1, 0x80000000u); }
    push_out(c, p, n, next_pts(c), 0);
}
static int audio_channels(AMediaCodec *c) {
    int64_t v = 0;
    if (AV.opt_get_chl) { struct { int order, nb; uint64_t m; void *op; } l = {0}; if (AV.opt_get_chl(c->ctx, "ch_layout", 0, &l) >= 0 && l.nb > 0) return l.nb; }
    if (AV.opt_get_int(c->ctx, "ac", 0, &v) >= 0 && v > 0) return (int)v;
    return c->fch > 0 ? c->fch : 2;
}
static void keep_audio(AMediaCodec *c, void *f) {
    int ns = FRM_NS(f), fmt = FRM_FMT(f), ch = audio_channels(c); int64_t rate = 0;
    if (ns <= 0 || ch <= 0 || ch > 8) return;
    AV.opt_get_int(c->ctx, "ar", 0, &rate);
    int planar = fmt == SMP_S16P || fmt == SMP_S32P || fmt == SMP_FLTP;
    if (fmt != SMP_S16 && fmt != SMP_S32 && fmt != SMP_FLT && !planar) { if (!c->red++) fprintf(stderr, "[dm] [RED] movie: %s gives sample format %d: silence\n", c->name, fmt); return; }
    int16_t *o = malloc((size_t)ns * ch * 2); if (!o) return;
    uint8_t **ext = *(uint8_t ***)((char *)f + 96);   // extended_data: one pointer a channel when planar
    for (int i = 0; i < ns; i++) for (int k = 0; k < ch; k++) {
        const uint8_t *src = planar ? ext[k] : FRM_DATA(f, 0); size_t at = planar ? (size_t)i : (size_t)i * ch + k; float x;
        switch (fmt) {
        case SMP_S16: case SMP_S16P: o[i * ch + k] = ((const int16_t *)src)[at]; continue;
        case SMP_S32: case SMP_S32P: o[i * ch + k] = (int16_t)(((const int32_t *)src)[at] >> 16); continue;
        default: x = ((const float *)src)[at] * 32767.f; o[i * ch + k] = (int16_t)(x > 32767.f ? 32767 : x < -32768.f ? -32768 : x);
        }
    }
    if (!c->fmt_sent || ch != c->fch || (rate > 0 && rate != c->frate)) { c->fch = ch; if (rate > 0) c->frate = (int)rate; c->fmt_sent = 1; push_out(c, NULL, 0, -1, 0x80000000u); }
    push_out(c, (uint8_t *)o, (size_t)ns * ch * 2, 0, 0);
}
static void receive(AMediaCodec *c) {   // every frame libavcodec has ready
    for (;;) {
        int r = AV.recv(c->ctx, c->frm);
        if (r == AVERROR_EOF) { if (c->eos_in && !c->eos_out) { c->eos_out = 1; push_out(c, NULL, 0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM); } return; }
        if (r < 0) return;
        if (c->audio) keep_audio(c, c->frm); else keep_video(c, c->frm);
        AV.frm_unref(c->frm);
    }
}
ssize_t AMediaCodec_dequeueInputBuffer(AMediaCodec *c, int64_t us) { (void)us; if (!c || !c->ctx || c->in_busy || c->nout >= NOUT - 4) return AMEDIACODEC_INFO_TRY_AGAIN_LATER; c->in_busy = 1; return 0; }
uint8_t *AMediaCodec_getInputBuffer(AMediaCodec *c, size_t idx, size_t *n) { if (!c || idx || !c->in) { if (n) *n = 0; return NULL; } if (n) *n = c->in_cap; return c->in; }
media_status_t AMediaCodec_queueInputBuffer(AMediaCodec *c, size_t idx, off_t off, size_t size, uint64_t t, uint32_t flags) {
    if (!c || !c->ctx || idx) return AMEDIA_ERROR_INVALID_OBJECT;
    c->in_busy = 0;
    if (flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) {
        if (size) { /* (the callers send end-of-stream empty) */ }
        c->eos_in = 1; AV.send(c->ctx, NULL); receive(c);
        return AMEDIA_OK;
    }
    if (!size || (size_t)off + size > c->in_cap) return AMEDIA_OK;
    uint8_t *data = c->in + off; uint8_t *tmp = NULL;
    if (!c->audio && c->csd_n && !c->csd_sent) {   // the parameter sets before the first access unit, in the stream as well as in the extradata
        if ((tmp = malloc(c->csd_n + size + 64))) { memcpy(tmp, c->csd, c->csd_n); memcpy(tmp + c->csd_n, data, size); memset(tmp + c->csd_n + size, 0, 64); data = tmp; size += c->csd_n; }
        c->csd_sent = 1;
    }
    PKT_DATA(c->pkt) = data; PKT_SIZE(c->pkt) = (int)size; PKT_PTS(c->pkt) = (int64_t)t;
    if (!c->audio) {   // the time joins the sorted list of times still to come out
        if (c->npend == 64) memmove(c->pend, c->pend + 1, (size_t)--c->npend * sizeof c->pend[0]);
        int k = c->npend; while (k > 0 && c->pend[k - 1] > (int64_t)t) { c->pend[k] = c->pend[k - 1]; k--; }
        c->pend[k] = (int64_t)t; c->npend++;
    }
    int r;
    while ((r = AV.send(c->ctx, c->pkt)) == AVERROR_EAGAIN) { int before = c->nout; receive(c); if (c->nout == before) break; }
    receive(c);
    PKT_DATA(c->pkt) = NULL; PKT_SIZE(c->pkt) = 0;
    free(tmp);
    if (r < 0 && r != AVERROR_EAGAIN && !c->red++) fprintf(stderr, "[dm] [RED] movie: %s: a packet was refused (%d)\n", c->name, r);
    return AMEDIA_OK;
}
ssize_t AMediaCodec_dequeueOutputBuffer(AMediaCodec *c, AMediaCodecBufferInfo *info, int64_t us) {
    (void)us;
    if (!c || c->held >= c->nout) return AMEDIACODEC_INFO_TRY_AGAIN_LATER;
    if (c->out[c->held].flags & 0x80000000u) {   // a format change: it goes out of the queue at once
        free(c->out[c->held].p); memmove(c->out + c->held, c->out + c->held + 1, (size_t)(--c->nout - c->held) * sizeof c->out[0]);
        return AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED;
    }
    int k = c->held++;
    if (info) { info->offset = 0; info->size = (int32_t)c->out[k].n; info->presentationTimeUs = c->out[k].pts; info->flags = c->out[k].flags; }
    return k;
}
uint8_t *AMediaCodec_getOutputBuffer(AMediaCodec *c, size_t idx, size_t *n) { if (!c || (int)idx >= c->held) { if (n) *n = 0; return NULL; } if (n) *n = c->out[idx].n; return c->out[idx].p; }
media_status_t AMediaCodec_releaseOutputBuffer(AMediaCodec *c, size_t idx, bool render) {
    (void)render;
    if (!c || (int)idx >= c->held) return AMEDIA_ERROR_INVALID_PARAMETER;
    free(c->out[idx].p); memmove(c->out + idx, c->out + idx + 1, (size_t)(c->nout - (int)idx - 1) * sizeof c->out[0]); c->nout--; c->held--;
    return AMEDIA_OK;
}
AMediaFormat *AMediaCodec_getOutputFormat(AMediaCodec *c) {
    AMediaFormat *f = AMediaFormat_new(); if (!f || !c) return f;
    if (c->audio) {
        AMediaFormat_setInt32(f, "channel-count", c->fch); AMediaFormat_setInt32(f, "sample-rate", c->frate); AMediaFormat_setInt32(f, "pcm-encoding", 2);
    } else {
        AMediaFormat_setInt32(f, "width", c->fw); AMediaFormat_setInt32(f, "height", c->fh); AMediaFormat_setInt32(f, "stride", c->fw); AMediaFormat_setInt32(f, "slice-height", c->fh);
        AMediaFormat_setInt32(f, "color-format", c->fcf ? c->fcf : 19); if (c->frange) AMediaFormat_setInt32(f, "color-range", 1);
    }
    return f;
}
media_status_t AMediaCodec_getName(AMediaCodec *c, char **name) { if (!c || !name) return AMEDIA_ERROR_INVALID_OBJECT; *name = strdup(c->name); return AMEDIA_OK; }
void AMediaCodec_releaseName(AMediaCodec *c, char *name) { (void)c; free(name); }
