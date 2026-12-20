#include <genesis.h>
#include "holdem.h"
#include "ui_md.h"
#include "online.h"

typedef enum {
    SCREEN_TITLE = 0,
    SCREEN_PLAYING,
    SCREEN_GAMEOVER,
    SCREEN_ONLINE
} GameScreen;

static HoldemGame game;
static GameScreen screen = SCREEN_TITLE;
static u16 prev_joy = 0;
static u32 frame_cnt = 0;

static u8 cursor_action = 1; // Default to Check/Call
static s32 raise_amount = 40;
static u16 step_delay = 0;
static bool needs_redraw = TRUE;
static u16 menu_sel = 0;   // title: 0 single player, 1 online table

static s32 calc_min_raise_total(const HoldemGame* g) {
    const Player* me = &g->players[0];
    s32 min_tot = g->current_bet + g->min_raise;
    s32 max_tot = me->bet + me->chips;
    if (min_tot > max_tot) min_tot = max_tot;
    return min_tot;
}

static void reset_human_controls(void) {
    cursor_action = 1;
    raise_amount = calc_min_raise_total(&game);
}

static u32 get_entropy(void) {
    return frame_cnt ^ ((u32)GET_HVCOUNTER << 16);
}

static void handle_title(u16 pressed) {
    if (pressed & (BUTTON_UP | BUTTON_DOWN)) {
        menu_sel ^= 1;
        sfx_play(SFX_MOVE);
        needs_redraw = TRUE;
        return;
    }
    if ((pressed & (BUTTON_START | BUTTON_A | BUTTON_C)) && menu_sel == 1) {
        screen = SCREEN_ONLINE;
        sfx_play(SFX_DEAL);
        online_enter();
        return;
    }
    if (pressed & (BUTTON_START | BUTTON_A | BUTTON_C)) {
        holdem_init_match(&game, get_entropy());
        holdem_start_hand(&game, get_entropy());
        sfx_play(SFX_DEAL);
        screen = SCREEN_PLAYING;
        reset_human_controls();
        step_delay = 25;
        needs_redraw = TRUE;
    }
}

static void handle_gameover(u16 pressed) {
    if (pressed & (BUTTON_START | BUTTON_A | BUTTON_C)) {
        screen = SCREEN_TITLE;
        sfx_play(SFX_MOVE);
        needs_redraw = TRUE;
    }
}

static void handle_playing(u16 pressed) {
    if (game.hand_over) {
        if (pressed & (BUTTON_START | BUTTON_A | BUTTON_C)) {
            if (game.players[0].chips <= 0 || holdem_count_active_chips(&game) <= 1) {
                screen = SCREEN_GAMEOVER;
                needs_redraw = TRUE;
            } else {
                holdem_start_hand(&game, get_entropy());
                sfx_play(SFX_DEAL);
                reset_human_controls();
                step_delay = 25;
                needs_redraw = TRUE;
            }
        }
        return;
    }

    // Street transition or runout pause
    if (game.current_seat < 0) {
        if (step_delay > 0 && !(pressed & (BUTTON_A | BUTTON_C))) {
            step_delay--;
            return;
        }
        holdem_advance_street(&game);
        sfx_play(game.hand_over ? SFX_WIN : SFX_DEAL);
        reset_human_controls();
        step_delay = 35;
        needs_redraw = TRUE;
        return;
    }

    // Human turn
    if (game.current_seat == 0) {
        const Player* me = &game.players[0];
        s32 min_tot = calc_min_raise_total(&game);
        s32 max_tot = me->bet + me->chips;
        s32 step_sz = game.big_blind;

        if (raise_amount < min_tot) raise_amount = min_tot;
        if (raise_amount > max_tot) raise_amount = max_tot;

        if (pressed & BUTTON_LEFT) {
            cursor_action = (cursor_action == 0) ? 3 : (cursor_action - 1);
            sfx_play(SFX_MOVE);
            needs_redraw = TRUE;
        } else if (pressed & BUTTON_RIGHT) {
            cursor_action = (cursor_action + 1) % 4;
            sfx_play(SFX_MOVE);
            needs_redraw = TRUE;
        } else if (pressed & BUTTON_UP) {
            raise_amount += step_sz;
            if (raise_amount > max_tot) raise_amount = max_tot;
            cursor_action = 2;
            sfx_play(SFX_MOVE);
            needs_redraw = TRUE;
        } else if (pressed & BUTTON_DOWN) {
            raise_amount -= step_sz;
            if (raise_amount < min_tot) raise_amount = min_tot;
            cursor_action = 2;
            sfx_play(SFX_MOVE);
            needs_redraw = TRUE;
        } else if (pressed & BUTTON_B) {
            holdem_action_fold(&game);
            sfx_play(SFX_FOLD);
            holdem_advance_after_action(&game);
            step_delay = 25;
            needs_redraw = TRUE;
        } else if (pressed & (BUTTON_A | BUTTON_C)) {
            if (cursor_action == 0) {
                holdem_action_fold(&game);
                sfx_play(SFX_FOLD);
            } else if (cursor_action == 1) {
                holdem_action_check_or_call(&game);
                sfx_play(SFX_CHIP);
            } else if (cursor_action == 2) {
                holdem_action_bet_or_raise(&game, raise_amount);
                sfx_play(SFX_CHIP);
            } else {
                holdem_action_all_in(&game);
                sfx_play(SFX_CHIP);
            }
            holdem_advance_after_action(&game);
            if (game.hand_over) sfx_play(SFX_WIN);
            step_delay = 25;
            needs_redraw = TRUE;
        }
        return;
    }

    // AI turn
    if (step_delay > 0 && !(pressed & (BUTTON_A | BUTTON_C))) {
        step_delay--;
        return;
    }

    holdem_ai_step(&game, get_entropy());
    if (game.players[game.current_seat].last_action == ACT_FOLD) {
        sfx_play(SFX_FOLD);
    } else {
        sfx_play(SFX_CHIP);
    }
    holdem_advance_after_action(&game);
    if (game.hand_over) {
        sfx_play(SFX_WIN);
    } else if (game.current_seat == 0) {
        reset_human_controls();
    }
    step_delay = 24;
    needs_redraw = TRUE;
}

int main(bool hard_reset) {
    (void)hard_reset;
    ui_init();

    while (1) {
        u16 joy = JOY_readJoypad(JOY_1);
        u16 pressed = joy & ~prev_joy;
        prev_joy = joy;
        frame_cnt++;

        if (screen == SCREEN_ONLINE) {
            if (!online_frame(pressed)) {
                screen = SCREEN_TITLE;
                needs_redraw = TRUE;
            }
        } else if (screen == SCREEN_TITLE) {
            handle_title(pressed);
        } else if (screen == SCREEN_PLAYING) {
            handle_playing(pressed);
        } else {
            handle_gameover(pressed);
        }

        if (needs_redraw) {
            if (screen == SCREEN_ONLINE) {
                // (online.c draws its own screens)
            } else if (screen == SCREEN_TITLE) {
                ui_draw_title(menu_sel);
            } else if (screen == SCREEN_PLAYING) {
                ui_draw_table(&game, cursor_action, raise_amount, (game.current_seat == 0));
            } else {
                ui_draw_gameover(game.players[0].chips > 0, game.hand_num);
            }
            needs_redraw = FALSE;
        }

        sfx_tick();
        SYS_doVBlankProcess();
    }

    return 0;
}
