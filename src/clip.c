/* Module 3 — Clipping & Rip-Health Analyzer. */

#include "prepper/clip.h"
#include "prepper/decode.h"
#include "internal.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define CLIP_FLOOR 0.98    /* |sample| >= this counts as clipped (-0.17 dBFS) */
#define MIN_RUN 3          /* consecutive flat samples at the floor make a run */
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

    /* Clip runs, clicks and pops. */
    int64_t run = 0;
    double prev = mono[lo];
    for (int64_t i = lo + 1; i < hi; i++) {
        bool in_quiet = (i >= quiet_start && i < quiet_end);
        double a = mono[i];
        /* A clip is a flat top: at the floor and not moving (a steep sine
         * peak passes the floor for only a sample or two). */
        bool flat = fabs(a - prev) < FLAT_EPS;
        if (fabs(a) >= CLIP_FLOOR && flat && !in_quiet) {
            run++;
        } else {
            if (run >= MIN_RUN) { out->clip_runs++; if (run > out->longest_run) out->longest_run = run; }
            out->clipped_samples += run;
            run = 0;
        }
        /* Click: broadband one-sample discontinuity. First difference large
         * and the sample is not part of a clip run and not a slow ramp. */
        double diff = fabs(a - prev);
        if (!in_quiet && diff > 0.5 && run == 0) {
            /* Distinguish click (broadband, instantaneous) from pop (DC step,
             * low frequency): a pop moves the mean, a click does not. */
            if (fabs(a) < 0.9 && fabs(prev) < 0.9) out->clicks++;
            else out->pops++;
        }
        prev = a;
    }
    if (run >= MIN_RUN) { out->clip_runs++; if (run > out->longest_run) out->longest_run = run; }
    out->clipped_samples += run;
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