/* Cache tests: store/lookup roundtrip and resumability by key. */
#include "test.h"
#include "synth.h"
#include "prepper/cache.h"
#include <string.h>
#include <errno.h>

int main(void)
{
    char *dir = synth_tmpdir();
    char db[512]; snprintf(db, sizeof(db), "%s/cache.db", dir);
    char file[512]; snprintf(file, sizeof(file), "%s/x.wav", dir);
    float *s = NULL; int64_t n = 0;
    synth_clipped(&s, &n, 44100, 1.0, 1000.0, 0.5, 2.0);
    synth_write_wav(file, s, n, 44100);
    free(s);

    PPCache *c = NULL;
    CHECK(pp_cache_open(&c, db) == 0, "open");

    char hash[128];
    CHECK(pp_cache_hash(file, hash) == 0, "hash");
    PPFileKey key = { .path = file, .hash = hash, .size = 0, .mtime_ns = 0 };
    /* Fill size/mtime. */
    #include <sys/stat.h>
    struct stat st; stat(file, &st);
    key.size = st.st_size;
    key.mtime_ns = (int64_t)st.st_mtime * 1000000000;

    CHECK(pp_cache_store(c, &key, "decode", "{\"rate\":44100}") == 0, "store decode");
    CHECK(pp_cache_store(c, &key, "loudness", "{\"I\":-9.0}") == 0, "store loudness");

    /* Argument order: decode, detect, clip, loudness, beats. */
    char *dj = NULL, *dtj = NULL, *cj = NULL, *lj = NULL, *bj = NULL;
    CHECK(pp_cache_lookup(c, &key, &dj, &dtj, &cj, &lj, &bj) == 0, "lookup fresh");
    CHECK(dj && !strcmp(dj, "{\"rate\":44100}"), "decode roundtrip %s", dj ? dj : "(null)");
    CHECK(lj && !strcmp(lj, "{\"I\":-9.0}"), "loudness roundtrip [%s]", lj ? lj : "(null)");
    free(dj); free(dtj); free(cj); free(lj); free(bj);

    /* A changed key (different hash) misses. */
    PPFileKey stale = key; stale.hash = "deadbeef";
    dj = NULL;
    CHECK(pp_cache_lookup(c, &stale, &dj, NULL, NULL, NULL, NULL) == PP_ERROR(ENOENT),
          "stale key misses");

    /* Flags and lufs/drift tables accept writes. */
    PPLoudnessResult l = { .integrated_lufs = -9.0, .lra_lu = 5.0, .true_peak_dbtp = -1.0,
                           .target_lufs = -14.0, .gain_db = -5.0, .headroom_db = -1.0 };
    CHECK(pp_cache_lufs(c, &key, &l, NULL) == 0, "lufs");
    PPDriftResult d = { .bpm = 124.0, .verdict = "stable" };
    CHECK(pp_cache_drift(c, &key, &d) == 0, "drift");
    CHECK(pp_cache_flag(c, &key, "clip", 1.0, "{\"runs\":3}") == 0, "flag");

    pp_cache_close(&c);
    TEST_END();
}