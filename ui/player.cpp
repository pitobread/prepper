#include "player.h"

#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>

#include "prepper/decode.h"

static double now_sec(void)
{
    return (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency();
}

bool gui_player_load(GuiPlayer *p, const char *path)
{
    gui_player_close(p);
    p->path = path ? path : "";
    int rate = 0;
    float *mono = nullptr;
    int64_t n = 0;
    if (pp_decode_all(p->path.c_str(), &mono, &n, &rate) != 0 || !mono || n <= 0) {
        free(mono);
        return false;
    }
    p->samples.assign(mono, mono + n);
    p->rate = rate > 0 ? rate : 44100;
    p->pos = 0.0;
    free(mono);
    return true;
}

void gui_player_play(GuiPlayer *p)
{
    if (p->samples.empty()) return;
    if (!p->stream) {
        SDL_AudioSpec want = {};
        want.format = SDL_AUDIO_F32LE;
        want.channels = 1;
        want.freq = p->rate;
        p->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                              &want, nullptr, nullptr);
        if (!p->stream) { fprintf(stderr, "audio: %s\n", SDL_GetError()); return; }
    }
    SDL_ClearAudioStream(p->stream);
    SDL_PutAudioStreamData(p->stream, p->samples.data(),
                           (int)(p->samples.size() * sizeof(float)));
    SDL_ResumeAudioStreamDevice(p->stream);
    p->playing = true;
    p->started = now_sec() - p->pos;
}

void gui_player_stop(GuiPlayer *p)
{
    if (p->stream) {
        SDL_PauseAudioStreamDevice(p->stream);
        SDL_ClearAudioStream(p->stream);
    }
    p->playing = false;
}

void gui_player_toggle(GuiPlayer *p)
{
    if (p->playing) gui_player_stop(p);
    else gui_player_play(p);
}

void gui_player_seek(GuiPlayer *p, double sec)
{
    if (sec < 0) sec = 0;
    double dur = p->rate ? (double)p->samples.size() / p->rate : 0;
    if (sec > dur) sec = dur;
    p->pos = sec;
    if (p->playing) gui_player_play(p);
}

void gui_player_tick(GuiPlayer *p)
{
    if (!p->playing) return;
    p->pos = now_sec() - p->started;
    double dur = p->rate ? (double)p->samples.size() / p->rate : 0;
    if (p->pos >= dur) { p->pos = dur; gui_player_stop(p); }
}

void gui_player_close(GuiPlayer *p)
{
    if (p->stream) { SDL_DestroyAudioStream(p->stream); p->stream = nullptr; }
    p->playing = false;
    p->samples.clear();
    p->pos = 0.0;
}

float gui_player_level(const GuiPlayer *p)
{
    if (!p->playing || p->rate <= 0) return 0.0f;
    int64_t i = (int64_t)(p->pos * p->rate);
    if (i < 0 || i >= (int64_t)p->samples.size()) return 0.0f;
    float v = p->samples[i];
    if (v < 0) v = -v;
    return v;
}
