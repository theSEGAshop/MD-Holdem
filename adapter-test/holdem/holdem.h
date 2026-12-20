#ifndef HOLDEM_H
#define HOLDEM_H

#include <genesis.h>
#include "poker_eval.h"

#define MAX_PLAYERS 8
#define STARTING_CHIPS 1000

typedef enum {
    STREET_PREFLOP = 0,
    STREET_FLOP,
    STREET_TURN,
    STREET_RIVER,
    STREET_SHOWDOWN
} Street;

typedef enum {
    ACT_NONE = 0,
    ACT_SB,
    ACT_BB,
    ACT_CHECK,
    ACT_CALL,
    ACT_BET,
    ACT_RAISE,
    ACT_ALLIN,
    ACT_FOLD,
    ACT_WIN,
    ACT_BUST
} PlayerAction;

typedef enum {
    AI_HUMAN = 0,
    AI_TIGHT_AGGRO,
    AI_LOOSE_AGGRO,
    AI_CALLING_STATION,
    AI_NIT,
    AI_BALANCED,
    AI_TRICKY,
    AI_SHARK
} AIPersonality;

typedef struct {
    char name[6];
    AIPersonality style;
    s32 chips;
    s32 bet;
    s32 total_in_pot;
    u8 hole[2];
    bool in_hand;
    bool folded;
    bool all_in;
    bool has_acted;
    PlayerAction last_action;
    s32 last_action_amt;
    u32 eval_score;
    s32 won_amount;
} Player;

typedef struct {
    Player players[MAX_PLAYERS];
    u8 deck[52];
    u8 deck_pos;
    u8 board[5];
    u8 board_count;
    Street street;
    u16 hand_num;
    s32 small_blind;
    s32 big_blind;
    s32 pot;
    s32 current_bet;
    s32 min_raise;
    s8 dealer_seat;
    s8 current_seat;
    bool hand_over;
    bool showdown_reached;
    u8 blind_every;          // hands between blind rises (0 = never)
    char status_msg[40];
} HoldemGame;

void holdem_init_match(HoldemGame* g, u32 seed);
void holdem_start_hand(HoldemGame* g, u32 seed);

// Online tables (MD-Link): the adapter's dealer seats players itself and deals its own decks.
// init_table empties every seat; set_seat fills one (chips 0 = empty); start_hand_deck deals from the
// given shuffled deck instead of shuffling.
void holdem_init_table(HoldemGame* g, s32 small_blind, s32 big_blind, u8 blind_every);
void holdem_set_seat(HoldemGame* g, u8 seat, const char* name, AIPersonality style, s32 chips);
void holdem_start_hand_deck(HoldemGame* g, const u8 deck[52]);
u8 holdem_count_active_chips(const HoldemGame* g);
u8 holdem_count_not_folded(const HoldemGame* g);
u8 holdem_count_can_bet(const HoldemGame* g);

// Player actions for current_seat
void holdem_action_fold(HoldemGame* g);
void holdem_action_check_or_call(HoldemGame* g);
void holdem_action_bet_or_raise(HoldemGame* g, s32 target_total_bet);
void holdem_action_all_in(HoldemGame* g);

// AI decision for current_seat
void holdem_ai_step(HoldemGame* g, u32 entropy);

// Advance turn/street/showdown after an action
void holdem_advance_after_action(HoldemGame* g);
void holdem_advance_street(HoldemGame* g);

#endif
