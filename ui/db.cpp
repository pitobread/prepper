#include "db.h"

#include <sqlite3.h>
#include <cstring>
#include <cstdio>

#include "prepper/beats.h"

static sqlite3 *g_db = nullptr;
static std::string g_db_path;

bool gui_db_open(const char *path, std::string *err)
{
    if (g_db) { gui_db_close(); }
    g_db_path = path ? path : "";
    /* Read-only URI so a concurrent WAL writer never blocks the table. */
    std::string uri = std::string("file:") + (path ? path : "") + "?mode=ro";
    int rc = sqlite3_open_v2(uri.c_str(), &g_db,
                             SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, nullptr);
    if (rc != SQLITE_OK) {
        if (err) *err = sqlite3_errmsg(g_db);
        if (g_db) { sqlite3_close(g_db); g_db = nullptr; }
        return false;
    }
    sqlite3_busy_timeout(g_db, 250);
    return true;
}

void gui_db_close(void)
{
    if (g_db) { sqlite3_close(g_db); g_db = nullptr; }
}

bool gui_db_remove(int64_t id)
{
    if (g_db_path.empty()) return false;
    sqlite3 *w = nullptr;
    if (sqlite3_open(g_db_path.c_str(), &w) != SQLITE_OK) { if (w) sqlite3_close(w); return false; }
    sqlite3_busy_timeout(w, 250);
    sqlite3_stmt *st = nullptr;
    /* file_cache cascade removes flag/lufs/drift rows. */
    bool ok = sqlite3_prepare_v2(w, "DELETE FROM file_cache WHERE id=?;", -1, &st, nullptr) == SQLITE_OK;
    if (ok) { sqlite3_bind_int64(st, 1, id); ok = sqlite3_step(st) == SQLITE_DONE; }
    if (st) sqlite3_finalize(st);
    sqlite3_close(w);
    return ok;
}

const char *gui_beats_backend(void)
{
    const PPBeatsProvider *p = pp_beats_default_provider();
    return p && p->name ? p->name : "stub";
}

static const char *col_text(sqlite3_stmt *st, int i)
{
    const unsigned char *t = sqlite3_column_text(st, i);
    return t ? (const char *)t : "";
}

int gui_db_load_library(const char *filter, int sort_column, bool descending,
                        std::vector<LibRow> *out)
{
    out->clear();
    if (!g_db) return 0;

    /* sort_column: 0 path, 1 size, 2 mtime, 3 lufs, 4 drift, 5 flags */
    static const char *order[] = {
        "path", "size", "mtime_ns",
        "lt.integrated_lufs", "d.drift_bpm_total",
        "(SELECT max(severity) FROM flag WHERE file_id=fc.id)"
    };
    const char *ord = order[sort_column >= 0 && sort_column < 6 ? sort_column : 0];

    const char *sql =
        "SELECT fc.id, fc.path, fc.content_hash, fc.size, fc.mtime_ns, fc.scanned_at,"
        " fc.decode_json IS NOT NULL, fc.detect_json IS NOT NULL,"
        " fc.clip_json IS NOT NULL, fc.loudness_json IS NOT NULL, fc.beats_json IS NOT NULL,"
        " (SELECT group_concat(kind) FROM flag WHERE file_id=fc.id), "
        " (SELECT max(severity) FROM flag WHERE file_id=fc.id), "
        " lt.integrated_lufs, lt.lra, lt.true_peak_dbtp, lt.gain_db, lt.file_id IS NOT NULL,"
        " d.bpm, d.drift_bpm_total, d.wow_cents, d.flutter_cents, d.phase_error_beats,"
        " d.intentional_shifts, d.verdict, d.file_id IS NOT NULL,"
        " (SELECT severity FROM flag WHERE file_id=fc.id AND kind='clip'),"
        " (SELECT severity FROM flag WHERE file_id=fc.id AND kind='upscale'),"
        " d.max_abs_dev_pct, d.window_phase_err, d.dip_depth_pct, d.breakdown_dip"
        " FROM file_cache fc"
        " LEFT JOIN lufs_target lt ON lt.file_id=fc.id"
        " LEFT JOIN drift d ON d.file_id=fc.id"
        " LEFT JOIN (SELECT file_id, max(severity) AS flag_sev FROM flag GROUP BY file_id)"
        "   fs ON fs.file_id=fc.id"
        " WHERE (? = '' OR lower(fc.path) LIKE '%' || lower(?) || '%')"
        " ORDER BY " ;
    /* Append the order expression plus a computed flag severity alias. */
    std::string q = sql;
    q += ord;
    q += descending ? " DESC, fc.path ASC" : " ASC, fc.path ASC";

    sqlite3_stmt *st = nullptr;
    if (sqlite3_prepare_v2(g_db, q.c_str(), -1, &st, nullptr) != SQLITE_OK)
        return 0;
    sqlite3_bind_text(st, 1, filter ? filter : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, filter ? filter : "", -1, SQLITE_TRANSIENT);

    while (sqlite3_step(st) == SQLITE_ROW) {
        LibRow r;
        r.id = sqlite3_column_int64(st, 0);
        r.path = col_text(st, 1);
        r.content_hash = col_text(st, 2);
        r.size = sqlite3_column_int64(st, 3);
        r.mtime_ns = sqlite3_column_int64(st, 4);
        r.scanned_at = sqlite3_column_int64(st, 5);
        r.has_decode = sqlite3_column_int(st, 6) != 0;
        r.has_detect = sqlite3_column_int(st, 7) != 0;
        r.has_clip = sqlite3_column_int(st, 8) != 0;
        r.has_loudness = sqlite3_column_int(st, 9) != 0;
        r.has_beats = sqlite3_column_int(st, 10) != 0;
        r.flags = col_text(st, 11);
        r.flag_severity = sqlite3_column_double(st, 12);
        r.has_clip_flag = sqlite3_column_type(st, 26) != SQLITE_NULL;
        r.clip_sev = r.has_clip_flag ? sqlite3_column_double(st, 26) : 0.0;
        r.has_upscale_flag = sqlite3_column_type(st, 27) != SQLITE_NULL;
        r.upscale_sev = r.has_upscale_flag ? sqlite3_column_double(st, 27) : 0.0;
        r.max_abs_dev_pct = sqlite3_column_double(st, 28);
        r.window_phase_err = sqlite3_column_double(st, 29);
        r.dip_depth_pct = sqlite3_column_double(st, 30);
        r.breakdown_dip = sqlite3_column_int(st, 31) != 0;
        r.integrated_lufs = sqlite3_column_double(st, 13);
        r.lra = sqlite3_column_double(st, 14);
        r.true_peak_dbtp = sqlite3_column_double(st, 15);
        r.gain_db = sqlite3_column_double(st, 16);
        r.has_lufs = sqlite3_column_int(st, 17) != 0;
        r.bpm = sqlite3_column_double(st, 18);
        r.drift_bpm_total = sqlite3_column_double(st, 19);
        r.wow_cents = sqlite3_column_double(st, 20);
        r.flutter_cents = sqlite3_column_double(st, 21);
        r.phase_error_beats = sqlite3_column_double(st, 22);
        r.intentional_shifts = sqlite3_column_int(st, 23);
        r.verdict = col_text(st, 24);
        r.has_drift = sqlite3_column_int(st, 25) != 0;
        out->push_back(std::move(r));
    }
    sqlite3_finalize(st);
    return (int)out->size();
}