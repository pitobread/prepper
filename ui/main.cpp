/* prepper-gui entry point: SDL3 borderless window + Vulkan + ImGui, mirroring
 * cyanbox's chrome (custom titlebar with minimize/maximize/close drawn on the
 * draw list) and its dark theme. Screens: Library, Forensics, Loudness. */
#include <SDL3/SDL.h>
#include <imgui.h>
#include "imgui_impl_sdl3.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
/* ffmpeg's log.h isn't extern "C"-guarded; declare the setter directly so the
 * C++ build links against the C symbol. AV_LOG_FATAL = 8. */
extern "C" void av_log_set_level(int);

#include "prepper/decode.h"
#include "theme.h"
#include "state.h"
#include "db.h"
#include "worker.h"
#include "player.h"
#include "renderer.h"

void gui_screen_library(GuiState *ui);
void gui_screen_forensics(GuiState *ui);
void gui_screen_loudness(GuiState *ui);

static GuiState g_ui;
static GuiRenderer g_ren;
static GuiPlayer g_player;
static bool g_quit = false;
static int g_w = 1280, g_h = 800;

/* cyanbox's window_control: an invisible button whose face the draw list
 * draws (line, frame, two frames, cross). face 0 minimize, 1 maximize,
 * 2 restore, 3 exit. */
static bool window_control(const char *id, int face)
{
    float bw = PX(g_ui.scale, 34);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 sz(bw, ImGui::GetFrameHeight());
    bool clicked = ImGui::InvisibleButton(id, sz);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
    if (hot)
        dl->AddRectFilled(p, ImVec2(p.x + bw, p.y + sz.y),
                          ImGui::GetColorU32(ImGuiCol_FrameBgHovered));
    float pad = PX(g_ui.scale, 7);
    ImVec2 a(p.x + pad, p.y + pad), b(p.x + bw - pad, p.y + sz.y - pad);
    ImU32 col = hot ? ImGui::GetColorU32(ImGuiCol_Text)
                    : ImGui::GetColorU32(ImGuiCol_Text, 0.75f);
    float wt = PX(g_ui.scale, 1.5f);
    switch (face) {
    case 0: dl->AddLine(ImVec2(a.x, b.y), ImVec2(b.x, b.y), col, wt); break;
    case 1: dl->AddRect(a, b, col, 0.0f, wt, 0); break;
    case 2:
        dl->AddRect(ImVec2(a.x + PX(g_ui.scale, 3), a.y), ImVec2(b.x, b.y - PX(g_ui.scale, 3)), col, 0.0f, wt, 0);
        dl->AddRect(a, ImVec2(b.x - PX(g_ui.scale, 3), b.y), col, 0.0f, wt, 0);
        break;
    default:
        dl->AddLine(a, b, col, wt);
        dl->AddLine(ImVec2(b.x, a.y), ImVec2(a.x, b.y), col, wt);
        break;
    }
    return clicked;
}

static void apply_theme()
{
    ImGuiStyle &s = ImGui::GetStyle();
    s.WindowPadding = ImVec2(PX(g_ui.scale, 8), PX(g_ui.scale, 8));
    s.FramePadding = ImVec2(PX(g_ui.scale, 6), PX(g_ui.scale, 3));
    s.ItemSpacing = ImVec2(PX(g_ui.scale, 6), PX(g_ui.scale, 4));
    s.ScrollbarSize = PX(g_ui.scale, 12);
    s.GrabMinSize = PX(g_ui.scale, 10);
    ImVec4 *c = s.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.07f, 0.07f, 0.07f, 1.0f);
    c[ImGuiCol_ChildBg] = ImVec4(0.118f, 0.118f, 0.118f, 1.0f);
    c[ImGuiCol_PopupBg] = ImVec4(0.118f, 0.118f, 0.118f, 1.0f);
    c[ImGuiCol_Border] = ImVec4(0.2f, 0.2f, 0.2f, 1.0f);
    c[ImGuiCol_FrameBg] = ImVec4(0.169f, 0.169f, 0.169f, 1.0f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.227f, 0.227f, 0.227f, 1.0f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.29f, 0.29f, 0.29f, 1.0f);
    c[ImGuiCol_TitleBg] = ImVec4(0.07f, 0.07f, 0.07f, 1.0f);
    c[ImGuiCol_TitleBgActive] = ImVec4(0.07f, 0.07f, 0.07f, 1.0f);
    c[ImGuiCol_CheckMark] = ImVec4(1.0f, 0.549f, 0.0f, 1.0f);
    c[ImGuiCol_SliderGrab] = ImVec4(1.0f, 0.549f, 0.0f, 1.0f);
    c[ImGuiCol_SliderGrabActive] = ImVec4(1.0f, 0.6f, 0.1f, 1.0f);
    c[ImGuiCol_Button] = ImVec4(0.169f, 0.169f, 0.169f, 1.0f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.227f, 0.227f, 0.227f, 1.0f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.29f, 0.29f, 0.29f, 1.0f);
    c[ImGuiCol_Header] = ImVec4(0.227f, 0.227f, 0.227f, 1.0f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.29f, 0.29f, 0.29f, 1.0f);
    c[ImGuiCol_HeaderActive] = ImVec4(0.35f, 0.35f, 0.35f, 1.0f);
    c[ImGuiCol_Separator] = ImVec4(0.2f, 0.2f, 0.2f, 1.0f);
    c[ImGuiCol_Text] = ImVec4(0.902f, 0.902f, 0.902f, 1.0f);
    c[ImGuiCol_TextDisabled] = ImVec4(0.533f, 0.533f, 0.533f, 1.0f);
    c[ImGuiCol_TableHeaderBg] = ImVec4(0.118f, 0.118f, 0.118f, 1.0f);
    c[ImGuiCol_TableBorderStrong] = ImVec4(0.2f, 0.2f, 0.2f, 1.0f);
    c[ImGuiCol_TableRowBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_TableRowBgAlt] = ImVec4(1.0f, 1.0f, 1.0f, 0.02f);
}

/* Decode the selected file's waveform once (libprepper, not UI DSP). */
static void ensure_waveform()
{
    if (g_ui.inspect_path == g_ui.wave_path && !g_ui.wave.empty()) return;
    g_ui.wave.clear();
    g_ui.wave_path = g_ui.inspect_path;
    g_ui.wave_rate = 0;
    /* Only decode regular files; skip directories and huge files. */
    struct stat st;
    if (stat(g_ui.inspect_path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return;
    if (st.st_size > (int64_t)512 * 1024 * 1024) return;
    int rate = 0;
    float *mono = nullptr;
    int64_t n = 0;
    if (pp_decode_all(g_ui.inspect_path.c_str(), &mono, &n, &rate) == 0 && mono && n > 0) {
        g_ui.wave.assign(mono, mono + n);
        g_ui.wave_rate = rate;
    }
    free(mono);
}

static void titlebar()
{
    float h = PX(g_ui.scale, 28);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + ImGui::GetContentRegionAvail().x, p.y + h), UI_PANEL);
    dl->AddText(ImVec2(p.x + PX(g_ui.scale, 10), p.y + PX(g_ui.scale, 6)),
                UI_DIM, "prepper");
    ImGui::SetCursorScreenPos(ImVec2(p.x + ImGui::GetContentRegionAvail().x - PX(g_ui.scale, 34) * 3, p.y));
    if (window_control("##win_min", 0)) SDL_MinimizeWindow(g_ren.window);
    ImGui::SameLine();
    bool maxed = (SDL_GetWindowFlags(g_ren.window) & SDL_WINDOW_MAXIMIZED) != 0;
    if (window_control("##win_max", maxed ? 2 : 1)) {
        if (maxed) SDL_RestoreWindow(g_ren.window);
        else SDL_MaximizeWindow(g_ren.window);
    }
    ImGui::SameLine();
    if (window_control("##win_close", 3)) g_quit = true;
    ImGui::Dummy(ImVec2(0, h));
}

/* cyanbox-style deck strip: loaded track, readouts, transport, position. */
static void deck()
{
    float h = PX(g_ui.scale, 64);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + ImGui::GetContentRegionAvail().x, p.y + h), UI_PANEL);

    /* Resolve the deck track by stable id so a live reload that inserts rows
     * above doesn't shift the selection onto another track. */
    const LibRow *r = nullptr;
    for (const LibRow &row : g_ui.rows)
        if (row.id == g_ui.sel_id) { r = &row; break; }
    /* The deck follows the selection: load a newly selected track so the
     * strip never stays stuck on the previously played file. */
    if (r && r->path != g_player.path)
        gui_player_load(&g_player, r->path.c_str());
    float x = p.x + PX(g_ui.scale, 12);
    /* Disc icon. */
    ImVec2 c(p.x + PX(g_ui.scale, 34), p.y + h * 0.5f);
    dl->AddCircle(c, PX(g_ui.scale, 16), UI_FAINT, 0, 2.0f);
    dl->AddCircleFilled(c, PX(g_ui.scale, 4), UI_ACCENT);

    x = p.x + PX(g_ui.scale, 60);
    if (!g_player.path.empty()) {
        dl->AddText(ImVec2(x, p.y + PX(g_ui.scale, 10)), UI_TEXT, g_player.path.c_str());
        char sub[128];
        snprintf(sub, sizeof(sub), "%.1fs  @ %d Hz", g_player.pos, g_player.rate);
        dl->AddText(ImVec2(x, p.y + PX(g_ui.scale, 34)), UI_DIM, sub);
    } else if (r) {
        dl->AddText(ImVec2(x, p.y + PX(g_ui.scale, 10)), UI_TEXT, r->path.c_str());
        dl->AddText(ImVec2(x, p.y + PX(g_ui.scale, 34)), UI_DIM, "double-click or press Play");
    } else {
        dl->AddText(ImVec2(x, p.y + PX(g_ui.scale, 10)), UI_DIM, "No track loaded");
        dl->AddText(ImVec2(x, p.y + PX(g_ui.scale, 34)), UI_FAINT,
                    "Scan a root or add files to populate the browser");
    }

    /* Right-hand readouts: LUFS / BPM / peak / drift. */
    float rx = p.x + ImGui::GetContentRegionAvail().x - PX(g_ui.scale, 300);
    struct { const char *k; char v[32]; } ro[4];
    snprintf(ro[0].v, sizeof(ro[0].v), r && r->has_lufs ? "%.1f" : "-", r && r->has_lufs ? r->integrated_lufs : 0.0);
    snprintf(ro[1].v, sizeof(ro[1].v), r && r->has_drift ? "%.1f" : "-", r && r->has_drift ? r->bpm : 0.0);
    snprintf(ro[2].v, sizeof(ro[2].v), r && r->has_lufs ? "%.1f" : "-", r && r->has_lufs ? r->true_peak_dbtp : 0.0);
    snprintf(ro[3].v, sizeof(ro[3].v), r && r->has_drift ? "%+.1f" : "-", r && r->has_drift ? r->drift_bpm_total : 0.0);
    const char *keys[4] = { "LUFS", "BPM", "PEAK", "DRIFT" };
    for (int i = 0; i < 4; i++) {
        float kx = rx + PX(g_ui.scale, 70) * i;
        dl->AddText(ImVec2(kx, p.y + PX(g_ui.scale, 10)), UI_FAINT, keys[i]);
        dl->AddText(ImVec2(kx, p.y + PX(g_ui.scale, 30)), UI_TEXT, ro[i].v);
    }

    /* Transport buttons. */
    float bw = PX(g_ui.scale, 60);
    ImGui::SetCursorScreenPos(ImVec2(p.x + ImGui::GetContentRegionAvail().x - bw - PX(g_ui.scale, 12), p.y + PX(g_ui.scale, 20)));
    if (ImGui::Button(g_player.playing ? "Stop" : "Play", ImVec2(bw, 0))) {
        if (g_player.path.empty() && r) gui_player_load(&g_player, r->path.c_str());
        gui_player_toggle(&g_player);
    }
    ImGui::Dummy(ImVec2(0, h));
}

static void statusbar()
{
    float h = PX(g_ui.scale, 22);
    /* Pin to the bottom of the main window, not after the screen content. */
    float wy = ImGui::GetMainViewport()->Size.y;
    ImGui::SetCursorScreenPos(ImVec2(0, wy - h));
    ImVec2 p = ImGui::GetCursorScreenPos();
    float W = ImGui::GetContentRegionAvail().x;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + W, p.y + h), UI_PANEL);
    float ty = p.y + (h - ImGui::GetTextLineHeight()) * 0.5f;

    /* Right side: db + beats backend diagnostics. */
    char right[160];
    snprintf(right, sizeof(right), "db %s  |  beats %s%s",
             g_ui.db_path.c_str(), g_ui.beats_backend.c_str(),
             g_ui.beats_backend_offline ? " (offline)" : "");
    float rw = ImGui::CalcTextSize(right).x;
    dl->AddText(ImVec2(p.x + W - rw - PX(g_ui.scale, 8), ty), UI_FAINT, right);

    /* Left side: the running task with a progress bar, or the last message. */
    if (g_ui.job.active) {
        char buf[256];
        snprintf(buf, sizeof(buf), "scanning  %d/%d  %s",
                 g_ui.job.done, g_ui.job.total, g_ui.job.current.c_str());
        dl->AddText(ImVec2(p.x + PX(g_ui.scale, 8), ty), UI_TEXT, buf);
        /* Progress bar along the bottom edge of the status strip. */
        float bw = W * (float)g_ui.job.progress;
        dl->AddRectFilled(ImVec2(p.x, p.y + h - 2), ImVec2(p.x + bw, p.y + h), UI_ACCENT);
    } else if (!g_ui.status.empty()) {
        dl->AddText(ImVec2(p.x + PX(g_ui.scale, 8), ty), UI_DIM, g_ui.status.c_str());
    }
    /* Satisfy ImGui's SetCursorScreenPos boundary check. */
    ImGui::Dummy(ImVec2(0, h));
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    /* Silence the ffmpeg decoder's per-file stderr spam during scans. */
    av_log_set_level(8); /* AV_LOG_FATAL */
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("prepper", g_w, g_h,
                                       SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN |
                                       SDL_WINDOW_RESIZABLE);
    if (!win) { fprintf(stderr, "window: %s\n", SDL_GetError()); return 1; }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    if (!gui_renderer_create(&g_ren, win, "prepper")) {
        fprintf(stderr, "renderer create failed\n");
        return 1;
    }
    ImGui_ImplSDL3_InitForVulkan(win);
    apply_theme();

    /* Resolve the database path and beats backend for diagnostics. */
    const char *dbp = getenv("PREPPER_DB");
    g_ui.db_path = dbp ? dbp : "~/.local/share/prepper/prepper.db";
    /* Expand a leading ~ so libprepper/sqlite get a real path. */
    if (g_ui.db_path.size() > 1 && g_ui.db_path[0] == '~') {
        const char *home = getenv("HOME");
        if (home) g_ui.db_path = std::string(home) + g_ui.db_path.substr(1);
    }
    g_ui.beats_backend = gui_beats_backend();
    /* Prefill the scan root so "Scan root" works out of the box. */
    if (g_ui.scan_root.empty()) {
        const char *home = getenv("HOME");
        g_ui.scan_root = home ? home : ".";
    }
    std::string err;
    if (!gui_db_open(g_ui.db_path.c_str(), &err))
        g_ui.status = "db open failed: " + err;

    SDL_ShowWindow(win);
    bool last_filter_empty = false;   /* force an initial library load on frame 1 */
    bool job_was_active = false;

    while (!g_quit) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            ImGui_ImplSDL3_ProcessEvent(&e);
            if (e.type == SDL_EVENT_QUIT) g_quit = true;
            if (e.type == SDL_EVENT_DROP_FILE || e.type == SDL_EVENT_DROP_BEGIN) {
                /* Drop a folder to point the scan root at it. */
                if (e.type == SDL_EVENT_DROP_FILE && e.drop.data) {
                    g_ui.scan_root = (const char *)e.drop.data;
                    SDL_free((void *)e.drop.data);
                }
            }
        }
        gui_worker_poll(&g_ui);
        gui_player_tick(&g_player);

        int w, h;
        gui_renderer_size(&g_ren, &w, &h);
        if (w > 0 && h > 0) { g_w = w; g_h = h; }
        g_ui.scale = gui_renderer_scale(&g_ren);
        if (g_ui.scale <= 0) g_ui.scale = 1.0f;

        /* Reload the table only when the filter changed or a job just
         * finished — not every frame (that was the slowdown). */
        bool filter_empty = g_ui.filter.empty();
        bool job_finished = job_was_active && !g_ui.job.active;
        job_was_active = g_ui.job.active;
        if (filter_empty != last_filter_empty || job_finished) {
            gui_db_load_library(g_ui.filter.c_str(), g_ui.sort_column,
                                g_ui.sort_descending, &g_ui.rows);
            last_filter_empty = filter_empty;
        }
        if (g_ui.selection >= (int)g_ui.rows.size()) g_ui.selection = -1;
        if (g_ui.selection >= 0) ensure_waveform();

        if (!gui_renderer_begin(&g_ren)) continue;

        /* One borderless main window filling the viewport (cyanbox chrome). */
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetMainViewport()->Size);
        ImGui::Begin("##main", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus);

        titlebar();
        deck();
        /* Screen tabs. */
        static const char *tabs[SCREEN_COUNT] = { "Library", "Forensics", "Loudness" };
        ImGui::BeginTabBar("##tabs");
        for (int i = 0; i < SCREEN_COUNT; ++i) {
            if (ImGui::TabItemButton(tabs[i],
                    g_ui.screen == i ? ImGuiTabItemFlags_SetSelected : 0))
                g_ui.screen = (GuiScreen)i;
        }
        ImGui::EndTabBar();
        switch (g_ui.screen) {
        case SCREEN_LIBRARY:   gui_screen_library(&g_ui); break;
        case SCREEN_FORENSICS: gui_screen_forensics(&g_ui); break;
        case SCREEN_LOUDNESS:  gui_screen_loudness(&g_ui); break;
        default: break;
        }
        statusbar();

        ImGui::End();
        gui_renderer_end(&g_ren);
    }

    gui_worker().stop();
    gui_player_close(&g_player);
    gui_db_close();
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    gui_renderer_destroy(&g_ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}