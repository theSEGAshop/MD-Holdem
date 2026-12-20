#include "ui_md.h"
#include <string.h>

#define TILE_EMPTY       0
#define TILE_FELT        (TILE_USER_INDEX + 0)
#define TILE_CARD_BG     (TILE_USER_INDEX + 1)
#define TILE_CARD_BACK   (TILE_USER_INDEX + 2)
#define TILE_PANEL_BG    (TILE_USER_INDEX + 3)
#define TILE_SUIT_BASE   (TILE_USER_INDEX + 4) // 4..7: Spade, Heart, Diamond, Club

// 4bpp tile data (8x8 = 8 u32 rows)
static const u32 tile_felt[8] = {
    0x11111111, 0x11211111, 0x11111111, 0x11111211,
    0x11111111, 0x12111111, 0x11111111, 0x11111121
};

static const u32 tile_card_bg[8] = {
    0xEEEEEEEE, 0xEEEEEEEE, 0xEEEEEEEE, 0xEEEEEEEE,
    0xEEEEEEEE, 0xEEEEEEEE, 0xEEEEEEEE, 0xEEEEEEEE
};

static const u32 tile_card_back_clean[8] = {
    0xDDDDDDDD,
    0xDCACACAD,
    0xDACACACD,
    0xDCACACAD,
    0xDACACACD,
    0xDCACACAD,
    0xDACACACD,
    0xDDDDDDDD
};

static const u32 tile_panel_bg[8] = {
    0x33333333, 0x33333333, 0x33333333, 0x33333333,
    0x33333333, 0x33333333, 0x33333333, 0x33333333
};

// Suit icons use color 15 (0xF) for foreground, 0 for transparent
static const u32 tile_suits[4][8] = {
    // Spade
    {
        0x000FF000,
        0x00FFFF00,
        0x0FFFFFF0,
        0xFFFFFFFF,
        0xFFFFFFFF,
        0x0FF0FF00,
        0x000FF000,
        0x00FFFF00
    },
    // Heart
    {
        0x0FF00FF0,
        0xFFFFFFFF,
        0xFFFFFFFF,
        0xFFFFFFFF,
        0x0FFFFFF0,
        0x00FFFF00,
        0x000FF000,
        0x00000000
    },
    // Diamond
    {
        0x000FF000,
        0x00FFFF00,
        0x0FFFFFF0,
        0xFFFFFFFF,
        0x0FFFFFF0,
        0x00FFFF00,
        0x000FF000,
        0x00000000
    },
    // Club
    {
        0x00FFFF00,
        0x00FFFF00,
        0x0FF00FF0,
        0xFFFFFFFF,
        0xFFFFFFFF,
        0x0FF0FF00,
        0x000FF000,
        0x00FFFF00
    }
};

// Palette definitions (16 colors each)
static const u16 pal0_data[16] = {
    RGB24_TO_VDPCOLOR(0x06281A), // 0: Backdrop dark green
    RGB24_TO_VDPCOLOR(0x0C4A2C), // 1: Felt base
    RGB24_TO_VDPCOLOR(0x0F5534), // 2: Felt dot (subtle)
    RGB24_TO_VDPCOLOR(0x16121A), // 3: Dark panel (the rail)
    RGB24_TO_VDPCOLOR(0x222222),
    RGB24_TO_VDPCOLOR(0x444444),
    RGB24_TO_VDPCOLOR(0x666666),
    RGB24_TO_VDPCOLOR(0x888888),
    RGB24_TO_VDPCOLOR(0xAAAAAA),
    RGB24_TO_VDPCOLOR(0xCCCCCC),
    RGB24_TO_VDPCOLOR(0x8A2234), // 10: Card back burgundy
    RGB24_TO_VDPCOLOR(0x4E1020), // 11: Card back dark burgundy
    RGB24_TO_VDPCOLOR(0xD8B050), // 12: Card back gold trim
    RGB24_TO_VDPCOLOR(0xBBBBBB), // 13: Card border
    RGB24_TO_VDPCOLOR(0xF4F4F0), // 14: Card white
    RGB24_TO_VDPCOLOR(0xFFFFFF)  // 15: Text white
};

static const u16 pal1_data[16] = {
    RGB24_TO_VDPCOLOR(0x0A3B1E),
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    RGB24_TO_VDPCOLOR(0xF4F4F0),
    RGB24_TO_VDPCOLOR(0xDD2222)  // 15: Red (Hearts/Diamonds/Fold)
};

static const u16 pal2_data[16] = {
    RGB24_TO_VDPCOLOR(0x0A3B1E),
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    RGB24_TO_VDPCOLOR(0xF4F4F0),
    RGB24_TO_VDPCOLOR(0x141418)  // 15: Black (Spades/Clubs)
};

static const u16 pal3_data[16] = {
    RGB24_TO_VDPCOLOR(0x0A3B1E),
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    RGB24_TO_VDPCOLOR(0xF4F4F0),
    RGB24_TO_VDPCOLOR(0xF0C850)  // 15: Gold (Dealer/Pot/Active/Win)
};

static u8 sfx_timer = 0;

// Online tables (online.c): the bottom line and an extra line under the status banner, instead of the
// single player's prompts. NULL = single player.
static const char* online_footer = 0;
static const char* online_info = 0;

void ui_set_online(const char* footer, const char* info) {
    online_footer = footer;
    online_info = info;
}

void sfx_play(SfxType sfx) {
    switch (sfx) {
        case SFX_MOVE:
            PSG_setFrequency(0, 620);
            PSG_setEnvelope(0, 10);
            sfx_timer = 2;
            break;
        case SFX_DEAL:
            PSG_setFrequency(0, 880);
            PSG_setEnvelope(0, 10);
            sfx_timer = 3;
            break;
        case SFX_CHIP:
            PSG_setFrequency(0, 1200);
            PSG_setEnvelope(0, 10);
            sfx_timer = 3;
            break;
        case SFX_FOLD:
            PSG_setFrequency(0, 330);
            PSG_setEnvelope(0, 11);
            sfx_timer = 6;
            break;
        case SFX_WIN:
            PSG_setFrequency(0, 1046);
            PSG_setEnvelope(0, 9);
            sfx_timer = 18;
            break;
        default:
            break;
    }
}

/* Background music: two quiet lounge ("lift music") tunes on PSG channels 1 (melody) and 2 (bass), looping one
   after the other. Notes are MIDI numbers (0 = rest) with lengths in eighths; an eighth is 8 frames. */
static const u16 note_hz[] = { 82,87,92,98,104,110,117,123,131,139,147,156,165,175,185,196,208,220,233,247,262,277,294,311,330,349,370,392,415,440,466,494,523,554,587,622,659,698,740,784,831,880,932,988,1047,1109,1175,1245,1319,1397 };   /* MIDI 40.. */
static const u8 tune_a[] = { 76,2, 79,2, 83,2, 81,2, 79,3, 76,1, 72,4, 74,2, 77,2, 81,2, 79,2, 77,3, 74,1, 71,4, 76,2, 79,2, 84,2, 83,2, 81,3, 79,1, 76,4, 77,2, 81,2, 79,2, 74,2, 72,6, 0,2, 255 };
static const u8 tune_b[] = { 69,2, 72,2, 76,3, 74,1, 77,4, 76,2, 74,2, 76,3, 68,1, 71,4, 69,2, 72,2, 76,4, 77,2, 81,2, 79,2, 77,2, 76,3, 74,1, 77,4, 76,2, 74,2, 72,2, 71,2, 69,6, 0,2, 255 };
static const u8 bass_a[8] = { 48,45,50,43,48,45,50,48 };
static const u8 bass_b[8] = { 45,50,40,45,41,50,40,45 };
static const u8* tune_mel; static const u8* tune_bass; static u8 tune_no, mel_i, mel_left, bass_bar, bass_step, eighth_t;
static bool music_on = TRUE;
static void psg_note(u8 ch, u8 n, u8 vol) {
    if (!n || n < 40 || n >= 90) { PSG_setEnvelope(ch, PSG_ENVELOPE_MIN); return; }
    PSG_setFrequency(ch, note_hz[n - 40]);
    PSG_setEnvelope(ch, vol);
}
static void music_start(u8 no) {
    tune_no = no; tune_mel = no ? tune_b : tune_a; tune_bass = no ? bass_b : bass_a;
    mel_i = 0; mel_left = 0; bass_bar = 0; bass_step = 0; eighth_t = 0;
}
void music_enable(bool on) {
    music_on = on;
    if (!on) { PSG_setEnvelope(1, PSG_ENVELOPE_MIN); PSG_setEnvelope(2, PSG_ENVELOPE_MIN); }
}
static void music_tick(void) {
    static const u8 bass_pat[8] = { 0, 255, 255, 7, 0, 255, 7, 255 };   /* root, fifth: a gentle bossa step */
    if (!music_on) return;
    if (!tune_mel) music_start(0);
    if (eighth_t == 0) {
        if (mel_left == 0) {
            if (tune_mel[mel_i] == 255) { music_start((u8)(tune_no ^ 1)); }
            psg_note(1, tune_mel[mel_i], 11);
            mel_left = tune_mel[mel_i + 1];
            mel_i += 2;
        }
        mel_left--;
        if (bass_pat[bass_step] != 255) psg_note(2, (u8)(tune_bass[bass_bar] + bass_pat[bass_step]), 12);
        if (++bass_step == 8) { bass_step = 0; bass_bar = (u8)((bass_bar + 1) & 7); }
    } else if (eighth_t == 6) {
        PSG_setEnvelope(2, PSG_ENVELOPE_MIN);                          /* short, plucked bass */
        if (mel_left == 0) PSG_setEnvelope(1, 13);                     /* the melody note fades before the next */
    }
    if (++eighth_t == 8) eighth_t = 0;
}

void sfx_tick(void) {
    music_tick();
    if (sfx_timer > 0) {
        sfx_timer--;
        if (sfx_timer == 9) {
            PSG_setFrequency(0, 1318);
        } else if (sfx_timer == 0) {
            PSG_setEnvelope(0, PSG_ENVELOPE_MIN);
        }
    }
}

void ui_init(void) {
    VDP_setScreenWidth320();
    VDP_setPlaneSize(64, 32, TRUE);

    PAL_setPalette(PAL0, pal0_data, DMA);
    PAL_setPalette(PAL1, pal1_data, DMA);
    PAL_setPalette(PAL2, pal2_data, DMA);
    PAL_setPalette(PAL3, pal3_data, DMA);

    VDP_loadTileData(tile_felt, TILE_FELT, 1, CPU);
    VDP_loadTileData(tile_card_bg, TILE_CARD_BG, 1, CPU);
    VDP_loadTileData(tile_card_back_clean, TILE_CARD_BACK, 1, CPU);
    VDP_loadTileData(tile_panel_bg, TILE_PANEL_BG, 1, CPU);
    VDP_loadTileData(tile_suits[0], TILE_SUIT_BASE, 4, CPU);

    PSG_setEnvelope(0, PSG_ENVELOPE_MIN);
}

static void fill_bg(void) {
    VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, 0, FALSE, FALSE, TILE_FELT), 0, 0, 40, 24);
    VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, 0, FALSE, FALSE, TILE_PANEL_BG), 0, 24, 40, 4);
    VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, 0, FALSE, FALSE, TILE_PANEL_BG), 0, 0, 40, 1);
    VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, 0, FALSE, FALSE, TILE_PANEL_BG), 0, 1, 1, 23);    // the rail: left
    VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, 0, FALSE, FALSE, TILE_PANEL_BG), 39, 1, 1, 23);   // and right
    VDP_clearPlane(BG_A, TRUE);
}

static void draw_text_pal(u8 pal, const char* txt, u16 x, u16 y) {
    VDP_setTextPalette(pal);
    VDP_drawText(txt, x, y);
}

static void draw_card_3x3(u8 card, u16 x, u16 y, bool face_up) {
    if (card == CARD_NONE) {
        return;
    }
    if (!face_up) {
        VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, 0, FALSE, FALSE, TILE_CARD_BACK), x, y, 3, 3);
        return;
    }

    VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, 0, FALSE, FALSE, TILE_CARD_BG), x, y, 3, 3);
    {
        u8 rk = card_rank(card);
        u8 st = card_suit(card);
        u8 pal = (st == SUIT_HEARTS || st == SUIT_DIAMONDS) ? PAL1 : PAL2;
        char rbuf[3];
        if (rk == RANK_10) {
            rbuf[0] = '1'; rbuf[1] = '0'; rbuf[2] = '\0';
        } else {
            rbuf[0] = rank_to_char(rk); rbuf[1] = '\0';
        }
        draw_text_pal(pal, rbuf, x, y);
        VDP_setTileMapXY(BG_A, TILE_ATTR_FULL(pal, 0, FALSE, FALSE, TILE_SUIT_BASE + st), x + 1, y + 1);
    }
}

static void draw_mini_card(u8 card, u16 x, u16 y, bool face_up) {
    if (card == CARD_NONE) return;
    if (!face_up) {
        VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, 0, FALSE, FALSE, TILE_CARD_BACK), x, y, 2, 1);
        return;
    }
    VDP_fillTileMapRect(BG_B, TILE_ATTR_FULL(PAL0, 0, FALSE, FALSE, TILE_CARD_BG), x, y, 2, 1);
    {
        u8 rk = card_rank(card);
        u8 st = card_suit(card);
        u8 pal = (st == SUIT_HEARTS || st == SUIT_DIAMONDS) ? PAL1 : PAL2;
        char rbuf[2];
        rbuf[0] = rank_to_char(rk);
        rbuf[1] = '\0';
        draw_text_pal(pal, rbuf, x, y);
        VDP_setTileMapXY(BG_A, TILE_ATTR_FULL(pal, 0, FALSE, FALSE, TILE_SUIT_BASE + st), x + 1, y);
    }
}

static const char* action_short_str(PlayerAction act) {
    switch (act) {
        case ACT_SB:    return "SB";
        case ACT_BB:    return "BB";
        case ACT_CHECK: return "CHK";
        case ACT_CALL:  return "CAL";
        case ACT_BET:   return "BET";
        case ACT_RAISE: return "RAI";
        case ACT_ALLIN: return "ALL";
        case ACT_FOLD:  return "FLD";
        case ACT_WIN:   return "WIN";
        case ACT_BUST:  return "OUT";
        default:        return "";
    }
}

static void draw_ai_seat(const HoldemGame* g, u8 seat, u16 x, u16 y, bool vertical_layout) {
    const Player* p = &g->players[seat];
    bool is_turn = (!g->hand_over && g->current_seat == (s8)seat);
    bool is_dealer = (g->dealer_seat == (s8)seat);
    bool reveal = (g->showdown_reached && p->in_hand && !p->folded);
    u8 name_pal = is_turn ? PAL3 : (p->folded ? PAL1 : PAL0);
    char line1[16];
    char line2[16];

    if (p->name[0] == 0) {
        draw_text_pal(PAL0, "  ----", x, y);   // an empty seat at an online table
        return;
    }
    if (p->chips == 0 && !p->in_hand) {
        sprintf(line1, "%-4s OUT", p->name);
        draw_text_pal(PAL1, line1, x, y);
        return;
    }

    if (vertical_layout) {
        sprintf(line1, "%s%-4s%s", is_turn ? ">" : "", p->name, is_dealer ? "(D)" : "");
        draw_text_pal(name_pal, line1, x, y);
        sprintf(line2, "$%ld", p->chips);
        draw_text_pal(PAL0, line2, x, y + 1);
        if (p->in_hand && !p->folded) {
            draw_mini_card(p->hole[0], x, y + 2, reveal);
            draw_mini_card(p->hole[1], x + 3, y + 2, reveal);
        }
        if (p->last_action != ACT_NONE) {
            if (p->bet > 0 && p->last_action != ACT_WIN) {
                sprintf(line2, "%s $%ld", action_short_str(p->last_action), p->bet);
            } else if (p->won_amount > 0) {
                sprintf(line2, "WIN+$%ld", p->won_amount);
            } else {
                sprintf(line2, "%s", action_short_str(p->last_action));
            }
            draw_text_pal(p->won_amount > 0 ? PAL3 : PAL0, line2, x, y + 3);
        }
    } else {
        sprintf(line1, "%s%-4s%s$%ld", is_turn ? ">" : "", p->name, is_dealer ? "D" : " ", p->chips);
        draw_text_pal(name_pal, line1, x, y);
        if (p->in_hand && !p->folded) {
            draw_mini_card(p->hole[0], x, y + 1, reveal);
            draw_mini_card(p->hole[1], x + 3, y + 1, reveal);
        }
        if (p->last_action != ACT_NONE) {
            if (p->won_amount > 0) {
                sprintf(line2, "WIN$%ld", p->won_amount);
            } else if (p->bet > 0) {
                sprintf(line2, "%s$%ld", action_short_str(p->last_action), p->bet);
            } else {
                sprintf(line2, "%s", action_short_str(p->last_action));
            }
            draw_text_pal(p->won_amount > 0 ? PAL3 : PAL0, line2, x + 6, y + 1);
        }
    }
}

void ui_draw_title(u16 menu_sel) {
    fill_bg();
    draw_text_pal(PAL3, "================================", 4, 4);
    draw_text_pal(PAL3, "       MEGA HOLD'EM  8-MAX      ", 4, 6);
    draw_text_pal(PAL3, "    TEXAS HOLD'EM FOR SEGA MD   ", 4, 8);
    draw_text_pal(PAL3, "================================", 4, 10);

    // Decorative 4 aces
    draw_card_3x3(make_card(RANK_A, SUIT_SPADES),   11, 12, TRUE);
    draw_card_3x3(make_card(RANK_A, SUIT_HEARTS),   15, 12, TRUE);
    draw_card_3x3(make_card(RANK_A, SUIT_DIAMONDS), 19, 12, TRUE);
    draw_card_3x3(make_card(RANK_A, SUIT_CLUBS),    23, 12, TRUE);

    draw_text_pal(menu_sel == 0 ? PAL3 : PAL0, menu_sel == 0 ? "> 1 PLAYER (YOU + 7 CPU)" : "  1 PLAYER (YOU + 7 CPU)", 8, 17);
    draw_text_pal(menu_sel == 1 ? PAL3 : PAL0, menu_sel == 1 ? "> ONLINE TABLE (MD-LINK)" : "  ONLINE TABLE (MD-LINK)", 8, 19);
    draw_text_pal(PAL3, "UP/DOWN + START", 12, 22);
    draw_text_pal(PAL0, "D-PAD:SELECT  A/C:ACT  B:FOLD", 5, 25);
    draw_text_pal(PAL0, "TSS STUDIOS", 14, 27);
}

void ui_draw_table(const HoldemGame* g, u8 cursor_action, s32 raise_amount, bool show_controls) {
    u8 i;
    char buf[42];

    fill_bg();

    // Top HUD
    sprintf(buf, "MEGA HOLD'EM   HAND #%u   BLINDS %ld/%ld", g->hand_num, g->small_blind, g->big_blind);
    draw_text_pal(PAL3, buf, 1, 0);

    // Top 3 AI seats: 3, 4, 5
    draw_ai_seat(g, 3, 1,  1, FALSE);
    draw_ai_seat(g, 4, 14, 1, FALSE);
    draw_ai_seat(g, 5, 27, 1, FALSE);

    // Middle-left Seat 2, Middle-right Seat 6
    draw_ai_seat(g, 2, 1,  6, TRUE);
    draw_ai_seat(g, 6, 31, 6, TRUE);

    // Center Pot & Community Cards
    sprintf(buf, "POT: $%ld", g->pot);
    draw_text_pal(PAL3, buf, 15, 6);

    for (i = 0; i < 5; i++) {
        if (i < g->board_count) {
            draw_card_3x3(g->board[i], 10 + i * 4, 8, TRUE);
        } else {
            draw_text_pal(PAL0, "---", 10 + i * 4, 9);
        }
    }

    // Status banner
    draw_text_pal(PAL3, g->status_msg, 10, 12);
    if (online_info) draw_text_pal(PAL0, online_info, 10, 13);

    // Lower-left Seat 1, Lower-right Seat 7
    draw_ai_seat(g, 1, 1,  16, FALSE);
    draw_ai_seat(g, 7, 27, 16, FALSE);

    // Human Seat 0 at bottom center
    {
        const Player* me = &g->players[0];
        bool my_turn = (!g->hand_over && g->current_seat == 0);
        bool is_d = (g->dealer_seat == 0);
        sprintf(buf, "%sYOU%s $%ld  BET:$%ld",
                my_turn ? ">" : " ", is_d ? "(D)" : "   ", me->chips, me->bet);
        draw_text_pal(my_turn ? PAL3 : (me->folded ? PAL1 : PAL0), buf, 10, 19);

        if (me->in_hand && !me->folded) {
            draw_card_3x3(me->hole[0], 13, 20, TRUE);
            draw_card_3x3(me->hole[1], 17, 20, TRUE);
            if (g->board_count >= 3) {
                u8 cards[7];
                u32 sc;
                cards[0] = me->hole[0];
                cards[1] = me->hole[1];
                cards[2] = g->board[0];
                cards[3] = g->board[1];
                cards[4] = g->board[2];
                if (g->board_count == 3) sc = eval_5cards(cards);
                else if (g->board_count == 4) { cards[5] = g->board[3]; sc = eval_6cards(cards); }
                else { cards[5] = g->board[3]; cards[6] = g->board[4]; sc = eval_7cards(cards); }
                draw_text_pal(PAL3, hand_category_name(sc), 21, 21);
            }
        } else if (me->folded) {
            draw_text_pal(PAL1, "FOLDED", 16, 21);
        }
        if (me->won_amount > 0) {
            sprintf(buf, "WON $%ld!", me->won_amount);
            draw_text_pal(PAL3, buf, 21, 22);
        }
    }

    // Bottom Action Bar
    if (online_footer && !(show_controls && g->current_seat == 0 && !g->hand_over)) {
        draw_text_pal(PAL3, online_footer, (u16)((40 - strlen(online_footer)) / 2), 25);
    } else if (g->hand_over) {
        draw_text_pal(PAL3, "PRESS A/C OR START FOR NEXT HAND", 4, 25);
    } else if (show_controls && g->current_seat == 0) {
        const Player* me = &g->players[0];
        s32 to_call = g->current_bet - me->bet;
        char opt_call[12];
        char opt_raise[14];

        if (to_call <= 0) {
            strcpy(opt_call, "CHECK");
        } else {
            s32 c = (me->chips < to_call) ? me->chips : to_call;
            sprintf(opt_call, "CALL$%ld", c);
        }

        if (g->current_bet == 0) {
            sprintf(opt_raise, "BET$%ld", raise_amount);
        } else {
            sprintf(opt_raise, "RAI$%ld", raise_amount);
        }

        draw_text_pal(cursor_action == 0 ? PAL3 : PAL0, cursor_action == 0 ? "[FOLD]" : " FOLD ", 1, 25);
        draw_text_pal(cursor_action == 1 ? PAL3 : PAL0, opt_call, 9, 25);
        if (cursor_action == 1) draw_text_pal(PAL3, ">", 8, 25);
        draw_text_pal(cursor_action == 2 ? PAL3 : PAL0, opt_raise, 19, 25);
        if (cursor_action == 2) draw_text_pal(PAL3, ">", 18, 25);
        draw_text_pal(cursor_action == 3 ? PAL3 : PAL0, cursor_action == 3 ? "[ALL-IN]" : " ALL-IN ", 30, 25);

        draw_text_pal(PAL0, "L/R:OPT  U/D:AMT  A/C:OK  B:FOLD", 4, 26);
    } else {
        draw_text_pal(PAL0, "WAITING FOR PLAYERS...", 9, 25);
    }
}

void ui_draw_gameover(bool player_won, u16 hands_played) {
    char buf[40];
    fill_bg();
    if (player_won) {
        draw_text_pal(PAL3, "CONGRATULATIONS! YOU WON!", 7, 9);
        draw_text_pal(PAL0, "ALL 7 OPPONENTS ELIMINATED!", 6, 11);
    } else {
        draw_text_pal(PAL1, "BUSTED! GAME OVER", 11, 9);
        draw_text_pal(PAL0, "BETTER LUCK NEXT TIME!", 9, 11);
    }
    sprintf(buf, "HANDS PLAYED: %u", hands_played);
    draw_text_pal(PAL0, buf, 12, 14);
    draw_text_pal(PAL3, "PRESS START TO PLAY AGAIN", 7, 18);
}

// A plain text screen (the online mode's messages): a title, up to 12 lines, a footer.
void ui_draw_lines(const char* title, const char* const* lines, u8 n, const char* footer) {
    u8 i;
    fill_bg();
    draw_text_pal(PAL3, "MEGA HOLD'EM  ONLINE", 1, 0);
    if (title) draw_text_pal(PAL3, title, (u16)((40 - strlen(title)) / 2), 3);
    for (i = 0; i < n && i < 16; i++) {
        if (lines[i]) {
            u8 pal = (lines[i][0] == '>') ? PAL3 : (lines[i][0] == '!' ? PAL1 : PAL0);
            const char* t = (lines[i][0] == '>' || lines[i][0] == '!') ? lines[i] + 1 : lines[i];
            draw_text_pal(pal, t, 2, (u16)(6 + i));
        }
    }
    if (footer) draw_text_pal(PAL3, footer, (u16)((40 - strlen(footer)) / 2), 25);
}
