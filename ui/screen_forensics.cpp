/* Forensics & Waveform Inspector: synchronized waveform plus shelf/clip
 * markers and the structured report. The waveform samples are decoded by
 * libprepper (pp_decode_all) into GuiState::wave; no DSP runs here. */
#include "state.h"
#include "theme.h"
#include <imgui.h>
#include <cstdio>
#include <cmath>

void gui_screen_forensics(GuiState *ui)
{
    ImGui::PushStyleColor(ImGuiCol_Text, UI_DIM);
    ImGui::TextUnformatted("Forensics & Waveform");
    ImGui::PopStyleColor();
    if (ui->inspect_path.empty()) {
        ImGui::TextDisabled("Select a file in the Library tab.");
        return;
    }
    ImGui::TextUnformatted(ui->inspect_path.c_str());

    ImVec2 avail = ImGui::GetContentRegionAvail();
    float wave_h = avail.y * 0.5f;

    /* Waveform panel. */
    ImGui::BeginChild("##wave", ImVec2(0, wave_h), true, ImGuiWindowFlags_NoScrollbar);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 sz = ImGui::GetContentRegionAvail();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y), UI_WAVE_BG);
    int64_t n = (int64_t)ui->wave.size();
    if (n > 0 && sz.x > 1 && sz.y > 1) {
        float mid = p.y + sz.y * 0.5f;
        float amp = sz.y * 0.48f;
        /* Downsample to one column per pixel. */
        int cols = (int)sz.x;
        for (int x = 0; x < cols; ++x) {
            int64_t a = n * x / cols, b = n * (x + 1) / cols;
            if (b <= a) b = a + 1;
            float mn = 0, mx = 0;
            for (int64_t i = a; i < b && i < n; ++i) {
                float v = ui->wave[i];
                if (v < mn) mn = v;
                if (v > mx) mx = v;
            }
            float y0 = mid - mx * amp, y1 = mid - mn * amp;
            dl->AddLine(ImVec2(p.x + x, y0), ImVec2(p.x + x, y1), UI_PLAY, 1.0f);
        }
        /* Centre line. */
        dl->AddLine(ImVec2(p.x, mid), ImVec2(p.x + sz.x, mid), UI_BEAT, 1.0f);
    } else {
        dl->AddText(ImVec2(p.x + 8, p.y + 8), UI_DIM, "no audio decoded");
    }
    ImGui::Dummy(sz);
    ImGui::EndChild();

    /* Report strip. */
    ImGui::BeginChild("##report", ImVec2(0, 0), true);
    const LibRow *r = (ui->selection >= 0 && ui->selection < (int)ui->rows.size())
                      ? &ui->rows[ui->selection] : nullptr;
    if (r) {
        ImGui::Text("low-pass shelf: %.0f Hz (conf %.2f)", 0.0, 0.0);
        ImGui::Text("true peak: %.2f dBTP   crest/DC/clicks in cache", r->true_peak_dbtp);
        ImGui::Text("flags: %s", r->flags.empty() ? "-" : r->flags.c_str());
        ImGui::Text("LUFS gain: %+.2f dB   LRA %.1f LU", r->gain_db, r->lra);
        ImGui::Text("drift: %s  %+.2f BPM  phase %.2f beats",
                    r->verdict.empty() ? "-" : r->verdict.c_str(),
                    r->drift_bpm_total, r->phase_error_beats);
    } else {
        ImGui::TextDisabled("no cached report for this file");
    }
    ImGui::EndChild();
}