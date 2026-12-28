/* Library / Cache Browser: the filterable table backed by file_cache +
 * flag + lufs_target + drift. Density and chrome mirror cyanbox's browser
 * (custom-drawn rows, alternating background, monospace numerics). */
#include "state.h"
#include "theme.h"
#include "db.h"
#include "worker.h"
#include <imgui.h>
#include <cstdio>
#include <string>

static const char *fmt_size(int64_t b, char *buf, size_t n)
{
    if (b >= (1 << 20)) snprintf(buf, n, "%.1fM", b / 1048576.0);
    else if (b >= (1 << 10)) snprintf(buf, n, "%.0fK", b / 1024.0);
    else snprintf(buf, n, "%lld", (long long)b);
    return buf;
}

void gui_screen_library(GuiState *ui)
{
    ImGui::PushStyleColor(ImGuiCol_Text, UI_DIM);
    ImGui::TextUnformatted("Library / Cache");
    ImGui::PopStyleColor();

    /* Filter box + scan controls, cyanbox toolbar density. */
    bool filter_changed = gui_input_text("##filter", "filter path...",
                                         ui->filter,
                                         ImGui::GetContentRegionAvail().x * 0.4f);
    ImGui::SameLine();
    gui_input_text("root##scan", nullptr, ui->scan_root,
                   ImGui::GetContentRegionAvail().x * 0.3f);
    ImGui::SameLine();
    if (ui->job.active) {
        if (ImGui::Button("Cancel")) gui_worker_cancel(ui);
        ImGui::SameLine();
        char prog[64];
        snprintf(prog, sizeof(prog), "%d/%d", ui->job.done, ui->job.total);
        ImGui::TextUnformatted(prog);
        ImGui::SameLine();
        ImGui::ProgressBar(ui->job.progress, ImVec2(120, 0), ui->job.current.c_str());
    } else {
        if (ImGui::Button("Scan root")) gui_worker_scan(ui);
    }
    ImGui::SameLine();
    if (ImGui::Button("Add files...")) {
        std::string picked = gui_browse_file("Add audio file");
        if (!picked.empty()) {
            gui_add_file(ui, picked);
            gui_db_load_library(ui->filter.c_str(), ui->sort_column,
                                ui->sort_descending, &ui->rows);
        } else {
            ui->show_add = !ui->show_add;   /* no native picker: inline box */
        }
    }
    (void)filter_changed;

    /* Add-files row: paste a path and audit it into the cache. */
    if (ui->show_add) {
        gui_input_text("path##add", nullptr, ui->add_path,
                       ImGui::GetContentRegionAvail().x * 0.6f);
        ImGui::SameLine();
        if (ImGui::Button("Add")) {
            gui_add_file(ui, ui->add_path);
            ui->show_add = false;
            gui_db_load_library(ui->filter.c_str(), ui->sort_column,
                                ui->sort_descending, &ui->rows);
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ui->show_add = false;
    }

    ImGui::BeginChild("##libtable", ImVec2(0, 0), true,
                      ImGuiWindowFlags_NoScrollbar);
    ImGui::Columns(7, "libcols", false);
    ImGui::TextDisabled("%s", "Path"); ImGui::NextColumn();
    ImGui::TextDisabled("%s", "Size"); ImGui::NextColumn();
    ImGui::TextDisabled("%s", "Modified"); ImGui::NextColumn();
    ImGui::TextDisabled("%s", "Flags"); ImGui::NextColumn();
    ImGui::TextDisabled("%s", "LUFS"); ImGui::NextColumn();
    ImGui::TextDisabled("%s", "Drift"); ImGui::NextColumn();
    ImGui::TextDisabled("%s", "Cache"); ImGui::NextColumn();
    ImGui::Separator();

    for (int i = 0; i < (int)ui->rows.size(); ++i) {
        const LibRow &r = ui->rows[i];
        bool sel = (i == ui->selection);
        ImGui::PushID(i);
        if (ImGui::Selectable("##row", sel,
                              ImGuiSelectableFlags_SpanAllColumns,
                              ImVec2(0, ImGui::GetTextLineHeightWithSpacing() + 4))) {
            ui->selection = i;
            ui->inspect_path = r.path;
            ui->cache_hit = r.has_decode || r.has_lufs || r.has_drift;
        }
        ImGui::TextUnformatted(r.path.c_str()); ImGui::NextColumn();
        char sb[32]; ImGui::TextUnformatted(fmt_size(r.size, sb, sizeof(sb))); ImGui::NextColumn();
        char mb[32]; snprintf(mb, sizeof(mb), "%lld", (long long)(r.mtime_ns / 1000000000));
        ImGui::TextUnformatted(mb); ImGui::NextColumn();
        /* Flags column: colour by severity. */
        ImU32 fc = r.flags.empty() ? UI_FAINT
                 : (r.flag_severity > 0.6 ? UI_RED : UI_ACCENT);
        ImGui::PushStyleColor(ImGuiCol_Text, fc);
        ImGui::TextUnformatted(r.flags.empty() ? "-" : r.flags.c_str());
        ImGui::PopStyleColor(); ImGui::NextColumn();
        char lb[32];
        if (r.has_lufs) snprintf(lb, sizeof(lb), "%+.1f dB", r.gain_db);
        else snprintf(lb, sizeof(lb), "-");
        ImGui::TextUnformatted(lb); ImGui::NextColumn();
        char db[48];
        if (r.has_drift) snprintf(db, sizeof(db), "%s %+.1f", r.verdict.c_str(), r.drift_bpm_total);
        else snprintf(db, sizeof(db), "-");
        ImGui::TextUnformatted(db); ImGui::NextColumn();
        ImGui::PushStyleColor(ImGuiCol_Text, ui->cache_hit && i == ui->selection ? UI_PLAY : UI_FAINT);
        ImGui::TextUnformatted((r.has_decode || r.has_lufs) ? "hit" : "miss");
        ImGui::PopStyleColor(); ImGui::NextColumn();
        ImGui::PopID();
    }
    ImGui::Columns(1);
    ImGui::EndChild();
}