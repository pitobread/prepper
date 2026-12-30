/* Module 3 — Clipping & Rip-Health Analyzer. */

#include "prepper/clip.h"
#include "prepper/decode.h"
#include "internal.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define CEIL_FLOOR 0.98    /* limiter ceiling band starts here (-0.17 dBFS) */
#define HARD_FLOOR 0.999   /* hard clip: essentially at full scale */
#define MIN_RUN 3          /* consecutive flat samples make a run */
#define FLAT_EPS 1e-3      /* consecutive samples within this are a flat top */

int pp_clip_mono(const float *mono, int64_t nb, int rate, PPClipResult *out)
{
    (void)rate;
    if (!mono || !out || nb <= 0) return PP_ERROR(EINVAL);
    memset(out, 0, sizeof(*out));

    /* Loud window: skip the first/last 5% and the quietest 10% by 1 s RMS,
     * so a quiet intro or outro does not dilute the measurement. */
    int64_t skip = nb / 20;
    int64_t lo = skip, hi = nb - skip;
    if (hi - lo < 4096) { lo = 0; hi = nb; }
    int64_t win = rate; if (win < 1) win = 1;
    /* Find the quietest 10% window and exclude it from the clip scan. */
    int64_t nwin = (hi - lo) / win;
    int64_t quiet_start = lo, quiet_end = lo;
    if (nwin >= 10) {
        double *wr = malloc(sizeof(double) * (size_t)nwin);
        if (wr) {
            for (int64_t w = 0; w < nwin; w++)
                wr[w] = pp_rms(mono + lo + w * win, win);
            /* threshold = 10th percentile */
            double *srt = malloc(sizeof(double) * (size_t)nwin);
            memcpy(srt, wr, sizeof(double) * (size_t)nwin);
            for (int64_t i = 1; i < nwin; i++) { double v = srt[i]; int64_t j = i - 1;
                while (j >= 0 && srt[j] > v) { srt[j + 1] = srt[j]; j--; } srt[j + 1] = v; }
            free(srt);
            /* quietest contiguous block start */
            int64_t best = lo; double bestv = 1e30;
            for (int64_t w = 0; w + 10 <= nwin; w++) {
                double acc = 0; for (int64_t k = 0; k < 10; k++) acc += wr[w + k];
                if (acc < bestv) { bestv = acc; best = lo + w * win; }
            }
            quiet_start = best; quiet_end = best + 10 * win;
            free(wr);
        }
    }

    out->sample_peak_dbfs = pp_dbfs(pp_peak(mono + lo, hi - lo));
    out->true_peak_dbtp = pp_dbfs(pp_true_peak_4x(mono + lo, hi - lo));
    double rms = pp_rms(mono + lo, hi - lo);
    out->window_rms_dbfs = pp_dbfs(rms);
    out->crest_db = (rms > 0 && out->sample_peak_dbfs > -200)
                  ? out->sample_peak_dbfs - out->window_rms_dbfs : 0.0;

    /* DC offset over the loud window. */
    double dc = 0.0;
    for (int64_t i = lo; i < hi; i++) dc += mono[i];
    out->dc_offset = dc / (double)(hi - lo);

    /* Plateau scan: flat tops at the ceiling band, split into hard clips
     * (>=0.999) and limiter ceilings (0.98..0.999). Collect edge jumps and
     * polarity for hard runs; mark frames that carry hard clips for the HF
     * crunch comparison. */
    int64_t run = 0, run_start = lo;
    double run_abs = 0.0;
    int64_t pos_samples = 0, neg_samples = 0;
    size_t jcap = 8192; double *jumps = malloc(jcap * sizeof(double));
    size_t njump = 0;
    int64_t active = hi - lo;
    /* Per-512-sample difference-energy frames as an HF proxy. */
    int64_t nfr = (active + 511) / 512;
    double *hf = nfr ? calloc((size_t)nfr, sizeof(double)) : NULL;
    char *hf_peak = nfr ? calloc((size_t)nfr, 1) : NULL;

    double prev = mono[lo];
    for (int64_t i = lo + 1; i < hi; i++) {
        bool in_quiet = (i >= quiet_start && i < quiet_end);
        double a = mono[i];
        double diff = fabs(a - prev);
        int64_t fr = (i - lo) / 512;
        if (hf) hf[fr] += diff * diff;

        bool flat = diff < FLAT_EPS;
        if (fabs(a) >= CEIL_FLOOR && flat && !in_quiet) {
            if (run == 0) run_start = i - 1;
            run++; run_abs += fabs(a);
        } else {
            if (run >= MIN_RUN) {
                double mean_abs = run_abs / run;
                if (mean_abs >= HARD_FLOOR) {
                    out->clip_runs++;
                    if (run > out->longest_run) out->longest_run = run;
                    if (run >= 6) out->runs_ge6++;
                    out->clipped_samples += run;
                    for (int64_t k = run_start; k < run_start + run; k++)
                        if (mono[k] > 0) pos_samples++; else neg_samples++;
                    if (hf_peak) for (int64_t k = run_start; k < run_start + run; k++)
                        hf_peak[(k - lo) / 512] = 1;
                    /* edge jumps into and out of the plateau */
                    double ji = fabs(mono[run_start] - mono[run_start - 1]);
                    double jo = fabs(a - prev);
                    if (jumps && njump + 2 <= jcap) { jumps[njump++] = ji; jumps[njump++] = jo; }
                } else {
                    out->ceiling_samples += run;   /* limiter ceiling, informational */
                }
            }
            run = 0; run_abs = 0.0;
        }
        /* Click / pop: broadband one-sample discontinuity outside runs. */
        if (!in_quiet && diff > 0.5 && run == 0) {
            if (fabs(a) < 0.9 && fabs(prev) < 0.9) out->clicks++;
            else out->pops++;
        }
        prev = a;
    }
    if (run >= MIN_RUN) {
        double mean_abs = run_abs / run;
        if (mean_abs >= HARD_FLOOR) {
            out->clip_runs++;
            if (run > out->longest_run) out->longest_run = run;
            if (run >= 6) out->runs_ge6++;
            out->clipped_samples += run;
        } else out->ceiling_samples += run;
    }

    out->hard_ratio = active > 0 ? (double)out->clipped_samples / active : 0.0;
    if (rate > 0) {
        double minutes = (double)active / (double)rate / 60.0;
        out->runs_ge6_per_min = minutes > 0 ? (double)out->runs_ge6 / minutes : 0.0;
    }
    out->limited = out->ceiling_samples > 0 && out->clip_runs == 0;
    int64_t tot = pos_samples + neg_samples;
    out->asymmetry = tot > 0 ? fabs(pos_samples - neg_samples) / (double)tot : 0.0;

    /* p95 of edge jumps. */
    if (jumps && njump > 0) {
        for (size_t i = 1; i < njump; i++) { double v = jumps[i]; size_t j = i;
            while (j > 0 && jumps[j - 1] > v) { jumps[j] = jumps[j - 1]; j--; } jumps[j] = v; }
        out->edge_jump_p95 = jumps[(size_t)(njump * 0.95)];
    }
    free(jumps);

    /* HF crunch: mean diff-energy on hard-clip frames vs the rest. */
    if (hf && hf_peak) {
        double sp = 0, so = 0; int np = 0, no = 0;
        for (int64_t f = 0; f < nfr; f++) {
            if (hf_peak[f]) { sp += hf[f]; np++; } else { so += hf[f]; no++; }
        }
        double mp = np ? sp / np : 0, mo = no ? so / no : 0;
        out->hf_clip_delta_db = (mp > 0 && mo > 0) ? 20.0 * log10(mp / mo) : 0.0;
    }
    free(hf); free(hf_peak);
    return 0;
}

int pp_clip_file(const char *path, PPClipResult *out)
{
    float *mono = NULL; int64_t nb = 0; int rate = 0;
    int r = pp_decode_all(path, &mono, &nb, &rate);
    if (r < 0) return r;
    r = pp_clip_mono(mono, nb, rate, out);
    free(mono);
    return r;
}