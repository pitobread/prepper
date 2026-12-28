/* Module 4 — LUFS / True-Peak Normalizer.
 *
 * EBU R128 / ITU-R BS.1770 integrated loudness, LRA and true peak via
 * libebur128. Supports non-destructive gain metadata (integrated LUFS,
 * target, computed gain in dB stored for cyanbox integration) and an
 * optional offline render with a configurable headroom/ceiling so the
 * result never pumps.
 */

#ifndef PREPPER_LOUDNESS_H
#define PREPPER_LOUDNESS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "prepper/prepper.h"

typedef struct PPLoudnessResult {
    double integrated_lufs;    /* EBU R128 integrated, gated */
    double lra_lu;             /* loudness range, LU */
    double true_peak_dbtp;     /* 4x oversampled true peak, dBTP */
    double target_lufs;        /* the target this was measured against */
    double headroom_db;        /* ceiling applied on render */
    double gain_db;            /* target - integrated (non-destructive) */
    double short_term_max_lufs;/* max 3 s short-term, for context */
} PPLoudnessResult;

typedef struct PPLoudnessOptions {
    double      target_lufs;   /* 0 = default -14 LUFS */
    double      headroom_db;   /* 0 = default -1.0 dBTP ceiling on render */
    bool        render;        /* write the gain-applied audio to render_path */
    const char *render_path;   /* output file when render is true (.wav) */
} PPLoudnessOptions;

void pp_loudness_options_default(PPLoudnessOptions *o);

int pp_loudness_file(const char *path, const PPLoudnessOptions *o, PPLoudnessResult *out);
int pp_loudness_mono(const float *mono, int64_t nb, int rate,
                     const PPLoudnessOptions *o, PPLoudnessResult *out);

#ifdef __cplusplus
}
#endif

#endif /* PREPPER_[A-Z]+_H */
