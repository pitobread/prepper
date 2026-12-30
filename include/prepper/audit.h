/* Orchestrator: run the modules over a file or a whole library root,
 * consult the cache, and emit a structured report. This is the seam cyanbox
 * calls (its jobs pool / library scan) and the CLI's batch mode.
 */

#ifndef PREPPER_AUDIT_H
#define PREPPER_AUDIT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "prepper/prepper.h"
#include "prepper/decode.h"
#include "prepper/detect.h"
#include "prepper/clip.h"
#include "prepper/loudness.h"
#include "prepper/beats.h"

typedef struct PPCache PPCache;

typedef struct PPAuditOptions {
    bool decode, detect, clip, loudness, beats; /* which modules to run */
    double target_lufs;     /* 0 = -14 default */
    double headroom_db;     /* 0 = -1.0 default */
    bool   use_cache;       /* skip modules whose key is unchanged */
    const PPBeatsProvider *beats_provider; /* NULL = default */
} PPAuditOptions;

void pp_audit_options_default(PPAuditOptions *o);

typedef struct PPAuditReport {
    PPFileKey       key;
    PPDecodeInfo    decode;
    PPDetectResult  detect;
    PPClipResult    clip;
    PPLoudnessResult loudness;
    PPDriftResult   drift;
    bool            have_decode, have_detect, have_clip, have_loudness, have_drift;
    /* Decode-integrity gate: corrupt / header-only / silent files fail QC. */
    bool            have_integrity;
    bool            decodable;      /* decode succeeded and produced samples */
    bool            silent;         /* RMS below the silence floor */
    int64_t         decoded_samples;
    double          rms_db, peak_db, duration_s;
    char            flags[256]; /* semicolon-separated flag kinds */
} PPAuditReport;

/* Audit one file into report. Runs the enabled modules, fills the cache. */
int pp_audit_file(const char *path, const PPAuditOptions *o, PPCache *cache,
                  PPAuditReport *report);

/* Batch scan a root recursively for audio files, auditing each into cache.
 * on_file is called per file (may be NULL). Returns files audited, or a
 * negative errno. */
int pp_audit_scan(const char *root, PPCache *cache, const PPAuditOptions *o,
                  void (*on_file)(const char *path, const PPAuditReport *r, void *opaque),
                  void *opaque);

#ifdef __cplusplus
}
#endif

#endif /* PREPPER_[A-Z]+_H */
