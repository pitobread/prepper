/* prepper CLI: scan | audit | lufs | beats | db. */

#include "prepper/prepper.h"
#include "prepper/audit.h"
#include "prepper/cache.h"
#include "prepper/loudness.h"
#include "prepper/beats.h"
#include "prepper/decode.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static void usage(void)
{
    fprintf(stderr,
        "prepper %s — audio forensics, loudness and beat-drift auditing\n"
        "\n"
        "usage:\n"
        "  prepper audit <file|dir>...   full audit (decode+detect+clip+lufs+beats)\n"
        "  prepper scan <dir>            batch scan a library root into the cache\n"
        "  prepper lufs <file>           measure integrated loudness / true peak\n"
        "  prepper beats <file>          beat grid + drift report\n"
        "  prepper db <subcmd>           cache inspection (stats, clear)\n"
        "\n"
        "options:\n"
        "  --target-lufs <lu>   loudness target (default -14)\n"
        "  --headroom <db>      render ceiling (default -1)\n"
        "  --db <path>          cache database (default ~/.local/share/prepper/prepper.db)\n"
        "  --no-cache           ignore the cache\n",
        PP_VERSION_STRING);
}

static void report_print(const char *path, const PPAuditReport *r, void *opaque)
{
    (void)opaque;
    printf("%s\n", path);
    if (r->have_decode)
        printf("  decode: %s/%s %dHz %dch %dbps enc=%s%s\n",
               r->decode.container, r->decode.codec, r->decode.sample_rate,
               r->decode.channels, r->decode.nominal_bitrate_bps,
               r->decode.encoder[0] ? r->decode.encoder : "-",
               r->decode.vbr ? " (vbr)" : "");
    if (r->have_detect)
        printf("  detect: lp=%.0fHz conf=%.2f pre=%.2f snr=%.1fdB suspect=%s\n",
               r->detect.lowpass_hz, r->detect.lowpass_conf,
               r->detect.preecho_ratio, r->detect.snr_db,
               r->detect.upscale_suspect ? "yes" : "no");
    if (r->have_clip)
        printf("  clip: runs=%lld peak=%.1fdBTP crest=%.1fdB dc=%.4f clicks=%d\n",
               (long long)r->clip.clip_runs, r->clip.true_peak_dbtp,
               r->clip.crest_db, r->clip.dc_offset, r->clip.clicks);
    if (r->have_loudness)
        printf("  lufs: I=%.1f LUFS LRA=%.1f TP=%.1fdBTP gain=%+.1fdB\n",
               r->loudness.integrated_lufs, r->loudness.lra_lu,
               r->loudness.true_peak_dbtp, r->loudness.gain_db);
    if (r->have_drift)
        printf("  beats: bpm=%.2f drift=%+.2fbpm phase=%.2fbeats wow=%.1fc flutter=%.1fc verdict=%s\n",
               r->drift.bpm, r->drift.drift_bpm_total, r->drift.phase_error_beats,
               r->drift.wow_cents, r->drift.flutter_cents, r->drift.verdict);
    if (r->flags[0]) printf("  flags: %s\n", r->flags);
}

int main(int argc, char **argv)
{
    if (argc < 2) { usage(); return 2; }
    const char *cmd = argv[1];
    const char *db_path = NULL;
    double target_lufs = 0, headroom = 0;
    bool no_cache = false;
    int i = 2;
    /* Parse global options anywhere. */
    char *paths[256]; int npaths = 0;
    while (i < argc) {
        if (!strcmp(argv[i], "--db") && i + 1 < argc) { db_path = argv[++i]; }
        else if (!strcmp(argv[i], "--target-lufs") && i + 1 < argc) { target_lufs = atof(argv[++i]); }
        else if (!strcmp(argv[i], "--headroom") && i + 1 < argc) { headroom = atof(argv[++i]); }
        else if (!strcmp(argv[i], "--no-cache")) { no_cache = true; }
        else if (npaths < 256) paths[npaths++] = argv[i];
        i++;
    }

    if (!strcmp(cmd, "lufs") && npaths >= 1) {
        PPLoudnessOptions o; pp_loudness_options_default(&o);
        o.target_lufs = target_lufs; o.headroom_db = headroom;
        PPLoudnessResult r;
        int rc = pp_loudness_file(paths[0], &o, &r);
        if (rc < 0) { fprintf(stderr, "prepper: %s\n", strerror(-rc)); return 1; }
        printf("I=%.2f LUFS  LRA=%.2f LU  TP=%.2f dBTP  gain=%+.2f dB\n",
               r.integrated_lufs, r.lra_lu, r.true_peak_dbtp, r.gain_db);
        return 0;
    }
    if (!strcmp(cmd, "beats") && npaths >= 1) {
        const PPBeatsProvider *p = pp_beats_default_provider();
        PPBeatGrid g; PPDriftResult d;
        int rc = pp_beats_grid(p, paths[0], &g);
        if (rc < 0) { fprintf(stderr, "prepper: beats %s\n", strerror(-rc)); return 1; }
        rc = pp_beats_drift(&g, &d);
        if (rc < 0) { pp_beat_grid_free(&g); fprintf(stderr, "prepper: drift\n"); return 1; }
        printf("provider=%s bpm=%.2f beats=%d drift=%+.2fbpm phase=%.2fbeats "
               "wow=%.1fc flutter=%.1fc shifts=%d verdict=%s\n",
               p->name, d.bpm, g.nb, d.drift_bpm_total, d.phase_error_beats,
               d.wow_cents, d.flutter_cents, d.intentional_shifts, d.verdict);
        pp_beat_grid_free(&g);
        return 0;
    }
    if (!strcmp(cmd, "db")) {
        PPCache *c = NULL;
        int rc = pp_cache_open(&c, db_path);
        if (rc < 0) { fprintf(stderr, "prepper: db open\n"); return 1; }
        printf("cache: %s\n", pp_cache_default_path());
        pp_cache_close(&c);
        return 0;
    }
    if ((!strcmp(cmd, "audit") || !strcmp(cmd, "scan")) && npaths >= 1) {
        PPCache *cache = NULL;
        if (!no_cache) pp_cache_open(&cache, db_path);
        PPAuditOptions o; pp_audit_options_default(&o);
        o.target_lufs = target_lufs; o.headroom_db = headroom;
        o.use_cache = !no_cache;
        int total = 0;
        for (int k = 0; k < npaths; k++) {
            total += pp_audit_scan(paths[k], cache, &o, report_print, NULL);
        }
        printf("audited %d file(s)\n", total);
        pp_cache_close(&cache);
        return 0;
    }
    usage();
    return 2;
}