/* Loudness & Drift Panel: integrated LUFS / LRA / true-peak readout, target
 * and headroom controls, the non-destructive/export action, and a wow-vs-
 * flutter bar chart from the cached drift metrics. */
#include "state.h"
#include "theme.h"
#include "prepper/prepper.h"
#include <imgui.h>
#include <cstdio>

static void bar(ImDrawList *dl, ImVec2 p, ImVec2 sz, float frac, ImU32 col)
{
    dl->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y), UI_PANEL);
    dl->AddRectFilled(p, ImVec2(p.x + sz.x * frac, p.y + sz.y), col);
    dl->AddRect(p, ImVec2(p.x + sz.x, p.y + sz.y), UI_FAINT);
}

void gui_screen_loudness(GuiState *ui)
{
    ImGui::PushStyleColor(ImGuiCol_Text, UI_DIM);
    ImGui::TextUnformatted("Loudness & Drift");
    ImGui::PopStyleColor();

    const LibRow *r = (ui->selection >= 0 && ui->selection < (int)ui->rows.size())
                      ? &ui->rows[ui->selection] : nullptr;

    ImGui::BeginGroup();
    if (r && r->has_lufs) {
        ImGui::Text("Integrated:  %.2f LUFS", r->integrated_lufs);
        ImGui::Text("LRA:         %.1f LU", r->lra);
        ImGui::Text("True peak:   %.2f dBTP", r->true_peak_dbtp);
        ImGui::Text("Gain (non-destructive): %+.2f dB", r->gain_db);
    } else {
        ImGui::TextDisabled("No loudness cached for the selected file.");
    }
    ImGui::EndGroup();

    ImGui::SameLine();
    ImGui::BeginGroup();
    double tmin = -23.0, tmax = -9.0, hmin = -3.0, hmax = 0.0;
    ImGui::SetNextItemWidth(160);
    ImGui::SliderScalar("Target LUFS", ImGuiDataType_Double, &ui->target_lufs,
                        &tmin, &tmax, "%.1f");
    ImGui::SetNextItemWidth(160);
    ImGui::SliderScalar("Headroom dBTP", ImGuiDataType_Double, &ui->headroom_db,
                        &hmin, &hmax, "%.1f");
    ImGui::Checkbox("Render export", &ui->render_export);
    if (ImGui::Button("Apply gain / export")) {
        ui->status = ui->render_export ? "export queued" : "gain stored";
    }
    ImGui::EndGroup();

    /* Wow vs flutter chart. */
    ImGui::Spacing();
    ImGui::TextUnformatted("Wow vs flutter (cents)");
    ImVec2 sz(ImGui::GetContentRegionAvail().x, 90);
    ImGui::InvisibleButton("##chart", sz);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float wow = r ? r->wow_cents : 0.0f;
    float flut = r ? r->flutter_cents : 0.0f;
    float maxc = 30.0f;
    bar(dl, ImVec2(p.x, p.y + 8), ImVec2(sz.x * 0.5f - 8, 24),
        PP_CLAMP(wow / maxc, 0, 1), UI_DECK_A);
    bar(dl, ImVec2(p.x + sz.x * 0.5f + 8, p.y + 8), ImVec2(sz.x * 0.5f - 8, 24),
        PP_CLAMP(flut / maxc, 0, 1), UI_DECK_B);
    char lbl[64];
    snprintf(lbl, sizeof(lbl), "wow %.1f c", wow);
    dl->AddText(ImVec2(p.x + 4, p.y + 12), UI_TEXT, lbl);
    snprintf(lbl, sizeof(lbl), "flutter %.1f c", flut);
    dl->AddText(ImVec2(p.x + sz.x * 0.5f + 12, p.y + 12), UI_TEXT, lbl);
    if (r && r->has_drift) {
        snprintf(lbl, sizeof(lbl), "verdict %s  drift %+.2f BPM  shifts %d",
                 r->verdict.c_str(), r->drift_bpm_total, r->intentional_shifts);
        dl->AddText(ImVec2(p.x, p.y + 44), UI_DIM, lbl);
    }
}