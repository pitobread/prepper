/* prepper-gui shared state. One GuiState hangs off the app; every screen
 * function takes it. No DSP/STFT/EBU logic lives here — only UI state and
 * cached query results. Mirrors cyanbox's UiState pattern (src/ui/ui_internal.h). */
#ifndef PREPPER_GUI_STATE_H
#define PREPPER_GUI_STATE_H

#include <stdint.h>
#include <stdbool.h>
#include <vector>
#include <string>
#include "imgui.h"

/* One library row, joined from file_cache + flag + lufs_target + drift. */
struct LibRow {
    int64_t id;
    std::string path;
    std::string content_hash;
    int64_t size;
    int64_t mtime_ns;
    int64_t scanned_at;
    /* cache state: which module JSON is present (fresh) */
    bool has_decode, has_detect, has_clip, has_loudness, has_beats;
    /* flags (semicolon-joined kinds) and worst severity */
    std::string flags;
    double flag_severity;
    /* per-kind severities for the info panel */
    double clip_sev;    bool has_clip_flag;
    double upscale_sev; bool has_upscale_flag;
    /* loudness */
    double integrated_lufs, lra, true_peak_dbtp, gain_db;
    bool has_lufs;
    /* drift */
    double bpm, drift_bpm_total, wow_cents, flutter_cents, phase_error_beats;
    int intentional_shifts;
    std::string verdict;
    bool has_drift;
    double max_abs_dev_pct, window_phase_err, dip_depth_pct;
    bool breakdown_dip;
};

enum GuiScreen { SCREEN_LIBRARY = 0, SCREEN_FORENSICS, SCREEN_LOUDNESS, SCREEN_COUNT };

/* A scan/audit job running on a worker thread. */
struct GuiJob {
    bool active = false;
    bool cancel = false;
    std::string root;
    int total = 0;       /* files discovered */
    int done = 0;        /* files completed */
    std::string current; /* file being audited */
    double progress = 0.0;
};

struct GuiState {
    GuiScreen screen = SCREEN_LIBRARY;
    std::string db_path;          /* resolved prepper.db path */
    std::string beats_backend;    /* "stub" or "cyanbox" (diagnostics) */
    bool beats_backend_offline = false;

    /* Library browser */
    std::vector<LibRow> rows;     /* filtered view */
    std::string filter;           /* path substring filter */
    int sort_column = 0;
    bool sort_descending = false;
    int selection = -1;           /* index into rows */
    int64_t sel_id = -1;          /* stable selected file id (survives reload) */
    std::vector<int> multi;       /* Ctrl/Shift-selected row ids for batch ops */
    int anchor = -1;              /* Shift-range anchor row index */
    int ctx_id = -1;              /* row id the open context menu targets */
    bool ctx_open = false;        /* one-shot: open the context menu next frame */
    bool cache_hit = true;        /* indicator for the selected row */
    int category = 0;             /* sidebar filter: 0 All,1 Suspect,2 Clipped,3 Drift,4 LUFS */

    /* Forensics inspector */
    std::string inspect_path;     /* file shown in the waveform view */
    float inspect_zoom = 1.0f;
    std::vector<float> wave;      /* decoded mono samples for the waveform */
    int wave_rate = 0;
    std::string wave_path;        /* which file `wave` belongs to */

    /* Loudness panel controls */
    double target_lufs = -14.0;
    double headroom_db = -1.0;
    bool render_export = false;

    /* Worker */
    GuiJob job;
    std::string scan_root;        /* root the "Scan root" button audits */

    /* Add-files control (no native dialog: paste a path, audit it in). */
    bool show_add = false;
    std::string add_path;         /* path typed into the add-files box */

    /* Status line (bottom bar), cyanbox-style */
    std::string status;

    float scale = 1.0f;           /* PX() multiplier, set each frame */
};

/* Zero-terminated, string-synced InputText (ImGui requires buf_size = len+1).
 * Keeps the std::string in lockstep with the widget buffer. */
inline bool gui_input_text(const char *label, const char *hint,
                           std::string &s, float width = 0.0f)
{
    if (width > 0.0f) ImGui::SetNextItemWidth(width);
    struct Ctx { std::string *s; } c{ &s };
    auto cb = [](ImGuiInputTextCallbackData *d) -> int {
        auto c = (Ctx *)d->UserData;
        c->s->assign(d->Buf, (size_t)d->BufTextLen);
        return 0;
    };
    bool ch = hint
        ? ImGui::InputTextWithHint(label, hint, s.data(), (int)s.size() + 1, 0, cb, &c)
        : ImGui::InputText(label, s.data(), (int)s.size() + 1, 0, cb, &c);
    return ch;
}

#endif /* PREPPER_GUI_STATE_H */