/* prepper-gui theme tokens — mirrored from cyanbox src/ui/ui_internal.h
 * (docs/UI.md palette, rekordbox's dark theme). Same values, same names, so
 * the GUI folds into cyanbox without a recolour pass. */
#ifndef PREPPER_GUI_THEME_H
#define PREPPER_GUI_THEME_H

#include "imgui.h"

/* Surfaces & chrome */
#define UI_BG          IM_COL32(0x12, 0x12, 0x12, 0xFF)
#define UI_PANEL       IM_COL32(0x1E, 0x1E, 0x1E, 0xFF)
#define UI_BUTTON      IM_COL32(0x2B, 0x2B, 0x2B, 0xFF)
#define UI_BUTTON_HOT  IM_COL32(0x3A, 0x3A, 0x3A, 0xFF)
#define UI_BUTTON_DOWN IM_COL32(0x4A, 0x4A, 0x4A, 0xFF)
#define UI_TEXT        IM_COL32(0xE6, 0xE6, 0xE6, 0xFF)
#define UI_DIM         IM_COL32(0x8A, 0x8A, 0x8A, 0xFF)
#define UI_FAINT       IM_COL32(0x55, 0x55, 0x55, 0xFF)
/* Accents */
#define UI_ACCENT      IM_COL32(0xFF, 0x8C, 0x00, 0xFF)  /* cyanbox orange */
#define UI_PLAY        IM_COL32(0x3C, 0xEB, 0x50, 0xFF)  /* quantize green */
#define UI_RED         IM_COL32(0xE8, 0x3A, 0x30, 0xFF)
#define UI_AMBER       IM_COL32(0xFF, 0xC4, 0x1A, 0xFF)

/* Severity band colour: green = mildest (incl. the 50% tag floor),
 * yellow = middle, red = upper echelon. */
static inline ImU32 ui_sev_color(double s)
{
    return s < 0.70 ? UI_PLAY : (s < 0.85 ? UI_AMBER : UI_RED);
}
#define UI_YELLOW      IM_COL32(0xF8, 0xDE, 0x00, 0xFF)
#define UI_BLACK       IM_COL32(0x00, 0x00, 0x00, 0xFF)
/* Waveform / spectrogram */
#define UI_WAVE_BG     IM_COL32(0x05, 0x05, 0x05, 0xFF)
#define UI_BEAT        IM_COL32(0x4C, 0x4C, 0x4C, 0xFF)
#define UI_DOWNBEAT    IM_COL32(0x9A, 0x9A, 0x9A, 0xFF)
#define UI_DECK_A      IM_COL32(0x1F, 0x3B, 0x73, 0xFF)
#define UI_DECK_B      IM_COL32(0x73, 0x23, 0x1F, 0xFF)

/* Logical-pixel scaling, as cyanbox's PX(): sizes are written at 1x and
 * multiplied by the window scale each frame. */
#define PX(s, v) ((s) * (float)(v))

static inline ImU32 gui_alpha(ImU32 col, float a)
{
    unsigned al = (unsigned)(((col >> IM_COL32_A_SHIFT) & 0xFF) * a + 0.5f);
    return (col & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
}

#endif /* PREPPER_GUI_THEME_H */