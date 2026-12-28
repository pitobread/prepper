/* SQLite cache: resumable scan results keyed on content hash + size + mtime. */

#include "prepper/cache.h"
#include "prepper/loudness.h"
#include "prepper/beats.h"

#include <sqlite3.h>
#include <openssl/evp.h>
#include <time.h>
#include <sys/stat.h>
#include <pwd.h>
#include <unistd.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

struct PPCache { sqlite3 *db; char *path; };

const char *pp_cache_default_path(void)
{
    static char buf[4096];
    const char *home = getenv("HOME");
    if (!home) { struct passwd *pw = getpwuid(getuid()); home = pw ? pw->pw_dir : "/tmp"; }
    snprintf(buf, sizeof(buf), "%s/.local/share/prepper/prepper.db", home);
    return buf;
}

int pp_cache_hash(const char *path, char *hash_out)
{
    if (!path || !hash_out) return PP_ERROR(EINVAL);
    FILE *f = fopen(path, "rb");
    if (!f) return PP_ERROR(ENOENT);
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    if (!md) { fclose(f); return PP_ERROR(ENOMEM); }
    EVP_DigestInit_ex(md, EVP_sha256(), NULL);
    /* First 4 MiB, last 4 MiB, and the size. */
    static const int64_t CHUNK = 4 * 1024 * 1024;
    fseek(f, 0, SEEK_END);
    int64_t size = ftell(f);
    unsigned char tmp[65536];
    if (size <= 2 * CHUNK) {
        fseek(f, 0, SEEK_SET);
        size_t n;
        while ((n = fread(tmp, 1, sizeof(tmp), f)) > 0) EVP_DigestUpdate(md, tmp, n);
    } else {
        fseek(f, 0, SEEK_SET);
        int64_t left = CHUNK;
        while (left > 0) {
            size_t n = fread(tmp, 1, sizeof(tmp), f);
            if (n == 0) break;
            EVP_DigestUpdate(md, tmp, n); left -= n;
        }
        fseek(f, size - CHUNK, SEEK_SET);
        left = CHUNK;
        while (left > 0) {
            size_t n = fread(tmp, 1, sizeof(tmp), f);
            if (n == 0) break;
            EVP_DigestUpdate(md, tmp, n); left -= n;
        }
    }
    unsigned char dg[EVP_MAX_MD_SIZE]; unsigned int dl = 0;
    EVP_DigestFinal_ex(md, dg, &dl);
    EVP_MD_CTX_free(md); fclose(f);
    /* hex + size suffix so the key changes when only the size changes. */
    for (unsigned i = 0; i < dl; i++) sprintf(hash_out + i * 2, "%02x", dg[i]);
    sprintf(hash_out + dl * 2, "-%lld", (long long)size);
    return 0;
}

static const char *SCHEMA =
    "PRAGMA user_version=1;"
    "PRAGMA journal_mode=WAL;"
    "CREATE TABLE IF NOT EXISTS file_cache("
    " id INTEGER PRIMARY KEY,"
    " path TEXT NOT NULL UNIQUE,"
    " content_hash TEXT NOT NULL,"
    " size INTEGER NOT NULL,"
    " mtime_ns INTEGER NOT NULL,"
    " scanned_at INTEGER NOT NULL,"
    " schema_ver INTEGER NOT NULL,"
    " decode_json TEXT, detect_json TEXT, clip_json TEXT,"
    " loudness_json TEXT, beats_json TEXT);"
    "CREATE TABLE IF NOT EXISTS flag("
    " id INTEGER PRIMARY KEY,"
    " file_id INTEGER NOT NULL REFERENCES file_cache(id) ON DELETE CASCADE,"
    " kind TEXT NOT NULL, severity REAL NOT NULL,"
    " evidence_json TEXT NOT NULL, created_at INTEGER NOT NULL,"
    " UNIQUE(file_id, kind));"
    "CREATE TABLE IF NOT EXISTS lufs_target("
    " file_id INTEGER PRIMARY KEY REFERENCES file_cache(id) ON DELETE CASCADE,"
    " integrated_lufs REAL, lra REAL, true_peak_dbtp REAL,"
    " target_lufs REAL, gain_db REAL, headroom_db REAL, rendered_path TEXT);"
    "CREATE TABLE IF NOT EXISTS drift("
    " file_id INTEGER PRIMARY KEY REFERENCES file_cache(id) ON DELETE CASCADE,"
    " bpm REAL, bpm_detrended REAL, drift_bpm_total REAL,"
    " wow_cents REAL, flutter_cents REAL, periodic_r2 REAL,"
    " intentional_shifts INTEGER, phase_error_beats REAL, verdict TEXT,"
    " max_abs_dev_pct REAL, window_phase_err REAL, dip_depth_pct REAL,"
    " breakdown_dip INTEGER);"
    "CREATE TABLE IF NOT EXISTS scan_session("
    " id INTEGER PRIMARY KEY, root TEXT, started_at INTEGER,"
    " finished_at INTEGER, files INTEGER, errors INTEGER);";

int pp_cache_open(PPCache **out, const char *path)
{
    if (!out) return PP_ERROR(EINVAL);
    PPCache *c = calloc(1, sizeof(*c));
    if (!c) return PP_ERROR(ENOMEM);
    const char *p = path ? path : pp_cache_default_path();
    c->path = strdup(p);
    /* Ensure the directory exists. */
    char dir[4096]; strncpy(dir, p, sizeof(dir) - 1); dir[sizeof(dir) - 1] = 0;
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = 0; mkdir(dir, 0777); }
    if (sqlite3_open(p, &c->db) != SQLITE_OK) { free(c->path); free(c); return PP_ERROR(EIO); }
    /* Parallel scan workers each hold a connection; wait on the write lock
     * instead of dropping rows on SQLITE_BUSY. */
    sqlite3_exec(c->db, "PRAGMA busy_timeout=5000;", NULL, NULL, NULL);
    char *err = NULL;
    if (sqlite3_exec(c->db, SCHEMA, NULL, NULL, &err) != SQLITE_OK) {
        sqlite3_free(err); sqlite3_close(c->db); free(c->path); free(c);
        return PP_ERROR(EIO);
    }
    /* Migrate drift table: add excursion columns if missing. */
    static const char *mig[] = {
        "ALTER TABLE drift ADD COLUMN max_abs_dev_pct REAL;",
        "ALTER TABLE drift ADD COLUMN window_phase_err REAL;",
        "ALTER TABLE drift ADD COLUMN dip_depth_pct REAL;",
        "ALTER TABLE drift ADD COLUMN breakdown_dip INTEGER;",
        NULL
    };
    for (int mi = 0; mig[mi]; mi++)
        sqlite3_exec(c->db, mig[mi], NULL, NULL, NULL); /* no-op if exists */
    /* Clip/hot flags are upserted on re-audit (UNIQUE(file_id,kind)), so no
     * purge here: existing tags survive until their file is rescanned. */
    *out = c;
    return 0;
}

void pp_cache_close(PPCache **p)
{
    if (!p || !*p) return;
    PPCache *c = *p;
    if (c->db) sqlite3_close(c->db);
    free(c->path);
    free(c);
    *p = NULL;
}

static int upsert_row(PPCache *c, const PPFileKey *key)
{
    sqlite3_stmt *st = NULL;
    const char *sql =
        "INSERT INTO file_cache(path,content_hash,size,mtime_ns,scanned_at,schema_ver)"
        " VALUES(?,?,?,?,?,1)"
        " ON CONFLICT(path) DO UPDATE SET content_hash=excluded.content_hash,"
        " size=excluded.size, mtime_ns=excluded.mtime_ns, scanned_at=excluded.scanned_at;";
    if (sqlite3_prepare_v2(c->db, sql, -1, &st, NULL) != SQLITE_OK) return PP_ERROR(EIO);
    sqlite3_bind_text(st, 1, key->path, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, key->hash, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, key->size);
    sqlite3_bind_int64(st, 4, key->mtime_ns);
    sqlite3_bind_int64(st, 5, (int64_t)time(NULL));
    int r = sqlite3_step(st);
    sqlite3_finalize(st);
    return r == SQLITE_DONE ? 0 : PP_ERROR(EIO);
}

static int64_t row_id(PPCache *c, const PPFileKey *key)
{
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(c->db, "SELECT id FROM file_cache WHERE path=?", -1, &st, NULL);
    sqlite3_bind_text(st, 1, key->path, -1, SQLITE_TRANSIENT);
    int64_t id = -1;
    if (sqlite3_step(st) == SQLITE_ROW) id = sqlite3_column_int64(st, 0);
    sqlite3_finalize(st);
    return id;
}

int pp_cache_lookup(PPCache *c, const PPFileKey *key,
                    char **decode_json, char **detect_json, char **clip_json,
                    char **loudness_json, char **beats_json)
{
    if (!c || !key) return PP_ERROR(EINVAL);
    if (decode_json) *decode_json = NULL;
    if (detect_json) *detect_json = NULL;
    if (clip_json) *clip_json = NULL;
    if (loudness_json) *loudness_json = NULL;
    if (beats_json) *beats_json = NULL;
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(c->db,
        "SELECT decode_json,detect_json,clip_json,loudness_json,beats_json"
        " FROM file_cache WHERE path=? AND content_hash=? AND size=? AND mtime_ns=?",
        -1, &st, NULL);
    sqlite3_bind_text(st, 1, key->path, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, key->hash, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, key->size);
    sqlite3_bind_int64(st, 4, key->mtime_ns);
    int found = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        const char *cols[5] = {0,0,0,0,0};
        cols[0] = (const char *)sqlite3_column_text(st, 0);
        cols[1] = (const char *)sqlite3_column_text(st, 1);
        cols[2] = (const char *)sqlite3_column_text(st, 2);
        cols[3] = (const char *)sqlite3_column_text(st, 3);
        cols[4] = (const char *)sqlite3_column_text(st, 4);
        char **outs[5] = { decode_json, detect_json, clip_json, loudness_json, beats_json };
        if (getenv("PP_DEBUG"))
            for (int i = 0; i < 5; i++)
                fprintf(stderr, "[lookup] col%d=%s\n", i, cols[i] ? cols[i] : "(null)");
        for (int i = 0; i < 5; i++)
            if (outs[i] && cols[i]) { *outs[i] = strdup(cols[i]); found = 1; }
    }
    sqlite3_finalize(st);
    return found ? 0 : PP_ERROR(ENOENT);
}

int pp_cache_store(PPCache *c, const PPFileKey *key, const char *module, const char *json)
{
    if (!c || !key || !module || !json) return PP_ERROR(EINVAL);
    int r = upsert_row(c, key);
    if (r < 0) return r;
    const char *col = NULL;
    if (!strcmp(module, "decode")) col = "decode_json";
    else if (!strcmp(module, "detect")) col = "detect_json";
    else if (!strcmp(module, "clip")) col = "clip_json";
    else if (!strcmp(module, "loudness")) col = "loudness_json";
    else if (!strcmp(module, "beats")) col = "beats_json";
    else return PP_ERROR(EINVAL);
    char sql[128];
    snprintf(sql, sizeof(sql), "UPDATE file_cache SET %s=? WHERE path=?", col);
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(c->db, sql, -1, &st, NULL);
    sqlite3_bind_text(st, 1, json, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, key->path, -1, SQLITE_TRANSIENT);
    r = sqlite3_step(st);
    sqlite3_finalize(st);
    return r == SQLITE_DONE ? 0 : PP_ERROR(EIO);
}

int pp_cache_flag(PPCache *c, const PPFileKey *key, const char *kind,
                  double severity, const char *evidence_json)
{
    if (!c || !key || !kind) return PP_ERROR(EINVAL);
    int r = upsert_row(c, key);
    if (r < 0) return r;
    int64_t id = row_id(c, key);
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(c->db,
        "INSERT INTO flag(file_id,kind,severity,evidence_json,created_at)"
        " VALUES(?,?,?,?,?) ON CONFLICT(file_id,kind) DO UPDATE SET"
        " severity=excluded.severity, evidence_json=excluded.evidence_json;",
        -1, &st, NULL);
    sqlite3_bind_int64(st, 1, id);
    sqlite3_bind_text(st, 2, kind, -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(st, 3, severity);
    sqlite3_bind_text(st, 4, evidence_json ? evidence_json : "{}", -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 5, (int64_t)time(NULL));
    r = sqlite3_step(st);
    sqlite3_finalize(st);
    return r == SQLITE_DONE ? 0 : PP_ERROR(EIO);
}

int pp_cache_flag_clear(PPCache *c, const PPFileKey *key, const char *kind)
{
    if (!c || !key || !kind) return PP_ERROR(EINVAL);
    int64_t id = row_id(c, key);
    if (id <= 0) return 0;
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(c->db, "DELETE FROM flag WHERE file_id=? AND kind=?;",
                       -1, &st, NULL);
    sqlite3_bind_int64(st, 1, id);
    sqlite3_bind_text(st, 2, kind, -1, SQLITE_TRANSIENT);
    int r = sqlite3_step(st);
    sqlite3_finalize(st);
    return r == SQLITE_DONE ? 0 : PP_ERROR(EIO);
}

int pp_cache_lufs(PPCache *c, const PPFileKey *key, const PPLoudnessResult *l,
                  const char *rendered_path)
{
    if (!c || !key || !l) return PP_ERROR(EINVAL);
    int r = upsert_row(c, key);
    if (r < 0) return r;
    int64_t id = row_id(c, key);
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(c->db,
        "INSERT INTO lufs_target(file_id,integrated_lufs,lra,true_peak_dbtp,"
        "target_lufs,gain_db,headroom_db,rendered_path) VALUES(?,?,?,?,?,?,?,?)"
        " ON CONFLICT(file_id) DO UPDATE SET integrated_lufs=excluded.integrated_lufs,"
        " lra=excluded.lra, true_peak_dbtp=excluded.true_peak_dbtp,"
        " target_lufs=excluded.target_lufs, gain_db=excluded.gain_db,"
        " headroom_db=excluded.headroom_db, rendered_path=excluded.rendered_path;",
        -1, &st, NULL);
    sqlite3_bind_int64(st, 1, id);
    sqlite3_bind_double(st, 2, l->integrated_lufs);
    sqlite3_bind_double(st, 3, l->lra_lu);
    sqlite3_bind_double(st, 4, l->true_peak_dbtp);
    sqlite3_bind_double(st, 5, l->target_lufs);
    sqlite3_bind_double(st, 6, l->gain_db);
    sqlite3_bind_double(st, 7, l->headroom_db);
    sqlite3_bind_text(st, 8, rendered_path ? rendered_path : "", -1, SQLITE_TRANSIENT);
    r = sqlite3_step(st);
    sqlite3_finalize(st);
    return r == SQLITE_DONE ? 0 : PP_ERROR(EIO);
}

int pp_cache_drift(PPCache *c, const PPFileKey *key, const PPDriftResult *d)
{
    if (!c || !key || !d) return PP_ERROR(EINVAL);
    int r = upsert_row(c, key);
    if (r < 0) return r;
    int64_t id = row_id(c, key);
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(c->db,
        "INSERT INTO drift(file_id,bpm,bpm_detrended,drift_bpm_total,wow_cents,"
        "flutter_cents,periodic_r2,intentional_shifts,phase_error_beats,verdict,"
        "max_abs_dev_pct,window_phase_err,dip_depth_pct,breakdown_dip)"
        " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?)"
        " ON CONFLICT(file_id) DO UPDATE SET bpm=excluded.bpm,"
        " bpm_detrended=excluded.bpm_detrended, drift_bpm_total=excluded.drift_bpm_total,"
        " wow_cents=excluded.wow_cents, flutter_cents=excluded.flutter_cents,"
        " periodic_r2=excluded.periodic_r2, intentional_shifts=excluded.intentional_shifts,"
        " phase_error_beats=excluded.phase_error_beats, verdict=excluded.verdict,"
        " max_abs_dev_pct=excluded.max_abs_dev_pct, window_phase_err=excluded.window_phase_err,"
        " dip_depth_pct=excluded.dip_depth_pct, breakdown_dip=excluded.breakdown_dip;",
        -1, &st, NULL);
    sqlite3_bind_int64(st, 1, id);
    sqlite3_bind_double(st, 2, d->bpm);
    sqlite3_bind_double(st, 3, d->bpm_detrended);
    sqlite3_bind_double(st, 4, d->drift_bpm_total);
    sqlite3_bind_double(st, 5, d->wow_cents);
    sqlite3_bind_double(st, 6, d->flutter_cents);
    sqlite3_bind_double(st, 7, d->periodic_r2);
    sqlite3_bind_int(st, 8, d->intentional_shifts);
    sqlite3_bind_double(st, 9, d->phase_error_beats);
    sqlite3_bind_text(st, 10, d->verdict, -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(st, 11, d->max_abs_dev_pct);
    sqlite3_bind_double(st, 12, d->window_phase_err);
    sqlite3_bind_double(st, 13, d->dip_depth_pct);
    sqlite3_bind_int(st, 14, d->breakdown_dip ? 1 : 0);
    r = sqlite3_step(st);
    sqlite3_finalize(st);
    return r == SQLITE_DONE ? 0 : PP_ERROR(EIO);
}