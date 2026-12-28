/* Module 5 — standalone stub beat provider: onset flux + tempo
 * autocorrelation + a straight grid fit. Used when prepper is built without
 * cyanbox, and as the fallback path. */

#include "prepper/beats.h"
#include "prepper/decode.h"
#include "internal.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static int stub_grid(void *opaque, const char *path, PPBeatGrid *out)
{
    (void)opaque;
    float *mono = NULL; int64_t nb = 0; int rate = 0;
    int r = pp_decode_all(path, &mono, &nb, &rate);
    if (r < 0) return r;

    double fps = 100.0; /* onset envelope frames per second */
    int hop = rate / (int)fps;
    double *env = NULL;
    int nb_frames = pp_onset_flux(mono, nb, rate, hop, 2048, &env);
    free(mono);
    if (nb_frames < 8) return PP_ERROR(ENOENT);

    double score = 0.0;
    double bpm = pp_tempo_autocorr(env, nb_frames, fps, 60.0, 200.0, &score);
    free(env);
    if (bpm <= 0) return PP_ERROR(ENOENT);

    /* Straight grid from the first strong onset. */
    double period = 60.0 / bpm;
    int nb_beats = (int)((nb_frames / fps) / period);
    if (nb_beats < 2) nb_beats = 2;
    double *times = malloc(sizeof(double) * (size_t)nb_beats);
    if (!times) return PP_ERROR(ENOMEM);
    double t0 = 0.5 * period; /* start half a period in */
    for (int i = 0; i < nb_beats; i++) times[i] = t0 + i * period;
    out->times = times;
    out->nb = nb_beats;
    out->bpm = bpm;
    out->confidence = PP_CLAMP(score > 0 ? score : 0.5, 0.0, 1.0);
    out->flags = 0;
    return 0;
}

static const PPBeatsProvider stub_provider = {
    .grid = stub_grid,
    .opaque = NULL,
    .name = "stub",
};

const PPBeatsProvider *pp_beats_stub_provider(void)
{
    return &stub_provider;
}