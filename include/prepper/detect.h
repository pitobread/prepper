/* Module 2 — Transcode & Upscale Detector.
 *
 * STFT magnitude spectrogram; detects hard low-pass shelves (16/19 kHz
 * cutoffs typical of lossy transcodes and 128k upscales), MDCT pre-echo
 * around onsets, and SNR/noise-floor anomalies. Returns a confidence score
 * plus evidence, never a hard claim: a lossless ambient track can naturally
 * lack high-frequency energy, so the shelf must be sharp, stationary and
 * near a known lossy cutoff to count.
 */

#ifndef PREPPER_DETECT_H
#define PREPPER_DETECT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "prepper/prepper.h"

typedef struct PPDetectResult {
    double lowpass_hz;        /* detected cutoff, 0 = no shelf found */
    double lowpass_conf;      /* 0..1 confidence in the shelf */
    double transition_db_oct; /* steepness of the shelf, dB per octave */
    double preecho_ratio;     /* mean pre-onset high-band energy / post-onset */
    double preecho_conf;      /* 0..1 */
    double snr_db;            /* signal band energy above noise floor */
    double noise_floor_dbfs;  /* 10th-percentile per-bin magnitude, dBFS */
    bool   upscale_suspect;   /* combined verdict: shelf + pre-echo + SNR */
    double confidence;        /* 0..1 overall */
    char   note[96];          /* human-readable evidence summary */
} PPDetectResult;

/* Analyse a file end to end (decodes internally). */
int pp_detect_file(const char *path, PPDetectResult *out);
/* Analyse mono audio already in memory at `rate`. */
int pp_detect_mono(const float *mono, int64_t nb, int rate, PPDetectResult *out);

#ifdef __cplusplus
}
#endif

#endif /* PREPPER_[A-Z]+_H */
