/* SQLite cache: resumable scan results keyed on content hash + size + mtime.
 *
 * One global database (default ~/.local/share/prepper/prepper.db). Each
 * scanned file is one row in file_cache; per-module results are stored as
 * JSON blobs (decode/detect/clip/loudness/beats) so a re-scan skips any
 * module whose key is unchanged. Queryable flags live in the flag table,
 * LUFS targets in lufs_target, drift metrics in drift. Schema is versioned
 * by PRAGMA user_version and migrated on open.
 */

#ifndef PREPPER_CACHE_H
#define PREPPER_CACHE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "prepper/prepper.h"
#include "prepper/loudness.h"
#include "prepper/beats.h"

typedef struct PPCache PPCache;

/* Default global database path (~/.local/share/prepper/prepper.db). The
 * returned pointer is owned by the library and valid until process exit. */
const char *pp_cache_default_path(void);

/* Content hash of a file for the cache key: SHA-256 over the whole file is
 * exact but slow on large libraries; the default hashes the first 4 MiB,
 * the last 4 MiB and the size, which is enough to detect any edit and keeps
 * batch scans fast. hash_out must be at least 65 bytes. */
int pp_cache_hash(const char *path, char *hash_out);

int  pp_cache_open(PPCache **c, const char *path); /* path NULL = default */
void pp_cache_close(PPCache **c);

/* The cached per-module JSON for a file, or NULL when absent/stale. Each
 * out pointer is malloc'd (caller frees) or set to NULL. Any of the five
 * may be passed NULL to skip it. Returns 0 when at least one module was
 * found fresh, -ENOENT when nothing matched the key. */
int pp_cache_lookup(PPCache *c, const PPFileKey *key,
                    char **decode_json, char **detect_json, char **clip_json,
                    char **loudness_json, char **beats_json);

/* Store one module's JSON for a file, inserting or replacing the row. */
int pp_cache_store(PPCache *c, const PPFileKey *key, const char *module, const char *json);

/* Record a queryable flag (kind, severity 0..1, evidence JSON). */
int pp_cache_flag(PPCache *c, const PPFileKey *key, const char *kind,
                  double severity, const char *evidence_json);

/* Remove a queryable flag for a file (used when a re-audit no longer flags). */
int pp_cache_flag_clear(PPCache *c, const PPFileKey *key, const char *kind);

/* Record LUFS targets and drift metrics for a file. */
int pp_cache_lufs(PPCache *c, const PPFileKey *key, const PPLoudnessResult *l,
                  const char *rendered_path);
int pp_cache_drift(PPCache *c, const PPFileKey *key, const PPDriftResult *d);

#ifdef __cplusplus
}
#endif

#endif /* PREPPER_[A-Z]+_H */
