#include "poker_eval.h"

static u32 rng_state = 0x12345678;

static u32 next_rand(void) {
    u32 x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x ? x : 0xA5A5A5A5;
    return rng_state;
}

void deck_init_shuffle(u8 deck[52], u32 seed) {
    u16 i;
    if (seed != 0) {
        rng_state ^= seed;
        next_rand();
    }
    for (i = 0; i < 52; i++) {
        deck[i] = (u8)i;
    }
    for (i = 51; i > 0; i--) {
        u16 j = (u16)(next_rand() % (i + 1));
        u8 tmp = deck[i];
        deck[i] = deck[j];
        deck[j] = tmp;
    }
}

u32 eval_5cards(const u8 c[5]) {
    u8 rank_cnt[13] = {0};
    u8 suit_cnt[4] = {0};
    s16 r;
    u16 i;
    bool is_flush = FALSE;
    bool is_straight = FALSE;
    u8 straight_high = 0;

    s16 quad_rank = -1;
    s16 trip_rank = -1;
    s16 pair_ranks[2] = {-1, -1};
    u8 num_pairs = 0;
    u8 kickers[5] = {0};
    u8 num_kickers = 0;

    for (i = 0; i < 5; i++) {
        u8 rk = card_rank(c[i]);
        u8 st = card_suit(c[i]);
        rank_cnt[rk]++;
        suit_cnt[st]++;
    }

    for (i = 0; i < 4; i++) {
        if (suit_cnt[i] == 5) {
            is_flush = TRUE;
            break;
        }
    }

    // Check straight (highest to lowest)
    for (r = 12; r >= 4; r--) {
        if (rank_cnt[r] == 1 && rank_cnt[r - 1] == 1 && rank_cnt[r - 2] == 1 &&
            rank_cnt[r - 3] == 1 && rank_cnt[r - 4] == 1) {
            is_straight = TRUE;
            straight_high = (u8)r;
            break;
        }
    }
    // Wheel straight: A-2-3-4-5
    if (!is_straight && rank_cnt[12] == 1 && rank_cnt[0] == 1 &&
        rank_cnt[1] == 1 && rank_cnt[2] == 1 && rank_cnt[3] == 1) {
        is_straight = TRUE;
        straight_high = RANK_5;
    }

    if (is_flush && is_straight) {
        return ((u32)HAND_STRAIGHT_FLUSH << 20) | ((u32)straight_high << 16);
    }

    for (r = 12; r >= 0; r--) {
        u8 cnt = rank_cnt[r];
        if (cnt == 4) {
            quad_rank = r;
        } else if (cnt == 3) {
            trip_rank = r;
        } else if (cnt == 2) {
            if (num_pairs < 2) {
                pair_ranks[num_pairs++] = r;
            }
        } else if (cnt == 1) {
            if (num_kickers < 5) {
                kickers[num_kickers++] = (u8)r;
            }
        }
    }

    if (quad_rank >= 0) {
        return ((u32)HAND_FOUR_KIND << 20) | ((u32)quad_rank << 16) | ((u32)kickers[0] << 12);
    }
    if (trip_rank >= 0 && num_pairs == 1) {
        return ((u32)HAND_FULL_HOUSE << 20) | ((u32)trip_rank << 16) | ((u32)pair_ranks[0] << 12);
    }
    if (is_flush) {
        return ((u32)HAND_FLUSH << 20) | ((u32)kickers[0] << 16) | ((u32)kickers[1] << 12) |
               ((u32)kickers[2] << 8) | ((u32)kickers[3] << 4) | (u32)kickers[4];
    }
    if (is_straight) {
        return ((u32)HAND_STRAIGHT << 20) | ((u32)straight_high << 16);
    }
    if (trip_rank >= 0) {
        return ((u32)HAND_THREE_KIND << 20) | ((u32)trip_rank << 16) |
               ((u32)kickers[0] << 12) | ((u32)kickers[1] << 8);
    }
    if (num_pairs == 2) {
        return ((u32)HAND_TWO_PAIR << 20) | ((u32)pair_ranks[0] << 16) |
               ((u32)pair_ranks[1] << 12) | ((u32)kickers[0] << 8);
    }
    if (num_pairs == 1) {
        return ((u32)HAND_ONE_PAIR << 20) | ((u32)pair_ranks[0] << 16) |
               ((u32)kickers[0] << 12) | ((u32)kickers[1] << 8) | ((u32)kickers[2] << 4);
    }

    return ((u32)HAND_HIGH_CARD << 20) | ((u32)kickers[0] << 16) | ((u32)kickers[1] << 12) |
           ((u32)kickers[2] << 8) | ((u32)kickers[3] << 4) | (u32)kickers[4];
}

u32 eval_6cards(const u8 c[6]) {
    u32 best = 0;
    u8 sub[5];
    u8 skip, i, k;
    for (skip = 0; skip < 6; skip++) {
        k = 0;
        for (i = 0; i < 6; i++) {
            if (i != skip) sub[k++] = c[i];
        }
        u32 sc = eval_5cards(sub);
        if (sc > best) best = sc;
    }
    return best;
}

u32 eval_7cards(const u8 c[7]) {
    u32 best = 0;
    u8 sub[5];
    u8 i, j, m, k;
    for (i = 0; i < 7; i++) {
        for (j = i + 1; j < 7; j++) {
            k = 0;
            for (m = 0; m < 7; m++) {
                if (m != i && m != j) {
                    sub[k++] = c[m];
                }
            }
            u32 sc = eval_5cards(sub);
            if (sc > best) best = sc;
        }
    }
    return best;
}

const char* hand_category_name(u32 score) {
    u8 cat = (u8)(score >> 20);
    u8 hi = (u8)((score >> 16) & 0x0F);
    switch (cat) {
        case HAND_STRAIGHT_FLUSH:
            return (hi == RANK_A) ? "ROYAL FLUSH" : "STR FLUSH";
        case HAND_FOUR_KIND:  return "4 OF A KIND";
        case HAND_FULL_HOUSE: return "FULL HOUSE";
        case HAND_FLUSH:      return "FLUSH";
        case HAND_STRAIGHT:   return "STRAIGHT";
        case HAND_THREE_KIND: return "3 OF A KIND";
        case HAND_TWO_PAIR:   return "TWO PAIR";
        case HAND_ONE_PAIR:   return "ONE PAIR";
        default:              return "HIGH CARD";
    }
}

char rank_to_char(u8 rank) {
    static const char chars[13] = {
        '2', '3', '4', '5', '6', '7', '8', '9', 'T', 'J', 'Q', 'K', 'A'
    };
    return (rank < 13) ? chars[rank] : '?';
}
