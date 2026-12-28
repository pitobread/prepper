/* Synthetic test-media generators. No external fixtures: every test builds
 * its own audio in a temp directory. */

#ifndef PREPPER_SYNTH_H
#define PREPPER_SYNTH_H

#include <stdint.h>

/* Write a 16-bit PCM WAV mono file at `rate`. */
int synth_write_wav(const char *path, const float *samples, int64_t n, int rate);

/* Logarithmic sine sweep from f0 to f1 over `dur` seconds at `rate`. */
int synth_sine_sweep(float **out, int64_t *n, int rate, double dur,
                     double f0, double f1);

/* A sine at `freq` and amplitude, clipped at `ceil` (|x|>=ceil forced to
 * sign(ceil)), for `dur` seconds. */
int synth_clipped(float **out, int64_t *n, int rate, double dur,
                  double freq, double amp, double ceil);

/* White noise, uniform in [-amp, amp], for `dur` seconds. */
int synth_noise(float **out, int64_t *n, int rate, double dur, double amp);

/* A metronome of clicks at a tempo that ramps linearly from bpm0 to bpm1
 * over `dur` seconds (drifting BPM). */
int synth_drift(float **out, int64_t *n, int rate, double dur,
                double bpm0, double bpm1);

/* Encode `in_path` to MP3 at `kbps`, then copy that MP3 to FLAC (a 128k ->
 * FLAC "upscale"). Uses the ffmpeg binary. Returns 0 on success. */
int synth_upscale_128k(const char *in_path, const char *mp3_path, const char *flac_path,
                       int kbps);

/* A temporary directory path; caller frees. */
char *synth_tmpdir(void);

#endif /* PREPPER_SYNTH_H */