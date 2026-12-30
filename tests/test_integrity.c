/* Decode-integrity gate: good / silent / corrupt-header-only files. */
#include "test.h"
#include "synth.h"
#include "prepper/audit.h"
#include <string.h>
#include <stdio.h>

static void craft_corrupt_flac(const char *path)
{
    /* fLaC magic + one STREAMINFO metadata block, zero audio frames. */
    unsigned char si[34] = {0};
    si[0] = 0x00; si[1] = 0x00; /* placeholder */
    FILE *f = fopen(path, "wb");
    fwrite("fLaC", 1, 4, f);
    unsigned char hdr[4] = {0x00, 0x00, 0x00, 0x22}; /* type0, not-last, len34 */
    fwrite(hdr, 1, 4, f);
    fwrite(si, 1, 34, f);
    fclose(f);
}

int main(void)
{
    char *dir = synth_tmpdir();
    CHECK(dir, "tmpdir");
    int rate = 44100;

    /* Good file. */
    char good[512]; snprintf(good, sizeof(good), "%s/good.wav", dir);
    float *s = NULL; int64_t n = 0;
    synth_sine_sweep(&s, &n, rate, 2.0, 100.0, 8000.0);
    synth_write_wav(good, s, n, rate);
    free(s);

    /* Silent file: all-zero samples. */
    char sil[512]; snprintf(sil, sizeof(sil), "%s/silent.wav", dir);
    float z[rate]; memset(z, 0, sizeof(z));
    synth_write_wav(sil, z, rate, rate);

    /* Corrupt: valid header, no frames. */
    char cor[512]; snprintf(cor, sizeof(cor), "%s/corrupt.flac", dir);
    craft_corrupt_flac(cor);

    PPAuditOptions o; pp_audit_options_default(&o);
    o.use_cache = false;

    PPAuditReport r;
    CHECK(pp_audit_file(good, &o, NULL, &r) == 0, "audit good");
    CHECK(r.have_integrity && r.decodable && !r.silent,
          "good decodable=%d silent=%d", r.decodable, r.silent);
    CHECK(r.decoded_samples > 0, "good samples %lld", (long long)r.decoded_samples);

    CHECK(pp_audit_file(sil, &o, NULL, &r) == 0, "audit silent");
    CHECK(r.decodable && r.silent, "silent flagged dec=%d silent=%d rms=%.1f",
          r.decodable, r.silent, r.rms_db);

    CHECK(pp_audit_file(cor, &o, NULL, &r) == 0, "audit corrupt");
    CHECK(!r.decodable && r.decoded_samples == 0,
          "corrupt not decodable dec=%d n=%lld", r.decodable,
          (long long)r.decoded_samples);

    TEST_END();
}