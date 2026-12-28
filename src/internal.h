/* Internal shared helpers: FFT, windowing, RMS/peak, true-peak oversample,
 * onset flux, tempo autocorrelation, Theil-Sen detrend. Not public. */

#ifndef PREPPER_INTERNAL_H
#define PREPPER_INTERNAL_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* In-place iterative radix-2 Cooley-Tukey FFT. n must be a power of two.
 * re/im are length-n arrays; the result is the DFT in the same arrays. */
void pp_fft(double *re, double *im, int n, int inverse);

/* Hann window of length n into out. */
void pp_hann(double *out, int n);

/* RMS and peak of a mono buffer. */
double pp_rms(const float *x, int64_t n);
double pp_peak(const float *x, int64_t n);

/* 4x oversampled true peak via a 12-tap polyphase FIR (BS.1770-style).
 * Returns the peak magnitude (linear, can exceed 1.0). */
double pp_true_peak_4x(const float *x, int64_t n);

/* Spectral flux onset envelope: hop samples, fft_size window, Hann. Fills
 * env with nb_frames values (non-negative). Returns nb_frames. */
int pp_onset_flux(const float *mono, int64_t nb, int rate, int hop, int fft_size,
                  double **env_out);

/* Tempo by autocorrelation of the onset envelope over [bpm_min, bpm_max].
 * Returns the best BPM (0 on failure) and fills *score with its peak. */
double pp_tempo_autocorr(const double *env, int nb_frames, double fps,
                         double bpm_min, double bpm_max, double *score);

/* Theil-Sen robust linear fit over (x[], y[]): returns slope and intercept. */
void pp_theil_sen(const double *x, const double *y, int n, double *slope, double *intercept);

/* Least-squares fit of a*sin(2 pi f t)+b*cos(2 pi f t)+c over t[]; returns
 * the amplitude and the R^2 of the fit. */
double pp_sinusoid_fit(const double *t, const double *y, int n, double f,
                       double *amplitude, double *r2);

/* dBFS of a linear magnitude (ref 1.0). */
double pp_dbfs(double mag);

#endif /* PREPPER_INTERNAL_H */