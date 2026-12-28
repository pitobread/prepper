/* Copyright © 2026, Lynne. BSD-2-Clause, see LICENSE.md.
 *
 * prepper — audio forensics, loudness and beat-drift auditing.
 *
 * Shared surface: error convention and version. Every module returns 0 on
 * success and a negative errno on failure (-ENOMEM, -EINVAL, -ENOENT, -EIO),
 * the same convention cyanbox's src/common/common.h uses, so the library
 * drops into cyanbox without a shim. Functions that return a count return
 * >= 0 on success. Nothing allocates global state; a module that needs state
 * owns it in a context struct. Thread safety: each context owns its state and
 * may be used from one thread at a time; the pure functions (pp_*_mono) are
 * reentrant.
 */

#ifndef PREPPER_PREPPER_H
#define PREPPER_PREPPER_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#define PP_VERSION_MAJOR 0
#define PP_VERSION_MINOR 1
#define PP_VERSION_PATCH 0
#define PP_VERSION_STRING "0.1.0"

#define PP_ERROR(e) (-(e))

#define PP_ARRAY_ELEMS(a) (sizeof(a) / sizeof((a)[0]))
#define PP_MIN(a, b) ((a) < (b) ? (a) : (b))
#define PP_MAX(a, b) ((a) > (b) ? (a) : (b))
#define PP_CLAMP(x, lo, hi) PP_MIN(PP_MAX(x, lo), hi)

#define PP_UNUSED __attribute__((unused))
#define PP_PRINTF(fmt, args) __attribute__((format(printf, fmt, args)))

/* The cache key every scan is resumable on: content hash + size + mtime. */
typedef struct PPFileKey {
    const char *path;        /* absolute, normalized */
    const char *hash;        /* content hash (see pp_cache_hash) */
    int64_t     size;        /* bytes */
    int64_t     mtime_ns;    /* st_mtimespec/st_mtim nanoseconds */
} PPFileKey;

#ifdef __cplusplus
}
#endif

#endif /* PREPPER_[A-Z]+_H */
