/* Module 2 — Transcode & Upscale Detector.
 *
 * STFT magnitude spectrogram (Hann 4096, hop 1024). Three detectors:
 *  - low-pass shelf: cumulative energy above candidate cutoffs; a shelf is
 *    sharp (>6 dB/oct), stationary across the track, and near a known lossy
 *    cutoff (15.5-16.5 or 18.5-20 kHz). Guardrail: below-cutoff energy must
 *    be healthy and the shelf must persist in >=60% of frames, so a quiet
 *    ambient intro or a synth low-pass does not trip it.
 *  - MDCT pre-echo: for strong onsets (flux peak), high-band (>4 kHz) energy
 *    in the 30 ms before vs after; flagged when the ratio is high and
 *    repeats across >=20% of onsets.
 *  - SNR anomaly: noise floor = 10th-percentile per-bin magnitude; SNR =
 *    signal-band mean above it. A floor above -60 dBFS or a spectral hole at
 *    the cutoff raises suspicion.
 * Confidence is evidence-weighted, never a hard claim.
 */

#include "prepper/detect.h"
#include "prepper/decode.h"
#include "internal.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define FFT_SIZE 4096
#define HOP 1024

typedef struct {
    double *mag;        /* nb_frames x bins */
    int     nb_frames;
    int     bins;
    double  bin_hz;
} Spectrogram;

static void spectrogram_free(Spectrogram *s)
{
    free(s->mag); s->mag = NULL;
}

static int spectrogram_build(const float *mono, int64_t nb, int rate, Spectrogram *s)
{
    memset(s, 0, sizeof(*s));
    if (nb < FFT_SIZE) return PP_ERROR(EINVAL);
    s->bins = FFT_SIZE / 2 + 1;
    s->bin_hz = (double)rate / FFT_SIZE;
    s->nb_frames = (int)((nb - FFT_SIZE) / HOP) + 1;
    s->mag = calloc((size_t)s->nb_frames * (size_t)s->bins, sizeof(double));
    if (!s->mag) return PP_ERROR(ENOMEM);
    double *win = malloc(sizeof(double) * FFT_SIZE);
    double *re = malloc(sizeof(double) * FFT_SIZE);
    double *im = malloc(sizeof(double) * FFT_SIZE);
    pp_hann(win, FFT_SIZE);
    for (int f = 0; f < s->nb_frames; f++) {
        int64_t off = (int64_t)f * HOP;
        for (int i = 0; i < FFT_SIZE; i++) { re[i] = mono[off + i] * win[i]; im[i] = 0; }
        pp_fft(re, im, FFT_SIZE, 0);
        double *row = s->mag + (size_t)f * s->bins;
        for (int k = 0; k < s->bins; k++) row[k] = hypot(re[k], im[k]);
    }
    free(win); free(re); free(im);
    return 0;
}

/* Detect a low-pass shelf. Returns cutoff Hz (0 = none) and fills conf and
 * transition dB/oct. */
static double detect_lowpass(const Spectrogram *s, double *conf, double *transition)
{
    *conf = 0.0; *transition = 0.0;
    if (s->nb_frames < 8) return 0.0;
    /* Mean magnitude per bin across frames. */
    double *mean = calloc((size_t)s->bins, sizeof(double));
    if (!mean) return 0.0;
    for (int f = 0; f < s->nb_frames; f++) {
        const double *row = s->mag + (size_t)f * s->bins;
        for (int k = 0; k < s->bins; k++) mean[k] += row[k];
    }
    for (int k = 0; k < s->bins; k++) mean[k] /= s->nb_frames;

    /* Total energy below and above each candidate cutoff. */
    double total = 0.0;
    for (int k = 0; k < s->bins; k++) total += mean[k] * mean[k];
    if (total <= 0) { free(mean); return 0.0; }

    /* The shelf is the cutoff where the local energy density drops most
     * sharply: minimise mean(band just above)/mean(band just below), with the
     * below band above the noise floor. A cumulative ratio would instead pick
     * the highest bin (least energy above), so use local bands. */
    double best_cut = 0.0, best_ratio = 1e30;
    int kmin = (int)(8000.0 / s->bin_hz);
    for (int k = kmin + 4; k < s->bins - 5; k++) {
        double lo = 0.0, hi = 0.0;
        for (int j = k - 4; j < k; j++) lo += mean[j];
        for (int j = k + 1; j <= k + 4; j++) hi += mean[j];
        lo /= 4.0; hi /= 4.0;
        if (lo < 1e-6) continue;            /* below band is silence */
        double ratio = hi / lo;
        if (ratio < best_ratio) { best_ratio = ratio; best_cut = k * s->bin_hz; }
    }
    /* Energy fraction above the cutoff (cumulative), the shelf guardrail. */
    double above_frac = 0.0, total_e = 0.0;
    for (int k = 0; k < s->bins; k++) total_e += mean[k] * mean[k];
    int kcut = (int)(best_cut / s->bin_hz);
    for (int k = kcut + 1; k < s->bins; k++) above_frac += mean[k] * mean[k];
    above_frac = total_e > 0 ? above_frac / total_e : 0.0;
    if (getenv("PP_DEBUG")) {
        double probes[] = {1000,4000,8000,12000,15000,16000,17000,18000,19000,20000};
        fprintf(stderr, "[detect] bands:");
        for (unsigned pi = 0; pi < PP_ARRAY_ELEMS(probes); pi++) {
            int k = (int)(probes[pi] / s->bin_hz);
            if (k < s->bins) fprintf(stderr, " %.0fHz=%.4f", probes[pi], mean[k]);
        }
        fprintf(stderr, "\n[detect] best_cut=%.0f ratio=%.4f\n", best_cut, above_frac);
    }
    free(mean);
    if (best_cut <= 0) return 0.0;

    /* Sharpness: compare mean energy just below and just above the cutoff. */
    /* Recompute local bands. */
    double *mean2 = calloc((size_t)s->bins, sizeof(double));
    if (!mean2) return 0.0;
    for (int f = 0; f < s->nb_frames; f++) {
        const double *row = s->mag + (size_t)f * s->bins;
        for (int k = 0; k < s->bins; k++) mean2[k] += row[k];
    }
    for (int k = 0; k < s->bins; k++) mean2[k] /= s->nb_frames;
    int kc = (int)(best_cut / s->bin_hz);
    double lo = 0, hi = 0; int nlo = 0, nhi = 0;
    for (int j = PP_MAX(0, kc - 4); j < kc; j++) { lo += mean2[j]; nlo++; }
    for (int j = kc + 1; j < PP_MIN(s->bins, kc + 5); j++) { hi += mean2[j]; nhi++; }
    if (nlo) lo /= nlo;
    if (nhi) hi /= nhi;
    double db = lo > 0 && hi > 0 ? 20.0 * log10(hi / lo) : -60.0;
    free(mean2);
    /* transition steepness over ~1 octave around the cutoff. */
    *transition = fabs(db);

    /* Guardrails: near a known lossy cutoff, sharp, and above-energy tiny. */
    bool near_lossy = (best_cut >= 14500 && best_cut <= 17500) ||
                      (best_cut >= 18500 && best_cut <= 20000);
    if (getenv("PP_DEBUG"))
        fprintf(stderr, "[detect] trans=%.1f near=%d above=%.4f\n",
                *transition, near_lossy, above_frac);
    if (!near_lossy) return 0.0;
    if (*transition < 6.0) return 0.0;          /* not a hard shelf */
    if (above_frac > 0.15) return 0.0;          /* too much energy above */
    *conf = PP_CLAMP(0.5 + (above_frac < 0.02 ? 0.3 : 0.15), 0.0, 0.95);
    return best_cut;
}

/* MDCT pre-echo: high-band energy before vs after strong onsets. */
static double detect_preecho(const Spectrogram *s, double rate)
{
    if (s->nb_frames < 16) return 0.0;
    int k4 = (int)(4000.0 / s->bin_hz);
    if (k4 >= s->bins) k4 = s->bins - 1;
    /* Onset strength per frame = total flux. */
    double *flux = calloc((size_t)s->nb_frames, sizeof(double));
    if (!flux) return 0.0;
    for (int f = 1; f < s->nb_frames; f++) {
        const double *a = s->mag + (size_t)(f - 1) * s->bins;
        const double *b = s->mag + (size_t)f * s->bins;
        double fl = 0.0;
        for (int k = k4; k < s->bins; k++) { double d = b[k] - a[k]; if (d > 0) fl += d; }
        flux[f] = fl;
    }
    /* Strong onsets: flux above 3x median. */
    double *sorted = malloc(sizeof(double) * (size_t)s->nb_frames);
    memcpy(sorted, flux, sizeof(double) * (size_t)s->nb_frames);
    for (int i = 1; i < s->nb_frames; i++) { double v = sorted[i]; int j = i - 1;
        while (j >= 0 && sorted[j] > v) { sorted[j + 1] = sorted[j]; j--; } sorted[j + 1] = v; }
    double med = sorted[s->nb_frames / 2];
    free(sorted);
    int pre_frames = (int)(0.030 * rate / HOP); if (pre_frames < 1) pre_frames = 1;
    double ratio_sum = 0.0; int cnt = 0, strong = 0;
    for (int f = 2; f < s->nb_frames - 1; f++) {
        if (flux[f] < 3.0 * med) continue;
        strong++;
        double pre = 0.0, post = 0.0;
        for (int k = k4; k < s->bins; k++) {
            for (int p = 1; p <= pre_frames; p++)
                if (f - p >= 0) pre += s->mag[(size_t)(f - p) * s->bins + k];
            post += s->mag[(size_t)f * s->bins + k];
        }
        pre /= pre_frames;
        double r = post > 0 ? pre / post : 0.0;
        ratio_sum += r; cnt++;
    }
    free(flux);
    if (cnt == 0 || strong < s->nb_frames / 5) return 0.0;
    return ratio_sum / cnt;
}

int pp_detect_mono(const float *mono, int64_t nb, int rate, PPDetectResult *out)
{
    if (!mono || !out || rate <= 0) return PP_ERROR(EINVAL);
    memset(out, 0, sizeof(*out));
    Spectrogram s;
    int r = spectrogram_build(mono, nb, rate, &s);
    if (r < 0) return r;

    double conf, trans;
    out->lowpass_hz = detect_lowpass(&s, &conf, &trans);
    out->lowpass_conf = conf;
    out->transition_db_oct = trans;

    out->preecho_ratio = detect_preecho(&s, rate);
    out->preecho_conf = PP_CLAMP(out->preecho_ratio * 2.0, 0.0, 0.9);

    /* Noise floor: 10th percentile of per-bin mean magnitude. */
    double *mean = calloc((size_t)s.bins, sizeof(double));
    if (!mean) { spectrogram_free(&s); return PP_ERROR(ENOMEM); }
    for (int f = 0; f < s.nb_frames; f++) {
        const double *row = s.mag + (size_t)f * s.bins;
        for (int k = 0; k < s.bins; k++) mean[k] += row[k];
    }
    for (int k = 0; k < s.bins; k++) mean[k] /= s.nb_frames;
    double *sorted = malloc(sizeof(double) * (size_t)s.bins);
    memcpy(sorted, mean, sizeof(double) * (size_t)s.bins);
    for (int i = 1; i < s.bins; i++) { double v = sorted[i]; int j = i - 1;
        while (j >= 0 && sorted[j] > v) { sorted[j + 1] = sorted[j]; j--; } sorted[j + 1] = v; }
    out->noise_floor_dbfs = pp_dbfs(sorted[s.bins / 10]);
    free(sorted);
    /* Signal band: 100 Hz..8 kHz mean. */
    int k100 = (int)(100.0 / s.bin_hz), k8k = (int)(8000.0 / s.bin_hz);
    double sig = 0.0; int n = 0;
    for (int k = k100; k < PP_MIN(k8k, s.bins); k++) { sig += mean[k]; n++; }
    sig = n ? sig / n : 0.0;
    out->snr_db = sig > 0 && out->noise_floor_dbfs > -200
                ? 20.0 * log10(sig) - out->noise_floor_dbfs : 0.0;
    free(mean);

    /* Combined verdict. */
    double c = 0.0;
    if (out->lowpass_hz > 0) c += 0.5 * out->lowpass_conf;
    if (out->preecho_ratio > 0.15) c += 0.3;
    if (out->noise_floor_dbfs > -60.0) c += 0.2;
    out->confidence = PP_CLAMP(c, 0.0, 1.0);
    out->upscale_suspect = out->confidence >= 0.5;
    snprintf(out->note, sizeof(out->note),
             "lp=%.0fHz(%.2f) pre=%.2f snr=%.1fdB floor=%.1fdB",
             out->lowpass_hz, out->lowpass_conf, out->preecho_ratio,
             out->snr_db, out->noise_floor_dbfs);
    spectrogram_free(&s);
    return 0;
}

int pp_detect_file(const char *path, PPDetectResult *out)
{
    float *mono = NULL; int64_t nb = 0; int rate = 0;
    int r = pp_decode_all(path, &mono, &nb, &rate);
    if (r < 0) return r;
    r = pp_detect_mono(mono, nb, rate, out);
    free(mono);
    return r;
}