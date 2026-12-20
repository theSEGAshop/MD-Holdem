#ifndef POKER_EVAL_H
#define POKER_EVAL_H

#include <genesis.h>

#define CARD_NONE 0xFF

#define SUIT_SPADES   0
#define SUIT_HEARTS   1
#define SUIT_DIAMONDS 2
#define SUIT_CLUBS    3

#define RANK_2  0
#define RANK_3  1
#define RANK_4  2
#define RANK_5  3
#define RANK_6  4
#define RANK_7  5
#define RANK_8  6
#define RANK_9  7
#define RANK_10 8
#define RANK_J  9
#define RANK_Q  10
#define RANK_K  11
#define RANK_A  12

#define HAND_HIGH_CARD      0
#define HAND_ONE_PAIR       1
#define HAND_TWO_PAIR       2
#define HAND_THREE_KIND     3
#define HAND_STRAIGHT       4
#define HAND_FLUSH          5
#define HAND_FULL_HOUSE     6
#define HAND_FOUR_KIND      7
#define HAND_STRAIGHT_FLUSH 8

static inline u8 card_rank(u8 card) { return card % 13; }
static inline u8 card_suit(u8 card) { return card / 13; }
static inline u8 make_card(u8 rank, u8 suit) { return (u8)(suit * 13 + rank); }

u32 eval_5cards(const u8 c[5]);
u32 eval_7cards(const u8 c[7]);
u32 eval_6cards(const u8 c[6]);
const char* hand_category_name(u32 score);
char rank_to_char(u8 rank);

void deck_init_shuffle(u8 deck[52], u32 seed);

#endif
