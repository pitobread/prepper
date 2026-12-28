/* Minimal preview player for prepper-gui: decodes a file to mono float via
 * libprepper (pp_decode_all) and streams it through an SDL3 audio device.
 * No DSP here — just playback of the decoded samples. */
#ifndef PREPPER_GUI_PLAYER_H
#define PREPPER_GUI_PLAYER_H

#include <string>
#include <vector>

struct SDL_AudioStream;

struct GuiPlayer {
    std::string path;
    std::vector<float> samples;   /* mono, decoded */
    int rate = 0;
    double pos = 0.0;             /* seconds into the track */
    bool playing = false;
    SDL_AudioStream *stream = nullptr;
    double started = 0.0;         /* performance counter at play start */
};

bool gui_player_load(GuiPlayer *p, const char *path);
void gui_player_play(GuiPlayer *p);
void gui_player_stop(GuiPlayer *p);
void gui_player_toggle(GuiPlayer *p);
void gui_player_seek(GuiPlayer *p, double sec);
void gui_player_tick(GuiPlayer *p);   /* advance pos; call each frame */
void gui_player_close(GuiPlayer *p);
/* Current sample under the playhead (for a level meter), 0..1. */
float gui_player_level(const GuiPlayer *p);

#endif /* PREPPER_GUI_PLAYER_H */
