/* Module 5 tests: drift math on a synthetic ramping grid, plus a stub-provider
 * smoke test on real synthetic audio. */
#include "test.h"
#include "synth.h"
#include "prepper/beats.h"
#include <string.h>
#include <stdlib.h>

int main(void)
{
    /* Drift math: a grid whose IBI ramps 120 -> 132 BPM over 20 s. Build the
     * timestamps directly so the test exercises pp_beats_drift, not the
     * provider's grid fit. */
    int rate = 44100;
    double dur = 20.0;
    double bpm0 = 120.0, bpm1 = 132.0;
    /* Integrate 1/bpm to get beat times. */
    int cap = 4096;
    double *times = malloc(sizeof(double) * cap);
    int nb = 0;
    double t = 0.0;
    while (t < dur && nb < cap) {
        times[nb++] = t;
        double frac = t / dur;
        double bpm = bpm0 + (bpm1 - bpm0) * frac;
        t += 60.0 / bpm;
    }
    PPBeatGrid g = { .times = times, .nb = nb, .bpm = 126.0, .confidence = 1.0, .flags = 0 };
    PPDriftResult d;
    CHECK(pp_beats_drift(&g, &d) == 0, "drift");
    CHECK(fabs(d.drift_bpm_total - 12.0) < 3.0,
          "drift ~ +12 BPM (got %+.2f)", d.drift_bpm_total);
    CHECK(!strcmp(d.verdict, "drift") || fabs(d.phase_error_beats) > 0.5,
          "verdict drift (got %s, phase %.2f)", d.verdict, d.phase_error_beats);
    pp_beat_grid_free(&g);

    /* A steady grid reads stable. */
    double *st = malloc(sizeof(double) * 256);
    int sn = 0; t = 0.0;
    while (t < dur && sn < 256) { st[sn++] = t; t += 60.0 / 124.0; }
    PPBeatGrid g2 = { .times = st, .nb = sn, .bpm = 124.0, .confidence = 1.0, .flags = 0 };
    PPDriftResult d2;
    CHECK(pp_beats_drift(&g2, &d2) == 0, "drift steady");
    CHECK(fabs(d2.drift_bpm_total) < 1.0, "steady little drift (%+.2f)", d2.drift_bpm_total);
    CHECK(!strcmp(d2.verdict, "stable"), "steady verdict (%s)", d2.verdict);
    pp_beat_grid_free(&g2);

    /* Stub provider smoke test on real synthetic audio. */
    char *dir = synth_tmpdir();
    char path[512]; snprintf(path, sizeof(path), "%s/drift.wav", dir);
    float *s = NULL; int64_t n = 0;
    synth_drift(&s, &n, rate, 20.0, 120.0, 132.0);
    synth_write_wav(path, s, n, rate);
    free(s);
    const PPBeatsProvider *p = pp_beats_stub_provider();
    PPBeatGrid g3;
    CHECK(pp_beats_grid(p, path, &g3) == 0, "stub grid");
    CHECK(g3.nb >= 8, "stub beats %d", g3.nb);
    CHECK(g3.bpm > 100.0 && g3.bpm < 150.0, "stub bpm (%.1f)", g3.bpm);
    pp_beat_grid_free(&g3);
    TEST_END();
}