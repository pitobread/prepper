/* Module 1 — Decoder & Metadata Probe.
 *
 * ffmpeg (libavformat/libavcodec/libswresample) decodes MP3, FLAC, WAV, AIFF
 * and OGG to mono float32 at the file's native sample rate. The probe reports
 * nominal bitrate, sample rate, channel count, container/codec, and the
 * encoder tag (LAME, Xing, VBR flag) read from the stream metadata and the
 * Xing/LAME header. Same decoder stack cyanbox uses (src/audio/decode.c),
 * kept here so prepper has no UI/Rekordbox coupling.
 */

#ifndef PREPPER_DECODE_H
#define PREPPER_DECODE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "prepper/prepper.h"

typedef struct PPDecode PPDecode;

typedef struct PPDecodeInfo {
    int      sample_rate;         /* native rate of the decoded stream */
    int      channels;            /* channels before mixdown */
    int64_t  nb_samples;          /* mono frames after mixdown (duration * rate) */
    double   duration_s;
    int64_t  file_size;
    char     container[32];       /* "mp3", "flac", "wav", "aiff", "ogg" ... */
    char     codec[32];           /* "mp3", "flac", "pcm_s16le" ... */
    int      nominal_bitrate_bps; /* stream or container bitrate, 0 if unknown */
    char     encoder[64];         /* "LAME 3.100", "Xing", "" if none */
    bool     vbr;                 /* variable bitrate detected (Xing/LAME tag) */
} PPDecodeInfo;

int  pp_decode_open(PPDecode **d, const char *path);
void pp_decode_close(PPDecode **d);
const PPDecodeInfo *pp_decode_info(const PPDecode *d);

/* Read up to nb_samples mono float32 frames at the native rate into out.
 * Returns the number of frames read (0 at end of stream), or a negative
 * errno. Mixdown to mono is average of channels, clamped to [-1, 1]. */
int64_t pp_decode_read(PPDecode *d, float *out, int64_t nb_samples);

/* Convenience: decode a whole file to a malloc'd mono buffer. *mono is
 * caller-freed; *nb and *rate filled. Returns 0 or a negative errno. */
int pp_decode_all(const char *path, float **mono, int64_t *nb, int *rate);

#ifdef __cplusplus
}
#endif

#endif /* PREPPER_[A-Z]+_H */
