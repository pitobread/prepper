/* Module 2 tests: a clean sweep has no shelf; a 128k->FLAC upscale does. */
#include "test.h"
#include "synth.h"
#include "prepper/detect.h"

int main(void)
{
    char *dir = synth_tmpdir();
    CHECK(dir, "tmpdir");

    /* Clean sweep: no low-pass shelf expected. */
    char sweep[512]; snprintf(sweep, sizeof(sweep), "%s/sweep.wav", dir);
    float *s = NULL; int64_t n = 0; int rate = 44100;
    synth_sine_sweep(&s, &n, rate, 3.0, 20.0, 20000.0);
    synth_write_wav(sweep, s, n, rate);
    free(s);
    PPDetectResult r;
    CHECK(pp_detect_file(sweep, &r) == 0, "detect sweep");
    CHECK(r.lowpass_hz == 0.0 || r.lowpass_conf < 0.5,
          "sweep should not trip shelf (lp=%.0f conf=%.2f)", r.lowpass_hz, r.lowpass_conf);

    /* 128k MP3 -> FLAC upscale: a hard shelf near 16 kHz. */
    char src[512], mp3[512], flac[512];
    snprintf(src, sizeof(src), "%s/src.wav", dir);
    snprintf(mp3, sizeof(mp3), "%s/src.mp3", dir);
    snprintf(flac, sizeof(flac), "%s/src.flac", dir);
    /* Full-band content so the only roll-off is the codec's shelf. */
    synth_sine_sweep(&s, &n, rate, 4.0, 100.0, 20000.0);
    synth_write_wav(src, s, n, rate);
    free(s);
    if (synth_upscale_128k(src, mp3, flac, 128) == 0) {
        PPDetectResult u;
        CHECK(pp_detect_file(flac, &u) == 0, "detect upscale");
        /* LAME 128k at 44.1 kHz lowpasses around 18.5-19 kHz. */
        CHECK(u.lowpass_hz >= 17500.0 && u.lowpass_hz <= 20000.0,
              "upscale shelf near 19k (got %.0f)", u.lowpass_hz);
        CHECK(u.lowpass_conf > 0.4, "upscale conf %.2f", u.lowpass_conf);
        CHECK(u.upscale_suspect, "upscale suspect");
    } else {
        fprintf(stderr, "(ffmpeg unavailable, skipping upscale case)\n");
    }
    TEST_END();
}