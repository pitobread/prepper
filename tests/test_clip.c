/* Module 3 tests: a clipped WAV reports clip runs, ~0 dBTP, low crest. */
#include "test.h"
#include "synth.h"
#include "prepper/clip.h"

int main(void)
{
    char *dir = synth_tmpdir();
    char path[512]; snprintf(path, sizeof(path), "%s/clipped.wav", dir);
    float *s = NULL; int64_t n = 0; int rate = 44100;
    /* 1 kHz at amplitude 1.2 clipped at 1.0: heavy hard flat-topping. */
    synth_clipped(&s, &n, rate, 2.0, 1000.0, 1.2, 1.0);
    synth_write_wav(path, s, n, rate);
    free(s);

    PPClipResult r;
    CHECK(pp_clip_file(path, &r) == 0, "clip");
    CHECK(r.clip_runs > 0, "clip runs %lld", (long long)r.clip_runs);
    CHECK(r.longest_run >= 3, "longest run %lld", (long long)r.longest_run);
    CHECK_NEAR(r.true_peak_dbtp, 0.0, 1.0, "true peak ~0 dBTP");
    CHECK(r.crest_db < 6.0, "crest low for clipped (%.1f)", r.crest_db);
    CHECK_NEAR(r.dc_offset, 0.0, 0.05, "dc offset ~0");

    /* A clean sine should have no clip runs. */
    char clean[512]; snprintf(clean, sizeof(clean), "%s/clean.wav", dir);
    synth_clipped(&s, &n, rate, 2.0, 1000.0, 0.5, 2.0);
    synth_write_wav(clean, s, n, rate);
    free(s);
    PPClipResult c;
    CHECK(pp_clip_file(clean, &c) == 0, "clip clean");
    CHECK(c.clip_runs == 0, "clean has no clips (%lld)", (long long)c.clip_runs);
    TEST_END();
}