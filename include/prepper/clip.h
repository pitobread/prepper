/* Module 3 — Clipping & Rip-Health Analyzer.
 *
 * Sample-peak clip runs, 4x oversampled true peak, crest factor, DC offset,
 * and transient discontinuity (click/pop) counts. Guarded against quiet
 * intros and vinyl crackle: measurement runs on the loudest 80% of the
 * track, and a click must be a broadband one-sample discontinuity not
 * explained by a musical onset. Produces a structured quality report.
 */

#ifndef PREPPER_CLIP_H
#define PREPPER_CLIP_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "prepper/prepper.h"

typedef struct PPClipResult {
    int64_t clip_runs;          /* hard-clip runs (>=3 flat samples at >=0.999) */
    int64_t clipped_samples;    /* total hard-clipped samples */
    int64_t longest_run;        /* longest single hard-clip run */
    int64_t runs_ge6;           /* hard-clip runs of >=6 consecutive samples */
    double  runs_ge6_per_min;   /* sustained flat-top frequency (events/min) */
    int64_t ceiling_samples;    /* samples on 0.98..0.999 limiter plateaus */
    double  hard_ratio;         /* hard-clipped samples / active samples */
    double  edge_jump_p95;      /* 95th pct of |jump| into/out of hard plateaus */
    double  hf_clip_delta_db;   /* HF crunch on peak frames vs surrounding frames */
    double  asymmetry;          /* positive-vs-negative hard-clip imbalance 0..1 */
    bool    limited;            /* ceiling plateaus but no hard clip (hot/limited) */
    double  sample_peak_dbfs;   /* max |sample| in dBFS */
    double  true_peak_dbtp;     /* 4x oversampled peak in dBTP */
    double  crest_db;           /* peak / RMS in dB */
    double  dc_offset;          /* mean sample value over the loud window */
    int     clicks;             /* broadband one-sample discontinuities */
    int     pops;               /* low-frequency thumps (DC step) */
    double  window_rms_dbfs;    /* RMS of the measured loud window, for context */
} PPClipResult;

int pp_clip_file(const char *path, PPClipResult *out);
int pp_clip_mono(const float *mono, int64_t nb, int rate, PPClipResult *out);

#ifdef __cplusplus
}
#endif

#endif /* PREPPER_[A-Z]+_H */
