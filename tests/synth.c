/* Synthetic test-media generators implementation. */

#include "synth.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

int synth_write_wav(const char *path, const float *samples, int64_t n, int rate)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    uint32_t dsize = (uint32_t)(n * 2);
    unsigned char hdr[44];
    memcpy(hdr, "RIFF", 4);
    uint32_t riff = 36 + dsize; memcpy(hdr + 4, &riff, 4);
    memcpy(hdr + 8, "WAVE", 4);
    memcpy(hdr + 12, "fmt ", 4);
    uint32_t fmt = 16; memcpy(hdr + 16, &fmt, 4);
    uint16_t af = 1; memcpy(hdr + 20, &af, 2);
    uint16_t ch = 1; memcpy(hdr + 22, &ch, 2);
    uint32_t sr = (uint32_t)rate; memcpy(hdr + 24, &sr, 4);
    uint32_t br = sr * 2; memcpy(hdr + 28, &br, 4);
    uint16_t ba = 2; memcpy(hdr + 32, &ba, 2);
    uint16_t bits = 16; memcpy(hdr + 34, &bits, 2);
    memcpy(hdr + 36, "data", 4); memcpy(hdr + 40, &dsize, 4);
    fwrite(hdr, 1, 44, f);
    int16_t *buf = malloc(sizeof(int16_t) * (size_t)n);
    for (int64_t i = 0; i < n; i++) {
        float v = samples[i];
        if (v > 1) v = 1;
        if (v < -1) v = -1;
        buf[i] = (int16_t)(v * 32767.0f);
    }
    fwrite(buf, 2, (size_t)n, f);
    free(buf);
    fclose(f);
    return 0;
}

int synth_sine_sweep(float **out, int64_t *n, int rate, double dur,
                     double f0, double f1)
{
    int64_t N = (int64_t)(dur * rate);
    float *s = malloc(sizeof(float) * (size_t)N);
    double phase = 0.0;
    double k = log(f1 / f0) / dur;
    for (int64_t i = 0; i < N; i++) {
        double t = (double)i / rate;
        double freq = f0 * exp(k * t);
        phase += 2.0 * M_PI * freq / rate;
        s[i] = (float)(0.5 * sin(phase));
    }
    *out = s; *n = N;
    return 0;
}

int synth_clipped(float **out, int64_t *n, int rate, double dur,
                  double freq, double amp, double ceil)
{
    int64_t N = (int64_t)(dur * rate);
    float *s = malloc(sizeof(float) * (size_t)N);
    for (int64_t i = 0; i < N; i++) {
        double t = (double)i / rate;
        double v = amp * sin(2.0 * M_PI * freq * t);
        if (v > ceil) v = ceil;
        if (v < -ceil) v = -ceil;
        s[i] = (float)v;
    }
    *out = s; *n = N;
    return 0;
}

int synth_noise(float **out, int64_t *n, int rate, double dur, double amp)
{
    int64_t N = (int64_t)(dur * rate);
    float *s = malloc(sizeof(float) * (size_t)N);
    unsigned seed = 12345;
    for (int64_t i = 0; i < N; i++) {
        seed = seed * 1103515245u + 12345u;
        s[i] = (float)(((double)(seed >> 16) / 32768.0 - 1.0) * amp);
    }
    *out = s; *n = N;
    return 0;
}

int synth_drift(float **out, int64_t *n, int rate, double dur,
                double bpm0, double bpm1)
{
    int64_t N = (int64_t)(dur * rate);
    float *s = calloc((size_t)N, sizeof(float));
    /* Click train: a short burst every beat, tempo ramping bpm0->bpm1. */
    double t = 0.0;
    double beat = 0.0;
    while (beat < dur) {
        double frac = beat / dur;
        double bpm = bpm0 + (bpm1 - bpm0) * frac;
        int64_t idx = (int64_t)(beat * rate);
        int burst = rate / 100; /* 10 ms click */
        for (int k = 0; k < burst && idx + k < N; k++)
            s[idx + k] = (float)(exp(-k / (double)(burst / 4)) * sin(2.0 * M_PI * 1000 * k / rate));
        beat += 60.0 / bpm;
        (void)t;
    }
    *out = s; *n = N;
    return 0;
}

int synth_upscale_128k(const char *in_path, const char *mp3_path, const char *flac_path,
                       int kbps)
{
    char cmd[2048];
    snprintf(cmd, sizeof(cmd),
             "ffmpeg -y -loglevel error -i '%s' -codec:a libmp3lame -b:a %dk '%s'",
             in_path, kbps, mp3_path);
    if (system(cmd) != 0) return -1;
    snprintf(cmd, sizeof(cmd),
             "ffmpeg -y -loglevel error -i '%s' -codec:a flac '%s'",
             mp3_path, flac_path);
    if (system(cmd) != 0) return -1;
    return 0;
}

char *synth_tmpdir(void)
{
    char *d = strdup("/tmp/prepper-test-XXXXXX");
    if (!mkdtemp(d)) { free(d); return NULL; }
    return d;
}