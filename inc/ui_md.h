#ifndef UI_MD_H
#define UI_MD_H

#include <genesis.h>
#include "holdem.h"

typedef enum {
    SFX_NONE = 0,
    SFX_MOVE,
    SFX_DEAL,
    SFX_CHIP,
    SFX_FOLD,
    SFX_WIN
} SfxType;

void ui_init(void);
void ui_draw_title(u16 menu_sel);
void music_enable(bool on);
void ui_set_online(const char* footer, const char* info);
void ui_draw_lines(const char* title, const char* const* lines, u8 n, const char* footer);
void ui_draw_table(const HoldemGame* g, u8 cursor_action, s32 raise_amount, bool show_controls);
void ui_draw_gameover(bool player_won, u16 hands_played);

void sfx_play(SfxType sfx);
void sfx_tick(void);

#endif
