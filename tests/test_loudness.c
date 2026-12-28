/* Module 4 tests: integrated loudness of a known sine, gain sign, render. */
#include "test.h"
#include "synth.h"
#include "prepper/loudness.h"
#include "prepper/clip.h"

int main(void)
{
    char *dir = synth_tmpdir();
    char path[512]; snprintf(path, sizeof(path), "%s/tone.wav", dir);
    float *s = NULL; int64_t n = 0; int rate = 44100;
    /* 1 kHz at 0.5 amplitude: a mid-level tone. */
    synth_clipped(&s, &n, rate, 3.0, 1000.0, 0.5, 2.0);
    synth_write_wav(path, s, n, rate);
    free(s);

    PPLoudnessOptions o; pp_loudness_options_default(&o);
    PPLoudnessResult r;
    CHECK(pp_loudness_file(path, &o, &r) == 0, "loudness");
    /* A 0.5-amplitude sine is about -3 dBFS peak; integrated LUFS lands in a
     * plausible band for a full-scale-ish tone. */
    CHECK(r.integrated_lufs > -30.0 && r.integrated_lufs < 0.0,
          "integrated in range (%.1f)", r.integrated_lufs);
    CHECK(r.true_peak_dbtp < 0.0 && r.true_peak_dbtp > -7.0,
          "true peak (%.1f)", r.true_peak_dbtp);
    CHECK_NEAR(r.gain_db, o.target_lufs - r.integrated_lufs, 1e-6, "gain = target - I");

    /* Render with headroom: output true peak must not exceed the ceiling. */
    char out[512]; snprintf(out, sizeof(out), "%s/render.wav", dir);
    o.render = true; o.render_path = out; o.headroom_db = -3.0;
    CHECK(pp_loudness_file(path, &o, &r) == 0, "loudness render");
    /* Re-measure the rendered file's true peak via the clip module. */
    PPClipResult cr;
    CHECK(pp_clip_file(out, &cr) == 0, "clip render");
    CHECK(cr.true_peak_dbtp <= -2.5, "rendered TP under ceiling (%.1f)", cr.true_peak_dbtp);
    TEST_END();
}