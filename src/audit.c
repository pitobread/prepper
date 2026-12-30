/* Orchestrator: run modules over a file or library root, consult the cache. */

#include "prepper/audit.h"
#include "prepper/cache.h"
#include "prepper/decode.h"
#include "prepper/detect.h"
#include "prepper/clip.h"
#include "prepper/loudness.h"
#include "prepper/beats.h"

#include <sys/stat.h>
#include <dirent.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>

void pp_audit_options_default(PPAuditOptions *o)
{
    memset(o, 0, sizeof(*o));
    o->decode = o->detect = o->clip = o->loudness = o->beats = true;
    o->use_cache = true;
}

static bool is_audio(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot) return false;
    static const char *exts[] = { ".mp3", ".flac", ".wav", ".aiff", ".aif", ".ogg", ".m4a", ".m4b", ".opus", NULL };
    for (int i = 0; exts[i]; i++) if (!strcasecmp(dot, exts[i])) return true;
    return false;
}

static void fill_key(const char *path, PPFileKey *key, char *hashbuf)
{
    struct stat st;
    key->path = path;
    if (stat(path, &st) == 0) {
        key->size = st.st_size;
#if defined(__APPLE__)
        key->mtime_ns = (int64_t)st.st_mtimespec.tv_sec * 1000000000 + st.st_mtimespec.tv_nsec;
#else
        key->mtime_ns = (int64_t)st.st_mtim.tv_sec * 1000000000 + st.st_mtim.tv_nsec;
#endif
    } else { key->size = 0; key->mtime_ns = 0; }
    pp_cache_hash(path, hashbuf);
    key->hash = hashbuf;
}

int pp_audit_file(const char *path, const PPAuditOptions *o, PPCache *cache,
                  PPAuditReport *report)
{
    if (!path || !report) return PP_ERROR(EINVAL);
    PPAuditOptions def;
    pp_audit_options_default(&def);
    if (!o) o = &def;
    memset(report, 0, sizeof(*report));

    char hashbuf[128];
    fill_key(path, &report->key, hashbuf);

    /* Cache lookup: skip modules whose key is unchanged. */
    char *cj = NULL, *dj = NULL, *lj = NULL, *gj = NULL, *bj = NULL;
    bool cached = false;
    if (o->use_cache && cache) {
        if (pp_cache_lookup(cache, &report->key, &cj, &dj, &lj, &gj, &bj) == 0)
            cached = true;
    }
    (void)cached; /* skeleton: always recompute, store results */

    if (o->decode) {
        PPDecode *d = NULL;
        if (pp_decode_open(&d, path) == 0) {
            report->decode = *pp_decode_info(d);
            report->have_decode = true;
            pp_decode_close(&d);
        }
    }
    /* Decode-integrity gate: fully decode and measure level so corrupt,
     * header-only and silent files can be failed. */
    {
        float *mono = NULL; int64_t nb = 0; int rate = 0;
        report->have_integrity = true;
        if (pp_decode_all(path, &mono, &nb, &rate) == 0 && mono && nb > 0) {
            double acc = 0.0, peak = 0.0;
            for (int64_t i = 0; i < nb; i++) {
                double v = mono[i];
                acc += v * v;
                double a = v < 0 ? -v : v;
                if (a > peak) peak = a;
            }
            double rms = sqrt(acc / (double)nb);
            report->decodable = true;
            report->decoded_samples = nb;
            report->duration_s = rate > 0 ? (double)nb / rate : 0.0;
            report->rms_db = rms > 1e-9 ? 20.0 * log10(rms) : -120.0;
            report->peak_db = peak > 1e-9 ? 20.0 * log10(peak) : -120.0;
            report->silent = report->rms_db < -50.0;
        } else {
            report->decodable = false;
            report->decoded_samples = 0;
            report->duration_s = 0.0;
            report->rms_db = -120.0;
            report->peak_db = -120.0;
            report->silent = false;
        }
        free(mono);
    }
    if (o->detect) {
        if (pp_detect_file(path, &report->detect) == 0) report->have_detect = true;
    }
    if (o->clip) {
        if (pp_clip_file(path, &report->clip) == 0) report->have_clip = true;
    }
    if (o->loudness) {
        PPLoudnessOptions lo;
        pp_loudness_options_default(&lo);
        lo.target_lufs = o->target_lufs;
        lo.headroom_db = o->headroom_db;
        if (pp_loudness_file(path, &lo, &report->loudness) == 0) report->have_loudness = true;
    }
    if (o->beats) {
        const PPBeatsProvider *p = o->beats_provider ? o->beats_provider
                                                     : pp_beats_default_provider();
        PPBeatGrid g;
        if (pp_beats_grid(p, path, &g) == 0) {
            if (pp_beats_drift(&g, &report->drift) == 0) report->have_drift = true;
            pp_beat_grid_free(&g);
        }
    }

    /* Flags. */
    char *fp = report->flags; size_t left = sizeof(report->flags);
    #define ADDFLAG(kind, cond) do { if (cond && left > 2) { \
        int n = snprintf(fp, left, "%s%s", fp[0] ? ";" : "", kind); \
        if (n > 0 && (size_t)n < left) { fp += n; left -= n; } } } while (0)
    ADDFLAG("upscale", report->have_detect && report->detect.upscale_suspect);
    ADDFLAG("lowpass", report->have_detect && report->detect.lowpass_hz > 0);
    ADDFLAG("clip", report->have_clip && report->clip.clip_runs > 0);
    ADDFLAG("dc", report->have_clip && fabs(report->clip.dc_offset) > 0.001);
    ADDFLAG("click", report->have_clip && report->clip.clicks > 0);
    ADDFLAG("drift", report->have_drift && !strcmp(report->drift.verdict, "drift"));
    ADDFLAG("wow", report->have_drift && !strcmp(report->drift.verdict, "wow"));
    #undef ADDFLAG

    /* Store to cache. */
    if (cache) {
        if (report->have_decode) {
            char j[256];
            snprintf(j, sizeof(j), "{\"rate\":%d,\"ch\":%d,\"br\":%d,\"enc\":\"%s\"}",
                     report->decode.sample_rate, report->decode.channels,
                     report->decode.nominal_bitrate_bps, report->decode.encoder);
            pp_cache_store(cache, &report->key, "decode", j);
        }
        if (report->have_detect) {
            char j[320];
            snprintf(j, sizeof(j),
                     "{\"sv\":2,\"lp\":%.0f,\"lpc\":%.2f,\"pre\":%.2f,\"snr\":%.1f,"
                     "\"duty\":%.2f,\"step\":%.1f,\"dhi\":%.1f,\"mm\":%d,\"sev\":%.2f}",
                     report->detect.lowpass_hz, report->detect.lowpass_conf,
                     report->detect.preecho_ratio, report->detect.snr_db,
                     report->detect.duty_cycle, report->detect.step_db,
                     report->detect.hi_snr_delta_db, report->detect.codec_mismatch ? 1 : 0,
                     report->detect.severity);
            pp_cache_store(cache, &report->key, "detect", j);
        }
        if (report->have_loudness)
            pp_cache_lufs(cache, &report->key, &report->loudness, NULL);
        if (report->have_drift)
            pp_cache_drift(cache, &report->key, &report->drift);
        if (report->have_detect && report->detect.upscale_suspect)
            pp_cache_flag(cache, &report->key, "upscale", report->detect.severity,
                          report->detect.note);
        else
            pp_cache_flag_clear(cache, &report->key, "upscale");
        if (report->have_clip) {
            /* Gated clip rating: no base offset. Severity stays 0 unless the
             * hard-clip ratio or HF crunch crosses a minimum; then edge snap,
             * HF grit and polarity asymmetry add on top. */
            const PPClipResult *c = &report->clip;
            double cr = 0.0;
            if (c->hard_ratio > 0.001 || c->hf_clip_delta_db > 6.0) {
                cr += PP_MIN(0.5, c->hard_ratio * 20.0);
                cr += PP_MIN(0.3, c->edge_jump_p95 * 0.3);
                if (c->hf_clip_delta_db > 6.0)
                    cr += PP_MIN(0.2, (c->hf_clip_delta_db - 6.0) / 20.0);
                cr += PP_MIN(0.1, c->asymmetry * 0.1);
            }
            cr = PP_CLAMP(cr, 0.0, 1.0);
            /* Only flag 'clip' when the gated rating is nonzero; a flat run
             * that never crosses the gate is covered by 'hot' below. */
            if (cr > 0.0) {
                char j[200];
                snprintf(j, sizeof(j),
                         "{\"sv\":2,\"runs\":%lld,\"samples\":%lld,\"hr\":%.4f,"
                         "\"ej\":%.2f,\"hf\":%.1f,\"as\":%.2f,\"sev\":%.2f}",
                         (long long)c->clip_runs, (long long)c->clipped_samples,
                         c->hard_ratio, c->edge_jump_p95, c->hf_clip_delta_db,
                         c->asymmetry, cr);
                pp_cache_flag(cache, &report->key, "clip", cr, j);
            } else {
                pp_cache_flag_clear(cache, &report->key, "clip");
            }
            /* Hot/limited badge: ceiling plateaus but no hard clip. */
            if (c->limited) {
                char j[120];
                snprintf(j, sizeof(j), "{\"sv\":2,\"ceil\":%lld}",
                         (long long)c->ceiling_samples);
                pp_cache_flag(cache, &report->key, "hot", 0.2, j);
            } else {
                pp_cache_flag_clear(cache, &report->key, "hot");
            }
        }
    }
    return 0;
}

int pp_audit_scan(const char *root, PPCache *cache, const PPAuditOptions *o,
                  void (*on_file)(const char *, const PPAuditReport *, void *),
                  void *opaque)
{
    if (!root) return PP_ERROR(EINVAL);
    int count = 0;
    /* A single file is audited directly. */
    struct stat rst;
    if (stat(root, &rst) == 0 && S_ISREG(rst.st_mode)) {
        PPAuditReport rep;
        if (pp_audit_file(root, o, cache, &rep) == 0) {
            count = 1;
            if (on_file) on_file(root, &rep, opaque);
        }
        return count;
    }
    /* Single-level recursion via a simple stack of directories. */
    char **stack = NULL; int stack_n = 0, stack_cap = 0;
    stack = malloc(sizeof(char *) * 16);
    stack_cap = 16; stack[stack_n++] = strdup(root);
    while (stack_n > 0) {
        char *dir = stack[--stack_n];
        DIR *d = opendir(dir);
        if (!d) { free(dir); continue; }
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char path[4096];
            snprintf(path, sizeof(path), "%s/%s", dir, de->d_name);
            struct stat st;
            if (stat(path, &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) {
                if (stack_n == stack_cap) {
                    stack_cap *= 2;
                    stack = realloc(stack, sizeof(char *) * (size_t)stack_cap);
                }
                stack[stack_n++] = strdup(path);
            } else if (is_audio(de->d_name)) {
                PPAuditReport rep;
                if (pp_audit_file(path, o, cache, &rep) == 0) {
                    count++;
                    if (on_file) on_file(path, &rep, opaque);
                }
            }
        }
        closedir(d);
        free(dir);
    }
    free(stack);
    return count;
}