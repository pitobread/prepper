/* Module 1 tests: decoder & metadata probe on a synthetic sine sweep. */
#include "test.h"
#include "synth.h"
#include "prepper/decode.h"

int main(void)
{
    char *dir = synth_tmpdir();
    CHECK(dir, "tmpdir");
    char path[512]; snprintf(path, sizeof(path), "%s/sweep.wav", dir);

    float *s = NULL; int64_t n = 0; int rate = 44100;
    synth_sine_sweep(&s, &n, rate, 2.0, 20.0, 20000.0);
    CHECK(synth_write_wav(path, s, n, rate) == 0, "write wav");
    free(s);

    PPDecode *d = NULL;
    CHECK(pp_decode_open(&d, path) == 0, "decode open");
    const PPDecodeInfo *info = pp_decode_info(d);
    CHECK(info->sample_rate == rate, "rate %d", info->sample_rate);
    CHECK(info->channels == 1, "channels %d", info->channels);
    CHECK_NEAR(info->duration_s, 2.0, 0.05, "duration");
    CHECK(info->nominal_bitrate_bps > 0 || info->container[0], "bitrate/container");
    pp_decode_close(&d);

    float *mono = NULL; int64_t nb = 0; int rr = 0;
    CHECK(pp_decode_all(path, &mono, &nb, &rr) == 0, "decode all");
    CHECK(nb > rate, "samples %lld", (long long)nb);
    CHECK(rr == rate, "rate out %d", rr);
    free(mono);
    TEST_END();
}