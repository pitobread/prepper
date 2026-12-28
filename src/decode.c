/* Module 1 — Decoder & Metadata Probe (ffmpeg). */

#include "prepper/decode.h"
#include "internal.h"

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>
#include <libavutil/opt.h>
#include <libavutil/channel_layout.h>
#include <libavutil/dict.h>

#include <errno.h>
#include <stdlib.h>
#include <string.h>

struct PPDecode {
    AVFormatContext *fmt;
    AVCodecContext  *ctx;
    SwrContext      *swr;
    int              stream;
    PPDecodeInfo     info;
    AVFrame         *frame;
    float           *scratch;   /* resampled mono output, cap samples */
    int              scratch_cap;
};

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!src) { dst[0] = 0; return; }
    strncpy(dst, src, cap - 1); dst[cap - 1] = 0;
}

int pp_decode_open(PPDecode **out, const char *path)
{
    if (!out || !path) return PP_ERROR(EINVAL);
    PPDecode *d = calloc(1, sizeof(*d));
    if (!d) return PP_ERROR(ENOMEM);
    int r = avformat_open_input(&d->fmt, path, NULL, NULL);
    if (r < 0) { free(d); return PP_ERROR(EIO); }
    if (avformat_find_stream_info(d->fmt, NULL) < 0) {
        avformat_close_input(&d->fmt); free(d); return PP_ERROR(EIO);
    }
    d->stream = av_find_best_stream(d->fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (d->stream < 0) {
        avformat_close_input(&d->fmt); free(d); return PP_ERROR(ENOENT);
    }
    AVStream *st = d->fmt->streams[d->stream];
    const AVCodec *codec = avcodec_find_decoder(st->codecpar->codec_id);
    if (!codec) { avformat_close_input(&d->fmt); free(d); return PP_ERROR(ENOENT); }
    d->ctx = avcodec_alloc_context3(codec);
    if (!d->ctx) { avformat_close_input(&d->fmt); free(d); return PP_ERROR(ENOMEM); }
    if (avcodec_parameters_to_context(d->ctx, st->codecpar) < 0) {
        avcodec_free_context(&d->ctx); avformat_close_input(&d->fmt); free(d);
        return PP_ERROR(EIO);
    }
    if (avcodec_open2(d->ctx, codec, NULL) < 0) {
        avcodec_free_context(&d->ctx); avformat_close_input(&d->fmt); free(d);
        return PP_ERROR(EIO);
    }
    /* Resampler to mono f32 at native rate. */
    AVChannelLayout out_lay = AV_CHANNEL_LAYOUT_MONO;
    if (swr_alloc_set_opts2(&d->swr, &out_lay, AV_SAMPLE_FMT_FLT,
                            d->ctx->sample_rate, &d->ctx->ch_layout,
                            d->ctx->sample_fmt, d->ctx->sample_rate, 0, NULL) < 0
        || swr_init(d->swr) < 0) {
        swr_free(&d->swr); avcodec_free_context(&d->ctx);
        avformat_close_input(&d->fmt); free(d); return PP_ERROR(EIO);
    }
    d->frame = av_frame_alloc();
    if (!d->frame) { pp_decode_close(&d); return PP_ERROR(ENOMEM); }
    d->scratch_cap = 48000;
    d->scratch = malloc(sizeof(float) * (size_t)d->scratch_cap);
    if (!d->scratch) { pp_decode_close(&d); return PP_ERROR(ENOMEM); }

    /* Fill info. */
    d->info.sample_rate = d->ctx->sample_rate;
    d->info.channels = d->ctx->ch_layout.nb_channels;
    d->info.file_size = d->fmt->pb ? d->fmt->pb->seekable ? 0 : 0 : 0;
    if (st->duration > 0 && st->time_base.den)
        d->info.duration_s = (double)st->duration * st->time_base.num / st->time_base.den;
    else if (d->fmt->duration > 0)
        d->info.duration_s = (double)d->fmt->duration / AV_TIME_BASE;
    d->info.nominal_bitrate_bps = st->codecpar->bit_rate > 0 ? (int)st->codecpar->bit_rate
                                  : d->fmt->bit_rate > 0 ? (int)d->fmt->bit_rate : 0;
    copy_str(d->info.container, sizeof(d->info.container), d->fmt->iformat->name);
    copy_str(d->info.codec, sizeof(d->info.codec), codec->name);
    const AVDictionaryEntry *enc = av_dict_get(st->metadata, "encoder", NULL, 0);
    if (enc) copy_str(d->info.encoder, sizeof(d->info.encoder), enc->value);
    /* File size via the format context when available. */
    if (d->fmt->pb && d->fmt->pb->seekable) {
        int64_t cur = avio_tell(d->fmt->pb);
        avio_seek(d->fmt->pb, 0, SEEK_END);
        d->info.file_size = avio_tell(d->fmt->pb);
        avio_seek(d->fmt->pb, cur, SEEK_SET);
    }
    *out = d;
    return 0;
}

void pp_decode_close(PPDecode **p)
{
    if (!p || !*p) return;
    PPDecode *d = *p;
    if (d->swr) swr_free(&d->swr);
    if (d->frame) av_frame_free(&d->frame);
    free(d->scratch);
    if (d->ctx) avcodec_free_context(&d->ctx);
    if (d->fmt) avformat_close_input(&d->fmt);
    free(d);
    *p = NULL;
}

const PPDecodeInfo *pp_decode_info(const PPDecode *d)
{
    return d ? &d->info : NULL;
}

int64_t pp_decode_read(PPDecode *d, float *out, int64_t nb_samples)
{
    if (!d || !out || nb_samples <= 0) return PP_ERROR(EINVAL);
    int64_t got = 0;
    bool eof = false;
    while (got < nb_samples && !eof) {
        if (!d->frame->nb_samples) {
            int r = avcodec_receive_frame(d->ctx, d->frame);
            if (r == AVERROR(EAGAIN)) {
                AVPacket *pkt = av_packet_alloc();
                int rr = av_read_frame(d->fmt, pkt);
                if (rr < 0) { av_packet_free(&pkt); eof = true; }
                else {
                    if (pkt->stream_index == d->stream)
                        avcodec_send_packet(d->ctx, pkt);
                    av_packet_free(&pkt);
                }
                continue;
            }
            if (r == AVERROR_EOF || r < 0) { eof = true; continue; }
        }
        /* Resample this frame to mono f32 into the scratch buffer. */
        int produced = swr_convert(d->swr, (uint8_t **)&d->scratch, d->scratch_cap,
                                   (const uint8_t **)d->frame->extended_data,
                                   d->frame->nb_samples);
        av_frame_unref(d->frame);
        if (produced <= 0) continue;
        int64_t take = PP_MIN((int64_t)produced, nb_samples - got);
        memcpy(out + got, d->scratch, (size_t)take * sizeof(float));
        got += take;
    }
    return got;
}

int pp_decode_all(const char *path, float **mono, int64_t *nb, int *rate)
{
    PPDecode *d = NULL;
    int r = pp_decode_open(&d, path);
    if (r < 0) return r;
    int native_rate = d->info.sample_rate;
    int64_t cap = d->info.duration_s > 0
                ? (int64_t)(d->info.duration_s * native_rate) + 44100 : 1 << 20;
    float *buf = malloc(sizeof(float) * (size_t)cap);
    if (!buf) { pp_decode_close(&d); return PP_ERROR(ENOMEM); }
    int64_t got = 0;
    while (got < cap) {
        int64_t n = pp_decode_read(d, buf + got, cap - got);
        if (n <= 0) break;
        got += n;
        if (got == cap) {
            cap *= 2;
            float *nb2 = realloc(buf, sizeof(float) * (size_t)cap);
            if (!nb2) break;
            buf = nb2;
        }
    }
    pp_decode_close(&d);
    if (mono) *mono = buf; else free(buf);
    if (nb) *nb = got;
    if (rate) *rate = native_rate;
    return 0;
}