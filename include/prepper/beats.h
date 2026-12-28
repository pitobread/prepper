/* Module 5 — Beat-Grid Wow & Flutter Auditor.
 *
 * Beat timestamps / IBIs come from a pluggable provider. The default
 * provider links cyanbox's own analysis (cb_analyse_beats -> CBBeatResult,
 * and cb_beats_hybrid when a Beat This! model is supplied); a stub
 * provider (onset flux + tempo autocorrelation) keeps prepper standalone.
 * From the grid: detrended tempo drift (Theil-Sen), separation of
 * intentional tempo shifts from periodic wow/flutter modulation, and a
 * verdict on whether the beat grid will drift on CDJ/deck playback.
 */

#ifndef PREPPER_BEATS_H
#define PREPPER_BEATS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "prepper/prepper.h"

typedef struct PPBeatGrid {
    double *times;         /* beat timestamps in seconds, malloc'd, nb entries */
    int     nb;            /* number of beats */
    double  bpm;           /* median tempo */
    double  confidence;    /* 0..1 from the provider */
    unsigned flags;        /* provider-specific (CB_GRID_FLAG_* when cyanbox) */
} PPBeatGrid;

void pp_beat_grid_free(PPBeatGrid *g);

/* A beat-grid source. grid() fills out->times/nb/bpm/confidence/flags. */
typedef struct PPBeatsProvider {
    int  (*grid)(void *opaque, const char *path, PPBeatGrid *out);
    void *opaque;
    const char *name;      /* "cyanbox" or "stub" */
} PPBeatsProvider;

/* The built-in provider: cyanbox when prepper is built with it, else stub. */
const PPBeatsProvider *pp_beats_default_provider(void);
/* The standalone stub provider (always available). */
const PPBeatsProvider *pp_beats_stub_provider(void);

typedef struct PPDriftResult {
    double bpm;                /* median tempo of the grid */
    double bpm_detrended;      /* tempo after removing the linear trend */
    double drift_bpm_total;    /* net tempo change across the track, BPM */
    double wow_cents;          /* periodic modulation depth, 0.4-1.2 Hz band */
    double flutter_cents;      /* periodic modulation depth, 4-8 Hz band */
    double periodic_r2;        /* how much the residual is explained by the sinusoids */
    int    intentional_shifts; /* step changes in tempo > 3% sustained >= 2 beats */
    double phase_error_beats;  /* cumulative grid drift over the track, in beats */
    /* Localised excursion metrics (breakdowns / tape-stops). */
    double max_abs_dev_pct;    /* largest local tempo deviation from base, % */
    double window_phase_err;   /* max rolling 16-beat phase error, beats */
    double dip_depth_pct;      /* deepest sustained local dip, % (positive) */
    bool   breakdown_dip;      /* sustained >5% local slowdown (breakdown/tape-stop) */
    char   verdict[32];        /* "stable", "drift", "wow", "flutter", "shifts" */
} PPDriftResult;

int pp_beats_grid(const PPBeatsProvider *p, const char *path, PPBeatGrid *out);
int pp_beats_drift(const PPBeatGrid *g, PPDriftResult *out);

#ifdef __cplusplus
}
#endif

#endif /* PREPPER_[A-Z]+_H */
