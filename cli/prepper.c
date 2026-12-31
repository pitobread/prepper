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
#include <math.h>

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

/* Clipping verdict thresholds (mirrored in qc_bridge.py). */
#define WARN_TP_MAX   4.5    /* dBTP ceiling before FAIL */
#define WARN_CLIP_PCT 0.10   /* clipped-percent ceiling before FAIL */
#define FAIL_FLAT_RUN 12     /* flat samples that auto-quarantine */
#define CLIPPED_FLOOR 1000   /* clipped samples before flat-run gates apply */
#define RUN6_FAIL     2.5    /* runs_ge6_per_min above this FAILs */
#define RUN6_WARN     0.5    /* runs_ge6_per_min in [0.5, 2.5] WARNs */

/* Verdict rank: 0 PASS, 1 WARN, 2 FAIL. FAIL on real clipping or over-0dBTP
 * peak; WARN on limited/hot, upscale suspect, a hard spectral cutoff, or an
 * unstable beat grid. */
static int verdict_of(const PPAuditReport *r)
{
    int v = 0;
    /* Integrity gate: corrupt / header-only / silent files always FAIL. */
    if (r->have_integrity && (!r->decodable || r->silent)) return 2;
    if (r->have_clip) {
        /* Clipping policy (mirrored in qc_bridge.py):
         *   WARN_TP_MAX 4.5 dBTP, WARN_CLIP_PCT 0.10%, FAIL_FLAT_RUN 12,
         *   runs_ge6_per_min FAIL > 2.5 / WARN 0.5-2.5.
         * Flat-run and run-rate gates only apply once CLIPPED_FLOOR (1000)
         * clipped samples are present, so sparse flat-tops stay WARN/HOT.
         * Sanity floor: a run-rate FAIL with <500 samples and <0.05% clip
         * downgrades to WARN. */
        double pct = r->clip.hard_ratio * 100.0;
        double tp = r->clip.true_peak_dbtp;
        int64_t cs = r->clip.clipped_samples, lr = r->clip.longest_run;
        double r6 = r->clip.runs_ge6_per_min;
        bool fail = false, warn = false, fail_r6 = false;
        if (pct > WARN_CLIP_PCT) fail = true;
        if (tp > WARN_TP_MAX) fail = true;
        if (cs >= CLIPPED_FLOOR) {
            if (lr >= FAIL_FLAT_RUN) fail = true; else if (lr >= 6) warn = true;
            if (r6 > RUN6_FAIL) { fail = true; fail_r6 = true; }
            else if (r6 >= RUN6_WARN) warn = true;
        }
        /* Sanity floor only downgrades a run-rate FAIL, never tp/pct/flat. */
        if (fail && fail_r6 && cs < 500 && pct < 0.05) { fail = false; warn = true; }
        if (fail) v = 2;
        else if (warn || r->clip.limited || cs > 0) v = 1;
    }
    if (r->have_detect) {
        if (r->detect.upscale_suspect && v < 1) v = 1;
        if (r->detect.lowpass_hz > 0 && r->detect.lowpass_hz < 16000.0 &&
            r->detect.lowpass_conf > 0.5 && v < 1) v = 1;
    }
    if (r->have_drift && strcmp(r->drift.verdict, "stable") && v < 1) v = 1;
    return v;
}

static const char *verdict_name(int v)
{
    return v >= 2 ? "FAIL" : (v == 1 ? "WARN" : "PASS");
}

static void json_print(const char *path, const PPAuditReport *r, void *opaque)
{
    int *worst = opaque;
    int v = verdict_of(r);
    if (worst && v > *worst) *worst = v;
    double tp = r->have_clip ? r->clip.true_peak_dbtp
              : (r->have_loudness ? r->loudness.true_peak_dbtp : 0.0);
    double lp = r->have_detect ? r->detect.lowpass_hz : 0.0;
    double lufs = r->have_loudness ? r->loudness.integrated_lufs : 0.0;
    if (!isfinite(tp)) tp = -200.0;
    if (!isfinite(lufs)) lufs = -200.0;
    printf("{\"path\":\"%s\",\"verdict\":\"%s\",\"metrics\":{"
           "\"clipped_samples\":%lld,"
           "\"clipped_pct\":%.4f,"
           "\"longest_run\":%lld,"
           "\"runs_ge6_per_min\":%.1f,"
           "\"true_peak_db\":%.2f,"
           "\"spectral_cutoff_hz\":%.0f,"
           "\"suspected_upscale\":%s,"
           "\"integrated_lufs\":%.2f,"
           "\"bpm\":%.2f,"
           "\"drift_bpm\":%.2f,"
           "\"drift_verdict\":\"%s\","
           "\"hot\":%s,"
           "\"decodable\":%s,"
           "\"decoded_samples\":%lld,"
           "\"duration_s\":%.3f,"
           "\"rms_db\":%.2f,"
           "\"peak_db\":%.2f,"
           "\"silent\":%s}}\n",
           path, verdict_name(v),
           (long long)(r->have_clip ? r->clip.clipped_samples : 0),
           r->have_clip ? r->clip.hard_ratio * 100.0 : 0.0,
           (long long)(r->have_clip ? r->clip.longest_run : 0),
           r->have_clip ? r->clip.runs_ge6_per_min : 0.0,
           tp, lp,
           (r->have_detect && r->detect.upscale_suspect) ? "true" : "false",
           lufs,
           r->have_drift ? r->drift.bpm : 0.0,
           r->have_drift ? r->drift.drift_bpm_total : 0.0,
           r->have_drift ? r->drift.verdict : "-",
           (r->have_clip && r->clip.limited) ? "true" : "false",
           (r->have_integrity && r->decodable) ? "true" : "false",
           (long long)(r->have_integrity ? r->decoded_samples : 0),
           r->have_integrity ? r->duration_s : 0.0,
           r->have_integrity ? r->rms_db : -120.0,
           r->have_integrity ? r->peak_db : -120.0,
           (r->have_integrity && r->silent) ? "true" : "false");
}

int main(int argc, char **argv)
{
    if (argc < 2) { usage(); return 2; }
    const char *cmd = argv[1];
    const char *db_path = NULL;
    double target_lufs = 0, headroom = 0;
    bool no_cache = false, json = false;
    int i = 2;
    /* Parse global options anywhere. */
    char *paths[256]; int npaths = 0;
    while (i < argc) {
        if (!strcmp(argv[i], "--db") && i + 1 < argc) { db_path = argv[++i]; }
        else if (!strcmp(argv[i], "--target-lufs") && i + 1 < argc) { target_lufs = atof(argv[++i]); }
        else if (!strcmp(argv[i], "--headroom") && i + 1 < argc) { headroom = atof(argv[++i]); }
        else if (!strcmp(argv[i], "--no-cache")) { no_cache = true; }
        else if (!strcmp(argv[i], "--json")) { json = true; }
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
        int total = 0, worst = 0;
        for (int k = 0; k < npaths; k++) {
            if (json) {
                /* One JSON object per file; exit code = worst verdict. */
                total += pp_audit_scan(paths[k], cache, &o, json_print, &worst);
            } else {
                total += pp_audit_scan(paths[k], cache, &o, report_print, NULL);
            }
        }
        if (!json) printf("audited %d file(s)\n", total);
        pp_cache_close(&cache);
        return worst;
    }
    usage();
    return 2;
}