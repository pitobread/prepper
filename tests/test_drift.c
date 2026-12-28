/* Drift-module tests: localised excursion metrics (breakdown dip, windowed
 * phase error) on a synthetic grid with a mid-track slowdown, plus a steady
 * grid that must read clean. */
#include "test.h"
#include "prepper/beats.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Build a beat grid by integrating a tempo envelope over [0,dur). */
static PPBeatGrid make_grid(double dur, double base,
                            double (*env)(double))
{
    int cap = 8192;
    double *times = malloc(sizeof(double) * cap);
    int nb = 0;
    double t = 0.0;
    while (t < dur && nb < cap) {
        times[nb++] = t;
        double bpm = base * env(t / dur);
        if (bpm < 1.0) bpm = 1.0;
        t += 60.0 / bpm;
    }
    PPBeatGrid g = { .times = times, .nb = nb, .bpm = base,
                     .confidence = 1.0, .flags = 0 };
    return g;
}

/* Breakdown envelope: steady, then a ~12% slowdown over the middle third. */
static double breakdown_env(double f)
{
    if (f > 0.33 && f < 0.66) return 1.0 / 1.12;
    return 1.0;
}

static double flat_env(double f) { (void)f; return 1.0; }

int main(void)
{
    /* Localised slowdown must trip the breakdown flag and excursion metrics. */
    PPBeatGrid g = make_grid(24.0, 124.0, breakdown_env);
    PPDriftResult d;
    CHECK(pp_beats_drift(&g, &d) == 0, "drift");
    CHECK(d.breakdown_dip, "breakdown flagged");
    CHECK(d.dip_depth_pct >= 5.0, "dip depth %.1f >= 5", d.dip_depth_pct);
    CHECK(d.max_abs_dev_pct >= 5.0, "max dev %.1f >= 5", d.max_abs_dev_pct);
    CHECK(d.window_phase_err > 0.0, "window phase err %.2f", d.window_phase_err);
    /* The slowdown recovers, so net deck-sync drift stays small. */
    CHECK(fabs(d.phase_error_beats) < 1.0,
          "net phase small (%.2f)", d.phase_error_beats);
    pp_beat_grid_free(&g);

    /* A steady grid reads clean: no dip, tiny deviation. */
    PPBeatGrid g2 = make_grid(24.0, 124.0, flat_env);
    PPDriftResult d2;
    CHECK(pp_beats_drift(&g2, &d2) == 0, "drift steady");
    CHECK(!d2.breakdown_dip, "steady no dip");
    CHECK(d2.max_abs_dev_pct < 5.0, "steady dev %.1f", d2.max_abs_dev_pct);
    CHECK(!strcmp(d2.verdict, "stable"), "steady verdict (%s)", d2.verdict);
    pp_beat_grid_free(&g2);
    TEST_END();
}