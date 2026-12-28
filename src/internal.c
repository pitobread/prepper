/* Internal shared helpers implementation. */

#include "internal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void pp_fft(double *re, double *im, int n, int inverse)
{
    if (n < 2) return;
    /* bit-reversal permutation */
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { double t = re[i]; re[i] = re[j]; re[j] = t;
                     t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= n; len <<= 1) {
        double ang = (inverse ? 2.0 : -2.0) * M_PI / len;
        double wr = cos(ang), wi = sin(ang);
        for (int i = 0; i < n; i += len) {
            double cr = 1.0, ci = 0.0;
            for (int k = 0; k < len / 2; k++) {
                double ur = re[i + k], ui = im[i + k];
                double vr = re[i + k + len / 2] * cr - im[i + k + len / 2] * ci;
                double vi = re[i + k + len / 2] * ci + im[i + k + len / 2] * cr;
                re[i + k] = ur + vr; im[i + k] = ui + vi;
                re[i + k + len / 2] = ur - vr; im[i + k + len / 2] = ui - vi;
                double nr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr; cr = nr;
            }
        }
    }
    if (inverse) for (int i = 0; i < n; i++) { re[i] /= n; im[i] /= n; }
}

void pp_hann(double *out, int n)
{
    for (int i = 0; i < n; i++)
        out[i] = 0.5 * (1.0 - cos(2.0 * M_PI * i / (n - 1)));
}

double pp_rms(const float *x, int64_t n)
{
    if (n <= 0) return 0.0;
    double s = 0.0;
    for (int64_t i = 0; i < n; i++) s += (double)x[i] * x[i];
    return sqrt(s / (double)n);
}

double pp_peak(const float *x, int64_t n)
{
    double m = 0.0;
    for (int64_t i = 0; i < n; i++) { double a = fabs((double)x[i]); if (a > m) m = a; }
    return m;
}

/* 12-tap lowpass FIR for 4x oversampling (BS.1770 true-peak filter, the
 * standard half-band cascade approximated by one 12-tap polyphase leg). */
static const double TP_TAP[12] = {
    -0.00082, 0.00224, -0.00498, 0.01068, -0.02137, 0.04834,
     0.34277,  0.34277,  0.04834, -0.02137, 0.01068, -0.00498,
};

double pp_true_peak_4x(const float *x, int64_t n)
{
    if (n <= 0) return 0.0;
    /* Normalise the taps to unity DC gain so the filter does not attenuate a
     * full-scale peak (the raw half-band coefficients sum to ~0.75). */
    double tsum = 0.0;
    for (int t = 0; t < 12; t++) tsum += TP_TAP[t];
    double scale = tsum != 0.0 ? 1.0 / tsum : 1.0;
    double peak = 0.0;
    /* For each output phase, convolve the 12 taps over the input. */
    for (int phase = 0; phase < 4; phase++) {
        for (int64_t i = 0; i < n; i++) {
            double acc = 0.0;
            for (int t = 0; t < 12; t++) {
                int64_t idx = i * 4 + phase - 5 + t;
                if (idx < 0 || idx >= n) continue;
                acc += TP_TAP[t] * scale * (double)x[idx];
            }
            double a = fabs(acc);
            if (a > peak) peak = a;
        }
    }
    return peak;
}

int pp_onset_flux(const float *mono, int64_t nb, int rate, int hop, int fft_size,
                  double **env_out)
{
    (void)rate;
    if (nb < fft_size || hop <= 0) return 0;
    int nb_frames = (int)((nb - fft_size) / hop) + 1;
    double *env = malloc(sizeof(double) * (size_t)nb_frames);
    if (!env) return 0;
    double *win = malloc(sizeof(double) * (size_t)fft_size);
    double *re = malloc(sizeof(double) * (size_t)fft_size);
    double *im = malloc(sizeof(double) * (size_t)fft_size);
    double *prev = calloc((size_t)(fft_size / 2 + 1), sizeof(double));
    pp_hann(win, fft_size);
    for (int f = 0; f < nb_frames; f++) {
        int64_t off = (int64_t)f * hop;
        for (int i = 0; i < fft_size; i++) {
            re[i] = mono[off + i] * win[i]; im[i] = 0.0;
        }
        pp_fft(re, im, fft_size, 0);
        double flux = 0.0;
        int half = fft_size / 2;
        for (int k = 0; k <= half; k++) {
            double mag = hypot(re[k], im[k]);
            double d = mag - prev[k];
            if (d > 0) flux += d;
            prev[k] = mag;
        }
        env[f] = flux;
    }
    free(win); free(re); free(im); free(prev);
    *env_out = env;
    return nb_frames;
}

double pp_tempo_autocorr(const double *env, int nb_frames, double fps,
                         double bpm_min, double bpm_max, double *score)
{
    if (nb_frames < 4 || score) *score = 0.0;
    /* Mean-remove the envelope. */
    double mean = 0.0;
    for (int i = 0; i < nb_frames; i++) mean += env[i];
    mean /= nb_frames;
    double *e = malloc(sizeof(double) * (size_t)nb_frames);
    if (!e) return 0.0;
    for (int i = 0; i < nb_frames; i++) e[i] = env[i] - mean;
    double best = -1.0; double best_bpm = 0.0;
    double lag_min = fps * 60.0 / bpm_max;
    double lag_max = fps * 60.0 / bpm_min;
    for (double lag = lag_min; lag <= lag_max; lag += 0.25) {
        int il = (int)lag;
        double acc = 0.0; int cnt = 0;
        for (int i = 0; i + il < nb_frames; i++) { acc += e[i] * e[i + il]; cnt++; }
        if (cnt == 0) continue;
        double ac = acc / cnt;
        /* Prefer faster tempos slightly (log-weight) to avoid octave-down. */
        double bpm = 60.0 * fps / lag;
        double w = ac * (1.0 + 0.1 * log(bpm / 120.0));
        if (w > best) { best = w; best_bpm = bpm; }
    }
    free(e);
    if (score) *score = best;
    return best_bpm;
}

void pp_theil_sen(const double *x, const double *y, int n, double *slope, double *intercept)
{
    if (n <= 1) { if (slope) *slope = 0.0; if (intercept) *intercept = n ? y[0] : 0.0; return; }
    /* All pairwise slopes, take the median. O(n^2); n is small (beats). */
    double *slopes = malloc(sizeof(double) * (size_t)n * (size_t)n);
    int m = 0;
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++) {
            double dx = x[j] - x[i];
            if (dx == 0) continue;
            slopes[m++] = (y[j] - y[i]) / dx;
        }
    if (m == 0) { if (slope) *slope = 0.0; if (intercept) *intercept = y[0]; return; }
    /* insertion sort then median */
    for (int i = 1; i < m; i++) { double v = slopes[i]; int j = i - 1;
        while (j >= 0 && slopes[j] > v) { slopes[j + 1] = slopes[j]; j--; }
        slopes[j + 1] = v; }
    double med = slopes[m / 2];
    /* intercept = median(y - med*x) */
    double *res = malloc(sizeof(double) * (size_t)n);
    for (int i = 0; i < n; i++) res[i] = y[i] - med * x[i];
    for (int i = 1; i < n; i++) { double v = res[i]; int j = i - 1;
        while (j >= 0 && res[j] > v) { res[j + 1] = res[j]; j--; }
        res[j + 1] = v; }
    if (slope) *slope = med;
    if (intercept) *intercept = res[n / 2];
    free(slopes); free(res);
}

double pp_sinusoid_fit(const double *t, const double *y, int n, double f,
                       double *amplitude, double *r2)
{
    /* Design matrix [sin, cos, 1]; normal equations 3x3. */
    double Sss = 0, Scc = 0, Ssc = 0, Ss = 0, Sc = 0, Sn = n;
    double Sy = 0, Sys = 0, Syc = 0;
    double w = 2.0 * M_PI * f;
    for (int i = 0; i < n; i++) {
        double s = sin(w * t[i]), c = cos(w * t[i]);
        Sss += s * s; Scc += c * c; Ssc += s * c; Ss += s; Sc += c;
        Sy += y[i]; Sys += y[i] * s; Syc += y[i] * c;
    }
    double A[3][3] = { {Sss, Ssc, Ss}, {Ssc, Scc, Sc}, {Ss, Sc, Sn} };
    double b[3] = { Sys, Syc, Sy };
    /* Gaussian elimination */
    for (int col = 0; col < 3; col++) {
        int piv = col;
        for (int r = col + 1; r < 3; r++) if (fabs(A[r][col]) > fabs(A[piv][col])) piv = r;
        if (fabs(A[piv][col]) < 1e-12) { if (amplitude) *amplitude = 0; if (r2) *r2 = 0; return 0; }
        for (int k = 0; k < 3; k++) { double t2 = A[col][k]; A[col][k] = A[piv][k]; A[piv][k] = t2; }
        double t2 = b[col]; b[col] = b[piv]; b[piv] = t2;
        for (int r = col + 1; r < 3; r++) {
            double f2 = A[r][col] / A[col][col];
            for (int k = col; k < 3; k++) A[r][k] -= f2 * A[col][k];
            b[r] -= f2 * b[col];
        }
    }
    double x[3] = {0,0,0};
    for (int r = 2; r >= 0; r--) {
        double s = b[r];
        for (int k = r + 1; k < 3; k++) s -= A[r][k] * x[k];
        x[r] = s / A[r][r];
    }
    double amp = hypot(x[0], x[1]);
    /* R^2 */
    double ss_res = 0, ss_tot = 0, ybar = Sy / Sn;
    for (int i = 0; i < n; i++) {
        double pred = x[0] * sin(w * t[i]) + x[1] * cos(w * t[i]) + x[2];
        ss_res += (y[i] - pred) * (y[i] - pred);
        ss_tot += (y[i] - ybar) * (y[i] - ybar);
    }
    if (r2) *r2 = ss_tot > 0 ? 1.0 - ss_res / ss_tot : 0.0;
    if (amplitude) *amplitude = amp;
    return amp;
}

double pp_dbfs(double mag)
{
    return mag > 0 ? 20.0 * log10(mag) : -200.0;
}