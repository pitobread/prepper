/* Module 5 — Beat-Grid Wow & Flutter Auditor: drift math + provider dispatch. */

#include "prepper/beats.h"
#include "internal.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

void pp_beat_grid_free(PPBeatGrid *g)
{
    if (!g) return;
    free(g->times); g->times = NULL; g->nb = 0;
}

const PPBeatsProvider *pp_beats_stub_provider(void);
#ifdef PP_HAVE_CYANBOX
const PPBeatsProvider *pp_beats_cyanbox_provider(void);
#endif

const PPBeatsProvider *pp_beats_default_provider(void)
{
#ifdef PP_HAVE_CYANBOX
    return pp_beats_cyanbox_provider();
#else
    return pp_beats_stub_provider();
#endif
}

int pp_beats_grid(const PPBeatsProvider *p, const char *path, PPBeatGrid *out)
{
    if (!p || !p->grid || !path || !out) return PP_ERROR(EINVAL);
    memset(out, 0, sizeof(*out));
    return p->grid(p->opaque, path, out);
}

/* From beat timestamps, compute the drift report. */
int pp_beats_drift(const PPBeatGrid *g, PPDriftResult *out)
{
    if (!g || !out || g->nb < 4 || !g->times) return PP_ERROR(EINVAL);
    memset(out, 0, sizeof(*out));

    /* IBIs and instantaneous tempo (BPM) per interval. */
    int n = g->nb - 1;
    double *t = malloc(sizeof(double) * (size_t)n);   /* interval midpoints */
    double *bpm = malloc(sizeof(double) * (size_t)n);
    if (!t || !bpm) { free(t); free(bpm); return PP_ERROR(ENOMEM); }
    double bpm_sum = 0.0;
    for (int i = 0; i < n; i++) {
        double ibi = g->times[i + 1] - g->times[i];
        t[i] = 0.5 * (g->times[i] + g->times[i + 1]);
        bpm[i] = ibi > 0 ? 60.0 / ibi : 0.0;
        bpm_sum += bpm[i];
    }
    out->bpm = g->bpm > 0 ? g->bpm : bpm_sum / n;

    /* Theil-Sen detrend: remove the linear tempo trend. */
    double slope, intercept;
    pp_theil_sen(t, bpm, n, &slope, &intercept);
    double *resid = malloc(sizeof(double) * (size_t)n);
    if (!resid) { free(t); free(bpm); return PP_ERROR(ENOMEM); }
    for (int i = 0; i < n; i++) resid[i] = bpm[i] - (slope * t[i] + intercept);
    out->bpm_detrended = intercept;
    out->drift_bpm_total = slope * (t[n - 1] - t[0]);

    /* Periodic wow (0.4-1.2 Hz) and flutter (4-8 Hz): fit sinusoids to the
     * residual, take the better-explained band's amplitude in cents. */
    double amp_wow = 0, r2_wow = 0, amp_fl = 0, r2_fl = 0;
    /* Scan a few frequencies in each band, keep the best R^2. */
    for (double f = 0.4; f <= 1.2; f += 0.05) {
        double a, r2; pp_sinusoid_fit(t, resid, n, f, &a, &r2);
        if (r2 > r2_wow) { r2_wow = r2; amp_wow = a; }
    }
    for (double f = 4.0; f <= 8.0; f += 0.25) {
        double a, r2; pp_sinusoid_fit(t, resid, n, f, &a, &r2);
        if (r2 > r2_fl) { r2_fl = r2; amp_fl = a; }
    }
    /* Amplitude in cents of the local tempo. */
    double base = out->bpm_detrended > 0 ? out->bpm_detrended : out->bpm;
    out->wow_cents = base > 0 ? 1200.0 * log2(1.0 + amp_wow / base) : 0.0;
    out->flutter_cents = base > 0 ? 1200.0 * log2(1.0 + amp_fl / base) : 0.0;
    out->periodic_r2 = PP_MAX(r2_wow, r2_fl);

    /* Intentional shifts: step changes in the detrended tempo > 3% sustained
     * over >= 2 consecutive intervals. */
    int shifts = 0;
    double thresh = 0.03 * base;
    int run = 0; double run_sign = 0;
    for (int i = 1; i < n; i++) {
        double d = resid[i] - resid[i - 1];
        if (fabs(d) > thresh) {
            double sign = d > 0 ? 1 : -1;
            if (sign == run_sign) run++; else { run_sign = sign; run = 1; }
            if (run == 2) shifts++;
        } else run = 0;
    }
    out->intentional_shifts = shifts;

    /* Cumulative phase error: integrate the tempo deviation over the track,
     * in beats, relative to the starting tempo so a ramping grid accumulates
     * drift instead of cancelling around the median. */
    double phase = 0.0;
    double ref = n > 0 && bpm[0] > 1e-6 ? bpm[0] : out->bpm;
    for (int i = 0; i < n; i++) {
        /* interval length straight from the grid: t[] holds only n midpoints,
         * so indexing t[i+1] on the last interval read one past the array. */
        double dt = g->times[i + 1] - g->times[i];
        phase += (bpm[i] - ref) / ref * dt;
    }
    out->phase_error_beats = phase;

    /* Localised excursion: per-interval deviation from the detrended base,
     * rolling 16-beat window phase error, and sustained-dip detection so a
     * breakdown / tape-stop is flagged separately from global grid drift. */
    double max_dev = 0.0;
    double win = 0.0; int win_n = 0; double win_max = 0.0;
    int dip_run = 0; double dip_depth = 0.0;
    for (int i = 0; i < n; i++) {
        double dev = base > 0 ? (bpm[i] - base) / base * 100.0 : 0.0;
        if (fabs(dev) > max_dev) max_dev = fabs(dev);
        win += (bpm[i] - base) / base; win_n++;
        if (win_n >= 16) { if (fabs(win) > win_max) win_max = fabs(win); win = 0; win_n = 0; }
        if (dev <= -5.0) { dip_run++; if (-dev > dip_depth) dip_depth = -dev; }
        else { if (dip_run >= 4 && dip_depth > out->dip_depth_pct) out->dip_depth_pct = dip_depth;
               dip_run = 0; dip_depth = 0.0; }
    }
    if (dip_run >= 4 && dip_depth > out->dip_depth_pct) out->dip_depth_pct = dip_depth;
    out->max_abs_dev_pct = max_dev;
    out->window_phase_err = win_max;
    out->breakdown_dip = out->dip_depth_pct >= 5.0;

    /* Verdict. */
    if (fabs(out->phase_error_beats) > 0.5) strcpy(out->verdict, "drift");
    else if (out->wow_cents > 15.0) strcpy(out->verdict, "wow");
    else if (out->flutter_cents > 10.0) strcpy(out->verdict, "flutter");
    else if (shifts > 0) strcpy(out->verdict, "shifts");
    else strcpy(out->verdict, "stable");

    free(t); free(bpm); free(resid);
    return 0;
}