/* Library / Cache Browser, laid out like cyanbox's browser: a left sidebar of
 * categories, a centre track table with a search box, and a right INFO panel
 * for the selected row. Density and chrome mirror cyanbox (custom rows,
 * alternating background, monospace numerics). */
#include "state.h"
#include "theme.h"
#include "db.h"
#include "worker.h"
#include <imgui.h>
#include <algorithm>
#include <cstdio>
#include <string>

/* Track name: basename without extension (full path stays in the info panel). */
static std::string track_name(const std::string &path)
{
    size_t slash = path.rfind('/');
    std::string base = (slash == std::string::npos) ? path : path.substr(slash + 1);
    size_t dot = base.rfind('.');
    if (dot != std::string::npos && dot > 0) base.erase(dot);
    return base;
}

static const char *fmt_size(int64_t b, char *buf, size_t n)
{
    if (b >= (1 << 20)) snprintf(buf, n, "%.1fM", b / 1048576.0);
    else if (b >= (1 << 10)) snprintf(buf, n, "%.0fK", b / 1024.0);
    else snprintf(buf, n, "%lld", (long long)b);
    return buf;
}

/* Does a row belong to the active sidebar category? */
static bool in_category(const LibRow &r, int cat)
{
    switch (cat) {
    case 1: return r.flag_severity > 0.6;                 /* suspect */
    case 2: return r.flags.find("clip") != std::string::npos;
    case 3: return r.has_drift;
    case 4: return r.has_lufs;
    default: return true;
    }
}

static void sidebar(GuiState *ui)
{
    ImGui::BeginChild("##side", ImVec2(170, 0), false);
    struct { const char *label; int cat; } items[] = {
        { "Collection", 0 }, { "Suspect", 1 }, { "Clipped", 2 },
        { "Drift", 3 }, { "LUFS", 4 },
    };
    for (auto &it : items) {
        bool sel = (ui->category == it.cat);
        int n = 0;
        for (const LibRow &r : ui->rows) if (in_category(r, it.cat)) n++;
        char label[64];
        snprintf(label, sizeof(label), "%s (%d)", it.label, n);
        if (sel) ImGui::PushStyleColor(ImGuiCol_Header, UI_BUTTON_HOT);
        if (ImGui::Selectable(label, sel)) ui->category = it.cat;
        if (sel) ImGui::PopStyleColor();
    }
    ImGui::EndChild();
}

static void infopanel(GuiState *ui)
{
    ImGui::BeginChild("##info", ImVec2(240, 0), false);
    ImGui::PushStyleColor(ImGuiCol_Text, UI_DIM);
    ImGui::TextUnformatted("INFO");
    ImGui::PopStyleColor();
    ImGui::Separator();
    const LibRow *r = (ui->selection >= 0 && ui->selection < (int)ui->rows.size())
                      ? &ui->rows[ui->selection] : nullptr;
    if (!r) { ImGui::TextDisabled("Select a track."); ImGui::EndChild(); return; }
    char sb[32];
    ImGui::TextWrapped("%s", r->path.c_str());
    ImGui::Separator();
    ImGui::Text("Size      %s", fmt_size(r->size, sb, sizeof(sb)));
    if (r->has_lufs) {
        ImGui::Text("Integrated %.2f LUFS", r->integrated_lufs);
        ImGui::Text("LRA       %.1f LU", r->lra);
        ImGui::Text("True peak %.2f dBTP", r->true_peak_dbtp);
        ImGui::Text("Gain      %+.2f dB", r->gain_db);
    } else ImGui::TextDisabled("No loudness cached.");
    if (r->has_drift) {
        ImGui::Text("BPM       %.2f", r->bpm);
        ImGui::Text("Drift     %+.2f BPM", r->drift_bpm_total);
        ImGui::Text("Wow/Flut  %.1f / %.1f c", r->wow_cents, r->flutter_cents);
        ImGui::Text("Verdict   %s", r->verdict.empty() ? "-" : r->verdict.c_str());
        ImGui::Text("Max dev   %.1f%%  win %.2f bt", r->max_abs_dev_pct, r->window_phase_err);
        if (r->breakdown_dip) {
            ImGui::PushStyleColor(ImGuiCol_Text, UI_AMBER);
            ImGui::Text("Breakdown dip %.1f%%", r->dip_depth_pct);
            ImGui::PopStyleColor();
        }
    } else ImGui::TextDisabled("No drift cached.");
    ImGui::Text("Flags     %s", r->flags.empty() ? "-" : r->flags.c_str());
    auto rating_line = [](const char *label, bool has, double sev) {
        if (!has) return;
        ImGui::Text("%-9s", label); ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, ui_sev_color(sev));
        const char *band = sev < 0.70 ? "low" : sev < 0.85 ? "medium" : "high";
        ImGui::Text("%d%% (%s)", (int)(sev * 100.0 + 0.5), band);
        ImGui::PopStyleColor();
    };
    rating_line("Clip", r->has_clip_flag, r->clip_sev);
    rating_line("Upscale", r->has_upscale_flag, r->upscale_sev);
    ImGui::Text("Cache     %s", (r->has_decode || r->has_lufs) ? "hit" : "miss");
    if (ImGui::Button("Remove from library")) {
        gui_db_remove(r->id);
        gui_db_load_library(ui->filter.c_str(), ui->sort_column,
                            ui->sort_descending, &ui->rows);
        ui->selection = -1;
    }
    ImGui::EndChild();
}

void gui_screen_library(GuiState *ui)
{
    /* Live-refresh the table while a scan runs so results appear as files are
     * audited, and once more when the batch finishes. */
    static double next_refresh = 0.0;
    static bool was_running = false;
    static bool loaded = false;
    bool running = gui_worker().running;
    if (!loaded && !running) {
        loaded = true;
        gui_db_load_library(ui->filter.c_str(), ui->sort_column,
                            ui->sort_descending, &ui->rows);
    }
    double now = ImGui::GetTime();
    if (running && now >= next_refresh) {
        next_refresh = now + 0.25;
        gui_db_load_library(ui->filter.c_str(), ui->sort_column,
                            ui->sort_descending, &ui->rows);
    }
    if (was_running && !running) {
        gui_db_load_library(ui->filter.c_str(), ui->sort_column,
                            ui->sort_descending, &ui->rows);
    }
    was_running = running;

    /* Search box across the top of the browser, cyanbox-style. */
    ImGui::SetNextItemWidth(-1);
    gui_input_text("##search", "Search (Ctrl+F)", ui->filter);

    /* Scan / add toolbar. */
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.35f);
    gui_input_text("root##scan", nullptr, ui->scan_root);
    ImGui::SameLine();
    if (ui->job.active) {
        if (ImGui::Button("Cancel")) gui_worker_cancel(ui);
    } else {
        if (ImGui::Button("Scan root")) gui_worker_scan(ui);
    }
    ImGui::SameLine();
    if (ImGui::Button("Add folder...")) {
        std::string dir = gui_browse_dir("Add folder");
        if (!dir.empty()) {
            ui->scan_root = dir;
            gui_worker_scan(ui);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Add files...")) {
        std::string picked = gui_browse_file("Add audio file");
        if (!picked.empty()) {
            gui_add_file(ui, picked);
            gui_db_load_library(ui->filter.c_str(), ui->sort_column,
                                ui->sort_descending, &ui->rows);
        } else {
            ui->show_add = !ui->show_add;
        }
    }
    if (ui->show_add) {
        ImGui::SameLine();
        gui_input_text("path##add", nullptr, ui->add_path, 240);
        ImGui::SameLine();
        if (ImGui::Button("Add")) {
            gui_add_file(ui, ui->add_path);
            ui->show_add = false;
            gui_db_load_library(ui->filter.c_str(), ui->sort_column,
                                ui->sort_descending, &ui->rows);
        }
    }

    /* Leave the bottom strip free for the pinned status bar. */
    float reserve = PX(ui->scale, 24);
    ImGui::BeginChild("##browser", ImVec2(0, ImGui::GetContentRegionAvail().y - reserve), false);
    float bh = ImGui::GetContentRegionAvail().y;
    if (bh <= 0) bh = 400.0f;   /* fallback so the table never collapses */

    /* Keep the table live while a scan inserts rows: refresh periodically
     * and once more when the scan finishes. */
    static bool was_active = false;
    if (ui->job.active != was_active) {
        was_active = ui->job.active;
        if (!ui->job.active)
            gui_db_load_library(ui->filter.c_str(), ui->sort_column,
                                ui->sort_descending, &ui->rows);
    } else if (ui->job.active) {
        static double last = 0.0;
        double now = ImGui::GetTime();
        if (now - last > 0.5) {
            last = now;
            gui_db_load_library(ui->filter.c_str(), ui->sort_column,
                                ui->sort_descending, &ui->rows);
        }
    }

    sidebar(ui);
    ImGui::SameLine();

    infopanel(ui);
    ImGui::SameLine();

    /* Centre table: resizable columns, click a header to sort. */
    ImGui::BeginTable("##libtable", 7,
                      ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg |
                      ImGuiTableFlags_ScrollY | ImGuiTableFlags_NoKeepColumnsVisible |
                      ImGuiTableFlags_NoBordersInBody,
                      ImVec2(0, bh));
    /* header index -> db sort_column (0 path,1 size,2 mtime,3 lufs,4 drift,5 flags) */
    static const int k_sort_map[7] = { 0, 1, 2, 5, 3, 4, -1 };
    ImGui::TableSetupColumn("Track", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_DefaultSort, 0.5f);
    ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 70.0f);
    ImGui::TableSetupColumn("Modified", ImGuiTableColumnFlags_WidthFixed, 90.0f);
    ImGui::TableSetupColumn("Flags", ImGuiTableColumnFlags_WidthFixed, 130.0f);
    ImGui::TableSetupColumn("LUFS", ImGuiTableColumnFlags_WidthFixed, 70.0f);
    ImGui::TableSetupColumn("Drift", ImGuiTableColumnFlags_WidthFixed, 70.0f);
    ImGui::TableSetupColumn("Cache", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort, 60.0f);
    ImGui::TableHeadersRow();

    /* Drive our sort state from the table's sort specs. */
    ImGuiTableSortSpecs *specs = ImGui::TableGetSortSpecs();
    if (specs && specs->SpecsCount > 0 && specs->SpecsDirty) {
        int col = k_sort_map[specs->Specs[0].ColumnIndex];
        if (col >= 0) {
            ui->sort_column = col;
            ui->sort_descending = specs->Specs[0].SortDirection == ImGuiSortDirection_Descending;
            gui_db_load_library(ui->filter.c_str(), ui->sort_column,
                                ui->sort_descending, &ui->rows);
        }
        specs->SpecsDirty = false;
    }

    for (int i = 0; i < (int)ui->rows.size(); ++i) {
        const LibRow &r = ui->rows[i];
        if (!in_category(r, ui->category)) continue;
        bool sel = (r.id == ui->sel_id);
        bool in_multi = false;
        for (int m : ui->multi) if (m == r.id) { in_multi = true; break; }
        ImGui::TableNextRow();
        if (sel || in_multi)
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(ImGuiCol_Header));
        ImGui::TableSetColumnIndex(0);
        ImGui::PushID(i);
        std::string name = track_name(r.path);
        if (ImGui::Selectable(name.c_str(), sel || in_multi)) {
            const ImGuiIO &io = ImGui::GetIO();
            ui->inspect_path = r.path;
            ui->sel_id = r.id;
            ui->cache_hit = r.has_decode || r.has_lufs || r.has_drift;
            if (io.KeyCtrl) {
                auto it = std::find(ui->multi.begin(), ui->multi.end(), r.id);
                if (it != ui->multi.end()) ui->multi.erase(it);
                else ui->multi.push_back(r.id);
                ui->selection = i;
            } else if (io.KeyShift) {
                int a = ui->anchor >= 0 ? ui->anchor : i;
                ui->multi.clear();
                for (int k = std::min(a, i); k <= std::max(a, i); k++)
                    if (k >= 0 && k < (int)ui->rows.size())
                        ui->multi.push_back(ui->rows[k].id);
                ui->selection = i;
            } else {
                ui->multi.clear();
                ui->selection = i;
                ui->anchor = i;
            }
        }
        ImVec2 row_min = ImGui::GetItemRectMin(), row_max = ImGui::GetItemRectMax();
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            ImVec2 m = ImGui::GetMousePos();
            if (m.y >= row_min.y && m.y < row_max.y) {
                ui->selection = i;
                ui->ctx_id = r.id;
                ui->ctx_open = true;
            }
        }
        ImGui::TableSetColumnIndex(1);
        char sb[32]; ImGui::TextUnformatted(fmt_size(r.size, sb, sizeof(sb)));
        ImGui::TableSetColumnIndex(2);
        char mb[32]; snprintf(mb, sizeof(mb), "%lld", (long long)(r.mtime_ns / 1000000000));
        ImGui::TextUnformatted(mb);
        ImGui::TableSetColumnIndex(3);
        if (r.flags.empty()) {
            ImGui::TextUnformatted("-");
        } else {
            /* Each flag token in its own band colour. */
            bool first = true;
            size_t pos = 0;
            while (pos <= r.flags.size()) {
                size_t sc = r.flags.find(',', pos);
                std::string tok = r.flags.substr(pos, sc == std::string::npos ? std::string::npos : sc - pos);
                /* trim whitespace around the token */
                size_t b = tok.find_first_not_of(" \t");
                size_t e = tok.find_last_not_of(" \t");
                tok = (b == std::string::npos) ? "" : tok.substr(b, e - b + 1);
                if (!tok.empty()) {
                    ImU32 c = UI_DIM;
                    if (tok == "clip") c = ui_sev_color(r.clip_sev);
                    else if (tok == "upscale") c = ui_sev_color(r.upscale_sev);
                    else if (tok == "hot") c = UI_PLAY;   /* limited, not clipped */
                    if (!first) ImGui::SameLine(0, 6);
                    ImGui::PushStyleColor(ImGuiCol_Text, c);
                    ImGui::TextUnformatted(tok.c_str());
                    ImGui::PopStyleColor();
                    first = false;
                }
                if (sc == std::string::npos) break;
                pos = sc + 1;
            }
        }
        ImGui::TableSetColumnIndex(4);
        char lb[32];
        if (r.has_lufs) snprintf(lb, sizeof(lb), "%+.1f", r.gain_db);
        else snprintf(lb, sizeof(lb), "-");
        ImGui::TextUnformatted(lb);
        ImGui::TableSetColumnIndex(5);
        char db[48];
        if (r.has_drift) snprintf(db, sizeof(db), "%+.1f", r.drift_bpm_total);
        else snprintf(db, sizeof(db), "-");
        ImGui::TextUnformatted(db);
        ImGui::TableSetColumnIndex(6);
        ImGui::PushStyleColor(ImGuiCol_Text, ui->cache_hit && sel ? UI_PLAY : UI_FAINT);
        ImGui::TextUnformatted((r.has_decode || r.has_lufs) ? "hit" : "miss");
        ImGui::PopStyleColor();
        ImGui::PopID();
    }
    ImGui::EndTable();

    /* Right-click a row for its context menu. */
    if (ui->ctx_open) { ui->ctx_open = false; ImGui::OpenPopup("remove_track"); }
    if (ImGui::BeginPopup("remove_track")) {
        /* Rescan the multi-selection, or the right-clicked row if none. */
        std::vector<int> ids = ui->multi;
        if (ids.empty() && ui->ctx_id >= 0) ids.push_back(ui->ctx_id);
        char label[64];
        snprintf(label, sizeof(label), "Rescan %d selected", (int)ids.size());
        if (ImGui::MenuItem(label)) {
            std::vector<std::string> paths;
            for (int id : ids)
                for (const LibRow &r : ui->rows)
                    if (r.id == id) paths.push_back(r.path);
            gui_worker_rescan(ui, paths);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Remove from library")) {
            std::vector<int64_t> ids;
            for (int id : ui->multi) ids.push_back(id);
            if (ids.empty() && ui->ctx_id >= 0) ids.push_back(ui->ctx_id);
            for (int64_t id : ids) gui_db_remove(id);
            gui_db_load_library(ui->filter.c_str(), ui->sort_column,
                                ui->sort_descending, &ui->rows);
            ui->selection = -1;
            ui->multi.clear();
        }
        ImGui::EndPopup();
    }

    /* Delete key removes the selected track. */
    if (ImGui::IsKeyPressed(ImGuiKey_Delete) && ui->selection >= 0 &&
        ui->selection < (int)ui->rows.size()) {
        gui_db_remove(ui->rows[ui->selection].id);
        gui_db_load_library(ui->filter.c_str(), ui->sort_column,
                            ui->sort_descending, &ui->rows);
        ui->selection = -1;
    }

    ImGui::EndChild();
}
