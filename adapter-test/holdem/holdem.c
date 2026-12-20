#include "holdem.h"
#include <string.h>

static const char* AI_NAMES[MAX_PLAYERS] = {
    "YOU", "REX", "LUNA", "MAC", "VERA", "KAI", "JINX", "OTTO"
};

static const AIPersonality AI_STYLES[MAX_PLAYERS] = {
    AI_HUMAN,
    AI_TIGHT_AGGRO,
    AI_LOOSE_AGGRO,
    AI_CALLING_STATION,
    AI_NIT,
    AI_BALANCED,
    AI_TRICKY,
    AI_SHARK
};

static u32 ai_rng = 0xCAFEBABE;

static u32 ai_rand(u32 entropy) {
    ai_rng ^= entropy;
    ai_rng ^= ai_rng << 13;
    ai_rng ^= ai_rng >> 17;
    ai_rng ^= ai_rng << 5;
    if (ai_rng == 0) ai_rng = 0x9E3779B9;
    return ai_rng;
}

static s8 next_seat_with_chips(const HoldemGame* g, s8 from) {
    u8 i;
    for (i = 1; i <= MAX_PLAYERS; i++) {
        u8 s = (u8)((from + i) % MAX_PLAYERS);
        if (g->players[s].chips > 0) return (s8)s;
    }
    return from;
}

static s8 next_seat_can_act(const HoldemGame* g, s8 from) {
    u8 i;
    for (i = 1; i <= MAX_PLAYERS; i++) {
        u8 s = (u8)((from + i) % MAX_PLAYERS);
        const Player* p = &g->players[s];
        if (p->in_hand && !p->folded && !p->all_in) return (s8)s;
    }
    return -1;
}

static void post_blind(HoldemGame* g, s8 seat, s32 amount, PlayerAction act) {
    Player* p = &g->players[(u8)seat];
    s32 paid = (p->chips <= amount) ? p->chips : amount;
    p->chips -= paid;
    p->bet += paid;
    p->total_in_pot += paid;
    g->pot += paid;
    if (p->chips == 0) {
        p->all_in = TRUE;
        p->last_action = ACT_ALLIN;
    } else {
        p->last_action = act;
    }
    p->last_action_amt = paid;
}

void holdem_init_match(HoldemGame* g, u32 seed) {
    u8 i;
    memset(g, 0, sizeof(HoldemGame));
    for (i = 0; i < MAX_PLAYERS; i++) {
        strcpy(g->players[i].name, AI_NAMES[i]);
        g->players[i].style = AI_STYLES[i];
        g->players[i].chips = STARTING_CHIPS;
        g->players[i].hole[0] = CARD_NONE;
        g->players[i].hole[1] = CARD_NONE;
    }
    g->dealer_seat = 0;
    g->small_blind = 10;
    g->big_blind = 20;
    g->blind_every = 10;
    g->hand_num = 0;
    ai_rand(seed);
}

void holdem_init_table(HoldemGame* g, s32 small_blind, s32 big_blind, u8 blind_every) {
    u8 i;
    memset(g, 0, sizeof(HoldemGame));
    for (i = 0; i < MAX_PLAYERS; i++) {
        g->players[i].hole[0] = CARD_NONE;
        g->players[i].hole[1] = CARD_NONE;
        g->players[i].folded = TRUE;
    }
    for (i = 0; i < 5; i++) g->board[i] = CARD_NONE;
    g->dealer_seat = MAX_PLAYERS - 1;
    g->current_seat = -1;
    g->small_blind = small_blind;
    g->big_blind = big_blind;
    g->blind_every = blind_every;
    g->hand_over = TRUE;
}

void holdem_set_seat(HoldemGame* g, u8 seat, const char* name, AIPersonality style, s32 chips) {
    Player* p;
    u8 i;
    if (seat >= MAX_PLAYERS) return;
    p = &g->players[seat];
    for (i = 0; i < sizeof(p->name) - 1 && name && name[i]; i++) p->name[i] = name[i];
    p->name[i] = 0;
    p->style = style;
    p->chips = chips;
    if (chips <= 0) {
        p->in_hand = FALSE;
        p->folded = TRUE;
        p->last_action = ACT_NONE;
        p->hole[0] = CARD_NONE;
        p->hole[1] = CARD_NONE;
    }
}

u8 holdem_count_active_chips(const HoldemGame* g) {
    u8 i, cnt = 0;
    for (i = 0; i < MAX_PLAYERS; i++) {
        if (g->players[i].chips > 0) cnt++;
    }
    return cnt;
}

u8 holdem_count_not_folded(const HoldemGame* g) {
    u8 i, cnt = 0;
    for (i = 0; i < MAX_PLAYERS; i++) {
        if (g->players[i].in_hand && !g->players[i].folded) cnt++;
    }
    return cnt;
}

u8 holdem_count_can_bet(const HoldemGame* g) {
    u8 i, cnt = 0;
    for (i = 0; i < MAX_PLAYERS; i++) {
        if (g->players[i].in_hand && !g->players[i].folded && !g->players[i].all_in) cnt++;
    }
    return cnt;
}

static void start_hand_common(HoldemGame* g, const u8* deck, u32 seed);

void holdem_start_hand(HoldemGame* g, u32 seed) {
    start_hand_common(g, 0, seed);
}

void holdem_start_hand_deck(HoldemGame* g, const u8 deck[52]) {
    start_hand_common(g, deck, 0);
}

static void start_hand_common(HoldemGame* g, const u8* deck, u32 seed) {
    u8 i;
    u8 active_cnt;
    s8 sb_seat, bb_seat;

    g->hand_num++;
    // Escalate blinds every blind_every hands
    if (g->blind_every && g->hand_num > 1 && ((g->hand_num - 1) % g->blind_every) == 0 && g->big_blind < 1000) {
        g->small_blind *= 2;
        g->big_blind *= 2;
        if (g->big_blind > 1000) {
            g->small_blind = 500;
            g->big_blind = 1000;
        }
    }

    if (deck) memcpy(g->deck, deck, 52);
    else deck_init_shuffle(g->deck, seed + g->hand_num * 31);
    g->deck_pos = 0;
    for (i = 0; i < 5; i++) g->board[i] = CARD_NONE;
    g->board_count = 0;
    g->street = STREET_PREFLOP;
    g->pot = 0;
    g->hand_over = FALSE;
    g->showdown_reached = FALSE;

    // Advance dealer button
    g->dealer_seat = next_seat_with_chips(g, g->dealer_seat);

    for (i = 0; i < MAX_PLAYERS; i++) {
        Player* p = &g->players[i];
        p->bet = 0;
        p->total_in_pot = 0;
        p->has_acted = FALSE;
        p->all_in = FALSE;
        p->eval_score = 0;
        p->won_amount = 0;
        p->last_action_amt = 0;
        if (p->chips > 0) {
            p->in_hand = TRUE;
            p->folded = FALSE;
            p->last_action = ACT_NONE;
            p->hole[0] = g->deck[g->deck_pos++];
            p->hole[1] = g->deck[g->deck_pos++];
        } else {
            p->in_hand = FALSE;
            p->folded = TRUE;
            p->last_action = ACT_BUST;
            p->hole[0] = CARD_NONE;
            p->hole[1] = CARD_NONE;
        }
    }

    active_cnt = holdem_count_active_chips(g);
    if (active_cnt < 2) {
        g->hand_over = TRUE;
        return;
    }

    if (active_cnt == 2) {
        sb_seat = g->dealer_seat;
        bb_seat = next_seat_with_chips(g, sb_seat);
    } else {
        sb_seat = next_seat_with_chips(g, g->dealer_seat);
        bb_seat = next_seat_with_chips(g, sb_seat);
    }

    post_blind(g, sb_seat, g->small_blind, ACT_SB);
    post_blind(g, bb_seat, g->big_blind, ACT_BB);

    g->current_bet = g->big_blind;
    g->min_raise = g->big_blind;
    g->current_seat = next_seat_can_act(g, bb_seat);
    if (g->current_seat < 0) {
        // Everyone all-in from blinds
        g->current_seat = -1;
    }
    sprintf(g->status_msg, "HAND #%u  BLINDS %ld/%ld", g->hand_num, g->small_blind, g->big_blind);
}

static void resolve_showdown(HoldemGame* g) {
    u8 i;
    u8 not_folded = holdem_count_not_folded(g);
    s32 carry;

    g->hand_over = TRUE;
    g->street = STREET_SHOWDOWN;

    if (not_folded == 1) {
        for (i = 0; i < MAX_PLAYERS; i++) {
            if (g->players[i].in_hand && !g->players[i].folded) {
                g->players[i].chips += g->pot;
                g->players[i].won_amount = g->pot;
                g->players[i].last_action = ACT_WIN;
                sprintf(g->status_msg, "%s WINS $%ld!", g->players[i].name, g->pot);
                break;
            }
        }
        return;
    }

    g->showdown_reached = TRUE;

    // Evaluate all remaining players
    for (i = 0; i < MAX_PLAYERS; i++) {
        Player* p = &g->players[i];
        if (p->in_hand && !p->folded) {
            u8 seven[7];
            seven[0] = p->hole[0];
            seven[1] = p->hole[1];
            seven[2] = g->board[0];
            seven[3] = g->board[1];
            seven[4] = g->board[2];
            seven[5] = g->board[3];
            seven[6] = g->board[4];
            p->eval_score = eval_7cards(seven);
        }
    }

    // Side-pot distribution. A slice nobody still in the hand paid into (chips from players who folded, above
    // what everyone left had put in) is carried and goes to the best hand left at the end, so no chips vanish.
    carry = 0;
    while (1) {
        s32 min_contrib = 0x7FFFFFFF;
        bool any_left = FALSE;
        bool eligible[MAX_PLAYERS];
        s32 slice_pot = 0;
        u32 best_score = 0;
        u8 num_winners = 0;
        s8 first_winner = -1;

        for (i = 0; i < MAX_PLAYERS; i++) {
            eligible[i] = FALSE;
            if (g->players[i].total_in_pot > 0) {
                any_left = TRUE;
                if (g->players[i].total_in_pot < min_contrib) {
                    min_contrib = g->players[i].total_in_pot;
                }
            }
        }
        if (!any_left) break;

        for (i = 0; i < MAX_PLAYERS; i++) {
            if (g->players[i].total_in_pot > 0) {
                g->players[i].total_in_pot -= min_contrib;
                slice_pot += min_contrib;
                if (g->players[i].in_hand && !g->players[i].folded) {
                    eligible[i] = TRUE;
                    if (g->players[i].eval_score > best_score) {
                        best_score = g->players[i].eval_score;
                    }
                }
            }
        }

        for (i = 0; i < MAX_PLAYERS; i++) {
            if (eligible[i] && g->players[i].eval_score == best_score) {
                num_winners++;
            }
        }
        if (num_winners == 0) {
            carry += slice_pot;
            continue;
        }

        if (num_winners > 0) {
            s32 share = slice_pot / num_winners;
            s32 rem = slice_pot % num_winners;
            u8 step;
            for (step = 1; step <= MAX_PLAYERS; step++) {
                s8 s = (s8)((g->dealer_seat + step) % MAX_PLAYERS);
                if (eligible[s] && g->players[s].eval_score == best_score) {
                    s32 award = share + (rem > 0 ? 1 : 0);
                    if (rem > 0) rem--;
                    g->players[s].chips += award;
                    g->players[s].won_amount += award;
                    g->players[s].last_action = ACT_WIN;
                    if (first_winner < 0) first_winner = s;
                }
            }
        }
    }

    if (carry > 0) {
        u32 best = 0;
        u8 cnt = 0;
        for (i = 0; i < MAX_PLAYERS; i++) {
            if (g->players[i].in_hand && !g->players[i].folded && g->players[i].eval_score > best) best = g->players[i].eval_score;
        }
        for (i = 0; i < MAX_PLAYERS; i++) {
            if (g->players[i].in_hand && !g->players[i].folded && g->players[i].eval_score == best) cnt++;
        }
        if (cnt) {
            s32 share = carry / cnt;
            s32 rem = carry % cnt;
            u8 step;
            for (step = 1; step <= MAX_PLAYERS; step++) {
                s8 s = (s8)((g->dealer_seat + step) % MAX_PLAYERS);
                if (g->players[s].in_hand && !g->players[s].folded && g->players[s].eval_score == best) {
                    s32 award = share + (rem > 0 ? 1 : 0);
                    if (rem > 0) rem--;
                    g->players[s].chips += award;
                    g->players[s].won_amount += award;
                    g->players[s].last_action = ACT_WIN;
                }
            }
        }
    }

    // Build summary message for main winner(s)
    {
        s8 main_w = -1;
        s32 max_w = 0;
        u8 win_cnt = 0;
        for (i = 0; i < MAX_PLAYERS; i++) {
            if (g->players[i].won_amount > 0) {
                win_cnt++;
                if (g->players[i].won_amount > max_w) {
                    max_w = g->players[i].won_amount;
                    main_w = (s8)i;
                }
            }
        }
        if (main_w >= 0) {
            if (win_cnt > 1) {
                sprintf(g->status_msg, "SPLIT POT! %s %s",
                        g->players[main_w].name,
                        hand_category_name(g->players[main_w].eval_score));
            } else {
                sprintf(g->status_msg, "%s WINS $%ld (%s)",
                        g->players[main_w].name,
                        g->players[main_w].won_amount,
                        hand_category_name(g->players[main_w].eval_score));
            }
        }
    }
}

static bool betting_round_complete(const HoldemGame* g) {
    u8 i;
    for (i = 0; i < MAX_PLAYERS; i++) {
        const Player* p = &g->players[i];
        if (p->in_hand && !p->folded && !p->all_in) {
            if (!p->has_acted || p->bet != g->current_bet) {
                return FALSE;
            }
        }
    }
    return TRUE;
}

void holdem_advance_street(HoldemGame* g) {
    u8 i;
    if (holdem_count_not_folded(g) <= 1) {
        resolve_showdown(g);
        return;
    }

    for (i = 0; i < MAX_PLAYERS; i++) {
        g->players[i].bet = 0;
        g->players[i].has_acted = FALSE;
        if (g->players[i].in_hand && !g->players[i].folded && !g->players[i].all_in) {
            g->players[i].last_action = ACT_NONE;
            g->players[i].last_action_amt = 0;
        }
    }
    g->current_bet = 0;
    g->min_raise = g->big_blind;

    if (g->street == STREET_PREFLOP) {
        g->street = STREET_FLOP;
        g->board[0] = g->deck[g->deck_pos++];
        g->board[1] = g->deck[g->deck_pos++];
        g->board[2] = g->deck[g->deck_pos++];
        g->board_count = 3;
        sprintf(g->status_msg, "FLOP DEALT  POT $%ld", g->pot);
    } else if (g->street == STREET_FLOP) {
        g->street = STREET_TURN;
        g->board[3] = g->deck[g->deck_pos++];
        g->board_count = 4;
        sprintf(g->status_msg, "TURN DEALT  POT $%ld", g->pot);
    } else if (g->street == STREET_TURN) {
        g->street = STREET_RIVER;
        g->board[4] = g->deck[g->deck_pos++];
        g->board_count = 5;
        sprintf(g->status_msg, "RIVER DEALT  POT $%ld", g->pot);
    } else {
        resolve_showdown(g);
        return;
    }

    if (holdem_count_can_bet(g) < 2) {
        g->current_seat = -1; // Runout mode
    } else {
        g->current_seat = next_seat_can_act(g, g->dealer_seat);
    }
}

void holdem_advance_after_action(HoldemGame* g) {
    if (holdem_count_not_folded(g) <= 1) {
        resolve_showdown(g);
        return;
    }

    if (betting_round_complete(g)) {
        if (g->street == STREET_RIVER) {
            resolve_showdown(g);
        } else {
            g->current_seat = -2; // Signal UI to pause briefly then advance street
        }
        return;
    }

    g->current_seat = next_seat_can_act(g, g->current_seat);
}

void holdem_action_fold(HoldemGame* g) {
    Player* p = &g->players[g->current_seat];
    p->folded = TRUE;
    p->has_acted = TRUE;
    p->last_action = ACT_FOLD;
    p->last_action_amt = 0;
    sprintf(g->status_msg, "%s FOLDS", p->name);
}

void holdem_action_check_or_call(HoldemGame* g) {
    Player* p = &g->players[g->current_seat];
    s32 to_call = g->current_bet - p->bet;
    if (to_call <= 0) {
        p->has_acted = TRUE;
        p->last_action = ACT_CHECK;
        p->last_action_amt = 0;
        sprintf(g->status_msg, "%s CHECKS", p->name);
    } else {
        s32 paid = (p->chips <= to_call) ? p->chips : to_call;
        p->chips -= paid;
        p->bet += paid;
        p->total_in_pot += paid;
        g->pot += paid;
        p->has_acted = TRUE;
        if (p->chips == 0) {
            p->all_in = TRUE;
            p->last_action = ACT_ALLIN;
            p->last_action_amt = paid;
            sprintf(g->status_msg, "%s ALL-IN $%ld", p->name, p->bet);
        } else {
            p->last_action = ACT_CALL;
            p->last_action_amt = paid;
            sprintf(g->status_msg, "%s CALLS $%ld", p->name, paid);
        }
    }
}

void holdem_action_bet_or_raise(HoldemGame* g, s32 target_total_bet) {
    Player* p = &g->players[g->current_seat];
    s32 max_possible = p->bet + p->chips;
    s32 needed;
    u8 i;
    bool was_zero = (g->current_bet == 0);

    if (target_total_bet > max_possible) target_total_bet = max_possible;
    if (target_total_bet <= g->current_bet) {
        holdem_action_check_or_call(g);
        return;
    }

    needed = target_total_bet - p->bet;
    p->chips -= needed;
    p->bet += needed;
    p->total_in_pot += needed;
    g->pot += needed;
    p->has_acted = TRUE;

    if ((p->bet - g->current_bet) >= g->min_raise) {
        g->min_raise = p->bet - g->current_bet;
    }
    g->current_bet = p->bet;

    for (i = 0; i < MAX_PLAYERS; i++) {
        if (i != (u8)g->current_seat && g->players[i].in_hand &&
            !g->players[i].folded && !g->players[i].all_in) {
            g->players[i].has_acted = FALSE;
        }
    }

    if (p->chips == 0) {
        p->all_in = TRUE;
        p->last_action = ACT_ALLIN;
        p->last_action_amt = p->bet;
        sprintf(g->status_msg, "%s ALL-IN $%ld", p->name, p->bet);
    } else if (was_zero) {
        p->last_action = ACT_BET;
        p->last_action_amt = p->bet;
        sprintf(g->status_msg, "%s BETS $%ld", p->name, p->bet);
    } else {
        p->last_action = ACT_RAISE;
        p->last_action_amt = p->bet;
        sprintf(g->status_msg, "%s RAISES TO $%ld", p->name, p->bet);
    }
}

void holdem_action_all_in(HoldemGame* g) {
    Player* p = &g->players[g->current_seat];
    s32 max_possible = p->bet + p->chips;
    if (max_possible > g->current_bet) {
        holdem_action_bet_or_raise(g, max_possible);
    } else {
        holdem_action_check_or_call(g);
    }
}

static u8 ai_preflop_strength(const Player* p) {
    u8 r0 = card_rank(p->hole[0]);
    u8 r1 = card_rank(p->hole[1]);
    u8 s0 = card_suit(p->hole[0]);
    u8 s1 = card_suit(p->hole[1]);
    u8 hi = (r0 > r1) ? r0 : r1;
    u8 lo = (r0 > r1) ? r1 : r0;
    s16 score;

    if (r0 == r1) {
        score = 58 + (s16)hi * 3; // 58..94
    } else {
        score = 20 + (s16)hi * 2 + (s16)lo;
        if (s0 == s1) score += 7;
        if ((hi - lo) <= 2) score += 5;
        if (hi >= RANK_Q && lo >= RANK_10) score += 10;
    }
    if (score < 0) score = 0;
    if (score > 100) score = 100;
    return (u8)score;
}

static u8 ai_postflop_strength(const HoldemGame* g, const Player* p) {
    u8 cards[7];
    u32 sc;
    u8 cat;
    u8 hi;

    cards[0] = p->hole[0];
    cards[1] = p->hole[1];
    cards[2] = g->board[0];
    cards[3] = g->board[1];
    cards[4] = g->board[2];

    if (g->board_count == 3) {
        sc = eval_5cards(cards);
    } else if (g->board_count == 4) {
        cards[5] = g->board[3];
        sc = eval_6cards(cards);
    } else {
        cards[5] = g->board[3];
        cards[6] = g->board[4];
        sc = eval_7cards(cards);
    }

    cat = (u8)(sc >> 20);
    hi = (u8)((sc >> 16) & 0x0F);

    switch (cat) {
        case HAND_STRAIGHT_FLUSH: return 100;
        case HAND_FOUR_KIND:      return 98;
        case HAND_FULL_HOUSE:     return 95;
        case HAND_FLUSH:          return 90;
        case HAND_STRAIGHT:       return 86;
        case HAND_THREE_KIND:     return 78 + (hi / 4);
        case HAND_TWO_PAIR:       return 66 + (hi / 2);
        case HAND_ONE_PAIR:       return 44 + hi;
        default:                  return 18 + hi;
    }
}

void holdem_ai_step(HoldemGame* g, u32 entropy) {
    Player* p = &g->players[g->current_seat];
    s32 to_call = g->current_bet - p->bet;
    u8 strength;
    u32 r = ai_rand(entropy);
    s16 adj = 0;
    u8 bluff_pct = 5;

    if (g->street == STREET_PREFLOP) {
        strength = ai_preflop_strength(p);
    } else {
        strength = ai_postflop_strength(g, p);
    }

    switch (p->style) {
        case AI_NIT:             adj = -10; bluff_pct = 2;  break;
        case AI_TIGHT_AGGRO:     adj = -4;  bluff_pct = 8;  break;
        case AI_LOOSE_AGGRO:     adj = +10; bluff_pct = 15; break;
        case AI_CALLING_STATION: adj = +12; bluff_pct = 2;  break;
        case AI_TRICKY:          adj = +4;  bluff_pct = 18; break;
        case AI_SHARK:           adj = +2;  bluff_pct = 12; break;
        default:                 adj = 0;   bluff_pct = 7;  break;
    }

    {
        s16 eff = (s16)strength + adj + (s16)((r % 15) - 7);
        bool is_bluff = ((r >> 8) % 100) < bluff_pct;
        if (is_bluff && eff < 70) eff += 28;

        if (to_call <= 0) {
            // Can check or bet
            if (eff >= 68 || (is_bluff && g->current_bet == 0)) {
                s32 bet_amt = g->big_blind * ((eff >= 85) ? 3 : 2);
                if (bet_amt > g->pot / 2 && g->pot > g->big_blind * 2) {
                    bet_amt = (g->pot / 2 / 10) * 10;
                    if (bet_amt < g->min_raise) bet_amt = g->min_raise;
                }
                holdem_action_bet_or_raise(g, g->current_bet + bet_amt);
            } else {
                holdem_action_check_or_call(g);
            }
        } else {
            // Facing a bet
            s32 call_pct_stack = (p->chips > 0) ? (to_call * 100) / p->chips : 100;
            if (to_call > g->big_blind * 3 && eff < 55) {
                holdem_action_fold(g);
            } else if (call_pct_stack > 45 && eff < 65) {
                holdem_action_fold(g);
            } else if (eff < 36 && to_call > g->big_blind / 2) {
                holdem_action_fold(g);
            } else if (eff >= 76 && p->style != AI_CALLING_STATION &&
                       g->current_bet < g->big_blind * 8) {
                s32 raise_by = g->min_raise * ((eff >= 90) ? 2 : 1);
                holdem_action_bet_or_raise(g, g->current_bet + raise_by);
            } else {
                holdem_action_check_or_call(g);
            }
        }
    }
}
