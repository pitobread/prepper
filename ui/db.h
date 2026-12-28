/* Read-only SQLite access to prepper.db for the GUI. The GUI never writes
 * the cache (that is libprepper's job); it opens the database read-only in
 * WAL mode so a concurrent scan/audit does not block the table. Mirrors
 * cyanbox's library-read conventions. */
#ifndef PREPPER_GUI_DB_H
#define PREPPER_GUI_DB_H

#include <string>
#include <vector>
#include "state.h"

/* Open (or reopen) the database read-only. Returns false on failure, leaving
 * err with a message. Safe to call every frame; cheap when unchanged. */
bool gui_db_open(const char *path, std::string *err);
void gui_db_close(void);

/* Load the library table: one LibRow per file_cache row, left-joined to
 * flag/lufs_target/drift, filtered by `filter` (path substring, case
 * insensitive; empty = all). Sorted by `sort_column` (see LibRow order) and
 * direction. Returns the number of rows loaded into out. */
int gui_db_load_library(const char *filter, int sort_column, bool descending,
                        std::vector<LibRow> *out);

/* Delete a track (and its cached flags/lufs/drift) by file_cache id. */
bool gui_db_remove(int64_t id);

/* The beats backend prepper was built with, for the diagnostics line. */
const char *gui_beats_backend(void);

#endif /* PREPPER_GUI_DB_H */