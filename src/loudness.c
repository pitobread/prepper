/* Module 4 — LUFS / True-Peak Normalizer (libebur128, EBU R128 / BS.1770). */

#include "prepper/loudness.h"
#include "prepper/decode.h"
#include "internal.h"

#include <ebur128.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>

void pp_loudness_options_default(PPLoudnessOptions *o)
{
    memset(o, 0, sizeof(*o));
    o->target_lufs = -14.0;
    o->headroom_db = -1.0;
}

int pp_loudness_mono(const float *mono, int64_t nb, int rate,
                     const PPLoudnessOptions *o, PPLoudnessResult *out)
{
    if (!mono || !out || rate <= 0 || nb <= 0) return PP_ERROR(EINVAL);
    PPLoudnessOptions def;
    pp_loudness_options_default(&def);
    if (!o) o = &def;
    memset(out, 0, sizeof(*out));
    out->target_lufs = o->target_lufs != 0 ? o->target_lufs : def.target_lufs;
    out->headroom_db = o->headroom_db != 0 ? o->headroom_db : def.headroom_db;

    ebur128_state *st = ebur128_init(1, (unsigned long)rate,
                                     EBUR128_MODE_I | EBUR128_MODE_LRA |
                                     EBUR128_MODE_TRUE_PEAK);
    if (!st) return PP_ERROR(EIO);
    /* Feed in blocks, tracking the max 3 s short-term loudness. */
    int64_t done = 0;
    double st_max = -200.0;
    while (done < nb) {
        int64_t take = PP_MIN((int64_t)4096, nb - done);
        if (ebur128_add_frames_float(st, mono + done, (unsigned)take)) {
            ebur128_destroy(&st); return PP_ERROR(EIO);
        }
        double sv = 0.0;
        if (ebur128_loudness_shortterm(st, &sv) == 0 && sv > st_max) st_max = sv;
        done += take;
    }
    ebur128_loudness_global(st, &out->integrated_lufs);
    ebur128_loudness_range(st, &out->lra_lu);
    double tp = 0.0;
    ebur128_true_peak(st, 0, &tp);   /* linear, 1.0 = 0 dBTP */
    out->true_peak_dbtp = tp > 0 ? 20.0 * log10(tp) : -200.0;
    out->short_term_max_lufs = st_max;
    ebur128_destroy(&st);

    out->gain_db = out->target_lufs - out->integrated_lufs;

    /* Optional offline render with headroom ceiling. */
    if (o->render && o->render_path) {
        double lin = pow(10.0, out->gain_db / 20.0);
        /* Ceiling: do not let the true peak exceed headroom_db. */
        double ceiling_lin = pow(10.0, out->headroom_db / 20.0);
        double tp_lin = pow(10.0, out->true_peak_dbtp / 20.0);
        if (tp_lin * lin > ceiling_lin)
            lin = ceiling_lin / tp_lin;
        /* Write a 32-bit float WAV. */
        FILE *f = fopen(o->render_path, "wb");
        if (!f) return PP_ERROR(EIO);
        int64_t n = nb;
        uint32_t dsize = (uint32_t)(n * sizeof(float));
        unsigned char hdr[44];
        memcpy(hdr, "RIFF", 4);
        uint32_t riff = 36 + dsize; memcpy(hdr + 4, &riff, 4);
        memcpy(hdr + 8, "WAVE", 4);
        memcpy(hdr + 12, "fmt ", 4);
        uint32_t fmt = 16; memcpy(hdr + 16, &fmt, 4);
        uint16_t af = 3; memcpy(hdr + 20, &af, 2);          /* IEEE float */
        uint16_t ch = 1; memcpy(hdr + 22, &ch, 2);
        uint32_t sr = (uint32_t)rate; memcpy(hdr + 24, &sr, 4);
        uint32_t br = sr * 4; memcpy(hdr + 28, &br, 4);
        uint16_t ba = 4; memcpy(hdr + 32, &ba, 2);
        uint16_t bits = 32; memcpy(hdr + 34, &bits, 2);
        memcpy(hdr + 36, "data", 4); memcpy(hdr + 40, &dsize, 4);
        fwrite(hdr, 1, 44, f);
        float *tmp = malloc(sizeof(float) * (size_t)n);
        if (!tmp) { fclose(f); return PP_ERROR(ENOMEM); }
        for (int64_t i = 0; i < n; i++) tmp[i] = (float)(mono[i] * lin);
        fwrite(tmp, sizeof(float), (size_t)n, f);
        free(tmp);
        fclose(f);
    }
    return 0;
}

int pp_loudness_file(const char *path, const PPLoudnessOptions *o, PPLoudnessResult *out)
{
    float *mono = NULL; int64_t nb = 0; int rate = 0;
    int r = pp_decode_all(path, &mono, &nb, &rate);
    if (r < 0) return r;
    r = pp_loudness_mono(mono, nb, rate, o, out);
    free(mono);
    return r;
}