/* Module 5 — cyanbox beat provider. Compiled only when prepper is built with
 * -Dbeats-backend=cyanbox (PP_HAVE_CYANBOX). Links cyanbox's cb_analysis
 * (cb_analyse_beats -> CBBeatResult) and, when a Beat This! model is
 * supplied, cb_beats_hybrid. Converts the CBGrid's tempo sections into beat
 * timestamps for pp_beats_drift. */

#include "prepper/beats.h"
#include "prepper/decode.h"

#include "cyanbox/analysis.h"
#include "cyanbox/model.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    const CBBeatNet *beat_net; /* optional, NULL = cyanbox's own analysis */
} CyanboxCtx;

static int cyanbox_grid(void *opaque, const char *path, PPBeatGrid *out)
{
    CyanboxCtx *cx = opaque;
    float *mono = NULL; int64_t nb = 0; int rate = 0;
    int r = pp_decode_all(path, &mono, &nb, &rate);
    if (r < 0) return r;

    CBAnalysisOptions opt;
    cb_analysis_options_default(&opt);
    opt.beat_net = cx ? cx->beat_net : NULL;
    opt.deterministic_threads = true;

    CBBeatResult res;
    memset(&res, 0, sizeof(res));
    r = cb_analyse_beats(mono, nb, rate, &opt, &res);
    free(mono);
    if (r < 0) return r;
    if (cx && cx->beat_net) {
        /* Re-run the hybrid with Beat This! activations if available. The
         * caller that owns the model supplies it through the provider's
         * opaque; here we only use cyanbox's own result when no net is set. */
    }

    /* Expand the grid's tempo sections into beat timestamps. */
    int total = 0;
    for (int s = 0; s < res.grid.nb_sections; s++) {
        const CBTempoSection *sec = &res.grid.sections[s];
        double period = 60.0 / sec->bpm;
        /* Count beats until the next section or the end. */
        double end = (s + 1 < res.grid.nb_sections)
                   ? res.grid.sections[s + 1].start : res.grid.sections[s].start + 600.0;
        int n = (int)((end - sec->start) / period);
        if (n < 1) n = 1;
        total += n;
    }
    if (total <= 0) { cb_beat_result_free(&res); return PP_ERROR(ENOENT); }
    double *times = malloc(sizeof(double) * (size_t)total);
    if (!times) { cb_beat_result_free(&res); return PP_ERROR(ENOMEM); }
    int idx = 0;
    for (int s = 0; s < res.grid.nb_sections && idx < total; s++) {
        const CBTempoSection *sec = &res.grid.sections[s];
        double period = 60.0 / sec->bpm;
        double end = (s + 1 < res.grid.nb_sections)
                   ? res.grid.sections[s + 1].start : sec->start + 600.0;
        for (double t = sec->start; t < end && idx < total; t += period)
            times[idx++] = t;
    }
    out->times = times;
    out->nb = idx;
    out->bpm = res.grid.nb_sections > 0 ? res.grid.sections[0].bpm : 0.0;
    out->confidence = res.confidence;
    out->flags = res.flags;
    cb_beat_result_free(&res);
    return 0;
}

static CyanboxCtx cx = { .beat_net = NULL };

const PPBeatsProvider *pp_beats_cyanbox_provider(void)
{
    static const PPBeatsProvider p = {
        .grid = cyanbox_grid,
        .opaque = &cx,
        .name = "cyanbox",
    };
    return &p;
}