/* mdhe.c - MD Hold'em online tables, the adapter's side (see mdhe_proto.h for the protocol, mdhe.h for the parts).
 * TSS Studios. Platform independent: the Pico and tests/mdhe_check.c both run it.
 *
 * Threads on the Pico: mdhe_command runs in core 1's link interrupt; everything else on core 1's loop. They share
 * two rings (one writer and one reader each) and a few single-byte flags:
 *   up    bytes from the console (written by mdhe_command, read by mdhe_console_service)
 *   down  bytes for the console  (written by mdhe_console_service, read by mdhe_command) */
#include <string.h>
#include "mdhe.h"
#include "npl_sec.h"
#include "holdem/holdem.h"

#ifndef MDHE_BARRIER
#define MDHE_BARRIER() __asm__ volatile("" ::: "memory")
#endif

mdhe_stats_t mdhe_stats;
volatile uint8_t mdhe_wifi;

static mdhe_io_t io;
static char my_id[MDHE_ID + 1];
static uint32_t now;

/* ================================================================== the table's settings (the control message) */
typedef struct {
    uint8_t kind;                    /* SK_* */
    char    id[MDHE_ID + 1];         /* a person's adapter */
    uint8_t key[MDHE_KEY];
    char    name[MDHE_NAME + 1];
} want_t;
enum { SK_EMPTY = 0, SK_HUMAN, SK_SELF };

static uint8_t role;                 /* MDHE_ROLE_* */
static uint8_t my_seat = 0xFF;
static char    room_name[SEC_ROOM_MAX + 1];
static bool    room_up;
/* seat role */
static char    dealer_id[MDHE_ID + 1];
static uint8_t seat_key[MDHE_KEY];
/* dealer role */
static char    t_name[MDHE_TNAME + 1];
static uint8_t t_seats = MDHE_SEATS, t_clock, t_every, t_cpu;
static uint32_t t_chips;
static uint16_t t_sb, t_bb;
static want_t  want[MDHE_SEATS];     /* who the page says sits where */

static bool printable(const uint8_t *p, int n)
{
    for (int i = 0; i < n && p[i]; i++) if (p[i] < 32 || p[i] > 126) return false;
    return true;
}
static void take_str(char *dst, const uint8_t *src, int n)
{
    int i;
    for (i = 0; i < n && src[i]; i++) dst[i] = (char)src[i];
    dst[i] = 0;
}
static bool hexid(const uint8_t *p)
{
    for (int i = 0; i < MDHE_ID; i++) if (!((p[i] >= '0' && p[i] <= '9') || (p[i] >= 'a' && p[i] <= 'f'))) return false;
    return true;
}

static void dealer_reset_table(void);
static void view_all_dirty(void);

bool mdhe_config(const uint8_t *pt, uint16_t n)
{
    if (n < 2) return false;
    const uint8_t r = pt[0], seat = pt[1];
    if (r == MDHE_ROLE_NONE) {
        role = MDHE_ROLE_NONE; my_seat = 0xFF;
        memset(want, 0, sizeof want);
        view_all_dirty();
        return true;
    }
    if (seat >= MDHE_SEATS) return false;
    if (r == MDHE_ROLE_SEAT) {
        if (n != 2 + MDHE_ID + MDHE_KEY || !hexid(&pt[2])) return false;
        const bool was = role == MDHE_ROLE_SEAT;
        role = MDHE_ROLE_SEAT; my_seat = seat;
        memcpy(dealer_id, &pt[2], MDHE_ID); dealer_id[MDHE_ID] = 0;
        memcpy(seat_key, &pt[2 + MDHE_ID], MDHE_KEY);
        (void)was;
        view_all_dirty();
        return true;
    }
    if (r != MDHE_ROLE_DEALER) return false;
    const uint8_t *p = &pt[2];
    if (n < 2 + MDHE_TNAME + 17) return false;
    if (!printable(p, MDHE_TNAME) || !printable(&p[MDHE_TNAME + 11], MDHE_NAME)) return false;
    const uint8_t seats = p[MDHE_TNAME], cnt = p[MDHE_TNAME + 16];
    if (seats < 2 || seats > MDHE_SEATS || seat >= seats || cnt > 7) return false;
    if (n != 2 + MDHE_TNAME + 17 + cnt * (1 + MDHE_ID + MDHE_KEY + MDHE_NAME)) return false;
    want_t w[MDHE_SEATS];
    memset(w, 0, sizeof w);
    const uint8_t *e = &p[MDHE_TNAME + 17];
    for (uint8_t i = 0; i < cnt; i++, e += 1 + MDHE_ID + MDHE_KEY + MDHE_NAME) {
        const uint8_t s = e[0];
        if (s >= seats || s == seat || w[s].kind || !hexid(&e[1]) || !printable(&e[1 + MDHE_ID + MDHE_KEY], MDHE_NAME)) return false;
        w[s].kind = SK_HUMAN;
        memcpy(w[s].id, &e[1], MDHE_ID); w[s].id[MDHE_ID] = 0;
        memcpy(w[s].key, &e[1 + MDHE_ID], MDHE_KEY);
        take_str(w[s].name, &e[1 + MDHE_ID + MDHE_KEY], MDHE_NAME);
        if (!w[s].name[0]) strcpy(w[s].name, "P?");
    }
    w[seat].kind = SK_SELF;
    take_str(w[seat].name, &p[MDHE_TNAME + 11], MDHE_NAME);
    if (!w[seat].name[0]) strcpy(w[seat].name, "HOST");
    const bool fresh = role != MDHE_ROLE_DEALER;
    take_str(t_name, p, MDHE_TNAME);
    t_seats = seats;
    t_chips = mdhe_get3(&p[MDHE_TNAME + 1]);
    t_sb = (uint16_t)(p[MDHE_TNAME + 4] << 8 | p[MDHE_TNAME + 5]);
    t_bb = (uint16_t)(p[MDHE_TNAME + 6] << 8 | p[MDHE_TNAME + 7]);
    t_clock = p[MDHE_TNAME + 8]; t_every = p[MDHE_TNAME + 9]; t_cpu = p[MDHE_TNAME + 10] ? 1 : 0;
    if (t_chips < 100) t_chips = 100;
    if (t_chips > 1000000) t_chips = 1000000;
    if (t_bb < 2) t_bb = 2;
    if (t_sb < 1 || t_sb > t_bb) t_sb = (uint16_t)(t_bb / 2);
    memcpy(want, w, sizeof want);
    role = MDHE_ROLE_DEALER; my_seat = seat;
    if (fresh) dealer_reset_table();
    view_all_dirty();
    return true;
}

bool    mdhe_active(void) { return role != MDHE_ROLE_NONE; }
uint8_t mdhe_role(void) { return role; }

/* ================================================================== what the console sees (both roles) */
static uint8_t v_T[MDHE_T_MAX]; static uint8_t v_Tn;
static uint8_t v_I[MDHE_I_LEN]; static bool v_I_ok;
static uint16_t v_hand = 0xFFFF; static uint8_t v_c0 = 0xFF, v_c1 = 0xFF;
static bool d_T, d_I, d_H, d_Y;
static uint32_t heard_dealer;        /* seat: the dealer's last table */

static void view_all_dirty(void) { d_T = v_Tn > 0; d_I = v_I_ok; d_H = true; d_Y = true; }
static void view_T(const uint8_t *t, uint8_t n)
{
    if (n == v_Tn && !memcmp(t, v_T, n)) return;
    memcpy(v_T, t, n); v_Tn = n; d_T = true;
}
static void view_I(const uint8_t *r)
{
    if (v_I_ok && !memcmp(r, v_I, MDHE_I_LEN)) return;
    memcpy(v_I, r, MDHE_I_LEN); v_I_ok = true; d_I = true;
}
static void view_H(uint16_t hand, uint8_t c0, uint8_t c1)
{
    if (hand == v_hand && c0 == v_c0 && c1 == v_c1) return;
    v_hand = hand; v_c0 = c0; v_c1 = c1; d_H = true;
}

/* ================================================================== the private messages' keys and tags */
static void tag8(const uint8_t key[MDHE_KEY], const char *label, const char *who, const uint8_t *m, uint16_t n, uint8_t out[MDHE_TAG])
{
    uint8_t t[32]; hmac_t h;
    hmac_init(&h, key, MDHE_KEY);
    hmac_update(&h, label, 4); hmac_update(&h, who, MDHE_ID); hmac_update(&h, m, n);
    hmac_final(&h, t);
    memcpy(out, t, MDHE_TAG);
}
static void card_pad(const uint8_t key[MDHE_KEY], uint8_t seat, uint16_t hand, uint8_t out[2])
{
    uint8_t t[32], sh[3] = { seat, (uint8_t)(hand >> 8), (uint8_t)hand }; hmac_t h;
    hmac_init(&h, key, MDHE_KEY);
    hmac_update(&h, "MHEC", 4); hmac_update(&h, room_name, strlen(room_name)); hmac_update(&h, sh, 3);
    hmac_final(&h, t);
    out[0] = t[0]; out[1] = t[1];
}

static bool send(const uint8_t *m, uint16_t n)
{
    if (!room_up || !io.send) return false;
    if (io.send(io.ctx, m, n)) { mdhe_stats.sent++; return true; }
    mdhe_stats.dropped++;
    return false;
}

/* ================================================================== the dealer */
enum { CK_EMPTY = 0, CK_HUMAN, CK_CPU, CK_SELF };
typedef struct {
    uint8_t  kind;
    char     id[MDHE_ID + 1];
    uint8_t  key[MDHE_KEY];
    uint32_t beat;                   /* its last 'B' */
    bool     here;                   /* its console is on the table screen */
    uint16_t have;                   /* the hand whose cards it has */
    uint32_t p_sent;                 /* when its cards last went */
    bool     act;                    /* an action waiting (for this turn) */
    uint16_t act_turn; uint8_t act_kind; uint32_t act_amt;
} cur_t;

static HoldemGame g;
static cur_t   cur[MDHE_SEATS];
static uint8_t tstate;               /* MDHE_TS_* */
static uint16_t turn;
static uint32_t next_at, deadline, last_T_at, last_I_at;
static bool    timed;                /* this turn has a deadline */
static bool    go_req;               /* the host's console said START */
static uint8_t last_T[MDHE_T_MAX]; static uint8_t last_Tn;
static uint8_t last_I[MDHE_I_LEN];
static uint8_t cpu_next;

static const char *const CPU_NAMES[] = { "REX", "LUNA", "MAC", "VERA", "KAI", "JINX", "OTTO", "ZED" };
static const AIPersonality CPU_STYLES[] = { AI_TIGHT_AGGRO, AI_LOOSE_AGGRO, AI_CALLING_STATION, AI_NIT, AI_BALANCED,
                                            AI_TRICKY, AI_SHARK, AI_BALANCED };

static uint32_t rnd(void) { return io.rand32 ? io.rand32(io.ctx) : 0x12345u; }

static void dealer_reset_table(void)
{
    holdem_init_table(&g, t_sb, t_bb, t_every);
    memset(cur, 0, sizeof cur);
    tstate = MDHE_TS_WAITING;
    turn = (uint16_t)rnd();
    go_req = false;
    last_T_at = last_I_at = 0;
    last_Tn = 0;
}

static bool self_here(void) { return now - mdhe_console_last() < 2500; }
static bool away(uint8_t s)
{
    if (cur[s].kind == CK_SELF) return !self_here();
    if (cur[s].kind != CK_HUMAN) return false;
    return !cur[s].here || now - cur[s].beat > MDHE_SEAT_AWAY;
}

/* make the seats what the page says: at once while waiting, between hands while playing */
static void seat_sync(bool boundary)
{
    for (uint8_t s = 0; s < MDHE_SEATS; s++) {
        const want_t *w = &want[s];
        cur_t *c = &cur[s];
        const bool same_person = (w->kind == SK_HUMAN && c->kind == CK_HUMAN && !strcmp(w->id, c->id)) ||
                                 (w->kind == SK_SELF && c->kind == CK_SELF);
        if (same_person) {                                       /* a new key or name: at once */
            if (w->kind == SK_HUMAN) memcpy(c->key, w->key, MDHE_KEY);
            if (strncmp(g.players[s].name, w->name, MDHE_NAME)) holdem_set_seat(&g, s, w->name, AI_HUMAN, g.players[s].chips);
            continue;
        }
        if (!boundary && tstate == MDHE_TS_PLAYING) continue;
        if (w->kind == SK_HUMAN || w->kind == SK_SELF) {          /* a person sits down (a CPU gives up its seat) */
            const uint32_t chips = t_chips;
            memset(c, 0, sizeof *c);
            c->kind = w->kind == SK_SELF ? CK_SELF : CK_HUMAN;
            if (w->kind == SK_HUMAN) { strcpy(c->id, w->id); memcpy(c->key, w->key, MDHE_KEY); c->beat = now - MDHE_SEAT_AWAY; }
            c->have = 0xFFFF;
            holdem_set_seat(&g, s, w->name, AI_HUMAN, (s32)chips);
        } else if (c->kind == CK_HUMAN || c->kind == CK_SELF) {   /* a person has left: the seat empties */
            memset(c, 0, sizeof *c);
            holdem_set_seat(&g, s, "", AI_HUMAN, 0);
        } else if (c->kind == CK_CPU && s >= t_seats) {
            memset(c, 0, sizeof *c);
            holdem_set_seat(&g, s, "", AI_HUMAN, 0);
        }
    }
}

static uint8_t seats_taken(void)
{
    uint8_t n = 0;
    for (uint8_t s = 0; s < MDHE_SEATS; s++) if (cur[s].kind != CK_EMPTY) n++;
    return n;
}

static void start_match(void)
{
    holdem_init_table(&g, t_sb, t_bb, t_every);
    for (uint8_t s = 0; s < MDHE_SEATS; s++) {
        cur_t *c = &cur[s];
        if (c->kind == CK_CPU) memset(c, 0, sizeof *c);
    }
    tstate = MDHE_TS_WAITING;                                    /* (seat_sync gives everyone new chips) */
    for (uint8_t s = 0; s < MDHE_SEATS; s++) {
        cur_t *c = &cur[s];
        if (c->kind == CK_HUMAN || c->kind == CK_SELF) holdem_set_seat(&g, s, want[s].name, AI_HUMAN, (s32)t_chips);
    }
    seat_sync(true);
    if (t_cpu) {
        for (uint8_t s = 0; s < t_seats; s++) {
            if (cur[s].kind != CK_EMPTY) continue;
            const uint8_t k = (uint8_t)(cpu_next++ % 8);
            cur[s].kind = CK_CPU;
            holdem_set_seat(&g, s, CPU_NAMES[k], CPU_STYLES[k], (s32)t_chips);
        }
    }
    tstate = MDHE_TS_PLAYING;
    g.hand_over = TRUE;
    next_at = now + 1500;
    turn++;
}

static void begin_turn(void)
{
    const int8_t s = g.current_seat;
    timed = false;
    if (s < 0) return;
    for (uint8_t i = 0; i < MDHE_SEATS; i++) cur[i].act = false;
    if (cur[(uint8_t)s].kind == CK_CPU) { next_at = now + 700 + rnd() % 700; return; }
    if (away((uint8_t)s)) { timed = true; deadline = now + MDHE_AWAY_CLOCK * 1000u; }
    else if (t_clock) { timed = true; deadline = now + t_clock * 1000u; }
}

static void after_action(void)
{
    holdem_advance_after_action(&g);
    turn++;
    mdhe_stats.actions++;
    if (g.hand_over) next_at = now + 6000;
    else if (g.current_seat < 0) next_at = now + 900;
    else begin_turn();
}

static void deal(void)
{
    uint8_t deck[52];
    for (uint8_t i = 0; i < 52; i++) deck[i] = i;
    for (uint8_t i = 51; i > 0; i--) {                           /* Fisher-Yates with the hardware's random numbers */
        const uint32_t lim = 0xFFFFFFFFu - (0xFFFFFFFFu % (uint32_t)(i + 1));
        uint32_t r;
        do r = rnd(); while (r >= lim);
        const uint8_t j = (uint8_t)(r % (uint32_t)(i + 1)), t = deck[i];
        deck[i] = deck[j]; deck[j] = t;
    }
    holdem_start_hand_deck(&g, deck);
    memset(deck, 0, sizeof deck);
    turn++;
    mdhe_stats.hands++;
    for (uint8_t s = 0; s < MDHE_SEATS; s++) cur[s].p_sent = now - 10000;
    if (g.hand_over) next_at = now + 3000;                       /* (fewer than two with chips) */
    else if (g.current_seat < 0) next_at = now + 1500;
    else begin_turn();
}

static void apply(uint8_t s, uint8_t kind, uint32_t amt)
{
    Player *p = &g.players[s];
    switch (kind) {
    case MDHE_ACT_FOLD: holdem_action_fold(&g); break;
    case MDHE_ACT_RAISE: {
        s32 mn = g.current_bet + g.min_raise, mx = p->bet + p->chips, a = (s32)amt;
        if (mn > mx) mn = mx;
        if (a < mn) a = mn;
        if (a > mx) a = mx;
        holdem_action_bet_or_raise(&g, a);
        break; }
    case MDHE_ACT_ALLIN: holdem_action_all_in(&g); break;
    default: holdem_action_check_or_call(&g); break;
    }
    after_action();
}

static void dealer_step(void)
{
    if (tstate == MDHE_TS_WAITING || tstate == MDHE_TS_OVER) {
        seat_sync(true);
        if (go_req) {
            go_req = false;
            uint8_t n = 0;
            for (uint8_t s = 0; s < t_seats; s++) if (cur[s].kind != CK_EMPTY || t_cpu) n++;
            if (n >= 2) start_match();
        }
        return;
    }
    go_req = false;
    if (g.hand_over) {
        if ((int32_t)(now - next_at) < 0) return;
        seat_sync(true);
        if (holdem_count_active_chips(&g) < 2) {                /* one player has everything (or the table emptied) */
            if (g.hand_num > 0 || seats_taken() < 2) { tstate = MDHE_TS_OVER; turn++; }
            return;
        }
        deal();
        return;
    }
    if (g.current_seat < 0) {                                    /* between streets, or running the cards out */
        if ((int32_t)(now - next_at) < 0) return;
        holdem_advance_street(&g);
        turn++;
        if (g.hand_over) next_at = now + 6000;
        else if (g.current_seat < 0) next_at = now + 1500;
        else begin_turn();
        return;
    }
    const uint8_t s = (uint8_t)g.current_seat;
    cur_t *c = &cur[s];
    if (c->kind == CK_CPU || c->kind == CK_EMPTY) {
        if ((int32_t)(now - next_at) < 0) return;
        holdem_ai_step(&g, rnd());
        after_action();
        return;
    }
    if (c->act && c->act_turn == turn) { c->act = false; apply(s, c->act_kind, c->act_amt); return; }
    if (!timed && away(s)) { timed = true; deadline = now + MDHE_AWAY_CLOCK * 1000u; }
    if (timed && (int32_t)(now - deadline) >= 0) {               /* out of time: check if it's free, else fold */
        mdhe_stats.timeouts++;
        apply(s, g.current_bet - g.players[s].bet <= 0 ? MDHE_ACT_CALL : MDHE_ACT_FOLD, 0);
    }
}

static uint8_t build_T(uint8_t *t)
{
    memset(t, 0, MDHE_T_MAX);
    t[MDHE_T_TURN] = (uint8_t)(turn >> 8); t[MDHE_T_TURN + 1] = (uint8_t)turn;
    t[MDHE_T_HAND] = (uint8_t)(g.hand_num >> 8); t[MDHE_T_HAND + 1] = (uint8_t)g.hand_num;
    t[MDHE_T_STREET] = (uint8_t)((g.street & 7) | (g.hand_over ? 0x80 : 0) | (g.showdown_reached ? 0x40 : 0));
    t[MDHE_T_STATE] = tstate;
    t[MDHE_T_DEALER] = g.hand_num ? (uint8_t)g.dealer_seat : 0xFF;
    const bool live = tstate == MDHE_TS_PLAYING && !g.hand_over && g.current_seat >= 0;
    t[MDHE_T_CURRENT] = live ? (uint8_t)g.current_seat : 0xFF;
    if (live && timed) {
        const int32_t left = (int32_t)(deadline - now);
        t[MDHE_T_CLOCK] = left <= 0 ? 1 : (uint8_t)((left + 999) / 1000 > 255 ? 255 : (left + 999) / 1000);
    }
    mdhe_put3(&t[MDHE_T_POT], (unsigned long)g.pot);
    mdhe_put3(&t[MDHE_T_CURBET], (unsigned long)g.current_bet);
    mdhe_put3(&t[MDHE_T_MINRAISE], (unsigned long)g.min_raise);
    mdhe_put3(&t[MDHE_T_SB], (unsigned long)g.small_blind);
    mdhe_put3(&t[MDHE_T_BB], (unsigned long)g.big_blind);
    for (uint8_t i = 0; i < 5; i++) t[MDHE_T_BOARD + i] = i < g.board_count ? g.board[i] : 0xFF;
    for (uint8_t s = 0; s < MDHE_SEATS; s++) {
        const Player *p = &g.players[s];
        uint8_t *q = &t[MDHE_T_HEAD + s * MDHE_T_SEAT];
        mdhe_put3(&q[MDHE_TS_CHIPS], (unsigned long)(p->chips > 0 ? p->chips : 0));
        mdhe_put3(&q[MDHE_TS_BET], (unsigned long)(p->bet > 0 ? p->bet : 0));
        mdhe_put3(&q[MDHE_TS_WON], (unsigned long)(p->won_amount > 0 ? p->won_amount : 0));
        q[MDHE_TS_ACT] = cur[s].kind == CK_EMPTY ? ACT_NONE : (uint8_t)p->last_action;
        q[MDHE_TS_FLAGS] = (uint8_t)((p->in_hand ? MDHE_P_IN : 0) | (p->folded ? MDHE_P_FOLDED : 0) | (p->all_in ? MDHE_P_ALLIN : 0));
        const bool show = g.showdown_reached && p->in_hand && !p->folded && g.hand_num;
        q[MDHE_TS_CARDS] = show ? p->hole[0] : 0xFF;
        q[MDHE_TS_CARDS + 1] = show ? p->hole[1] : 0xFF;
    }
    uint8_t n = 0;
    const char *msg = tstate == MDHE_TS_WAITING ? "WAITING FOR THE HOST TO START" :
                      tstate == MDHE_TS_OVER ? g.status_msg : g.status_msg;
    while (n < MDHE_STATUS_MAX && msg[n]) { t[MDHE_T_STATUS + n] = (uint8_t)msg[n]; n++; }
    return (uint8_t)(MDHE_T_STATUS + n);
}

static void build_I(uint8_t *r)
{
    memset(r, 0, MDHE_I_LEN);
    for (uint8_t i = 0; i < MDHE_TNAME && t_name[i]; i++) r[i] = (uint8_t)t_name[i];
    r[MDHE_TNAME] = t_seats; r[MDHE_TNAME + 1] = tstate; r[MDHE_TNAME + 2] = my_seat;
    for (uint8_t s = 0; s < MDHE_SEATS; s++) {
        uint8_t *q = &r[MDHE_TNAME + 3 + s * (1 + MDHE_NAME)];
        const cur_t *c = &cur[s];
        uint8_t f = 0;
        const char *nm = "";
        if (c->kind != CK_EMPTY) { f |= MDHE_R_TAKEN; nm = g.players[s].name; }
        else if (tstate == MDHE_TS_WAITING && want[s].kind == SK_HUMAN) { f |= MDHE_R_TAKEN | MDHE_R_HUMAN; nm = want[s].name; }
        if (c->kind == CK_HUMAN || c->kind == CK_SELF) f |= MDHE_R_HUMAN;
        if (c->kind == CK_CPU) f |= MDHE_R_CPU;
        if (c->kind == CK_SELF) f |= MDHE_R_DEALER;
        if ((c->kind == CK_HUMAN || c->kind == CK_SELF) && away(s)) f |= MDHE_R_AWAY;
        q[0] = f;
        for (uint8_t i = 0; i < MDHE_NAME && nm[i]; i++) q[1 + i] = (uint8_t)nm[i];
    }
}

static void dealer_send_cards(uint8_t s)
{
    const Player *p = &g.players[s];
    uint8_t m[2 + 5 + MDHE_TAG], pad[2];
    const uint16_t hand = g.hand_num;
    card_pad(cur[s].key, s, hand, pad);
    m[0] = 'H'; m[1] = 'P'; m[2] = s; m[3] = (uint8_t)(hand >> 8); m[4] = (uint8_t)hand;
    m[5] = (uint8_t)(p->hole[0] ^ pad[0]); m[6] = (uint8_t)(p->hole[1] ^ pad[1]);
    tag8(cur[s].key, "MHEP", my_id, m, 7, &m[7]);
    if (send(m, sizeof m)) cur[s].p_sent = now;
}

static void dealer_tick(void)
{
    dealer_step();
    mdhe_stats.table_state = tstate; mdhe_stats.seats_taken = seats_taken();
    uint8_t t[MDHE_T_MAX], r[MDHE_I_LEN];
    const uint8_t tn = build_T(t);
    build_I(r);
    /* our own console */
    view_T(t, tn); view_I(r);
    if (my_seat < MDHE_SEATS && g.players[my_seat].in_hand && tstate == MDHE_TS_PLAYING)
        view_H(g.hand_num, g.players[my_seat].hole[0], g.players[my_seat].hole[1]);
    else view_H(g.hand_num, 0xFF, 0xFF);
    /* everyone else */
    if (!room_up) return;
    if (tn != last_Tn || memcmp(t, last_T, tn) || now - last_T_at >= MDHE_TABLE_MS) {
        uint8_t m[2 + MDHE_T_MAX];
        m[0] = 'H'; m[1] = 'T'; memcpy(&m[2], t, tn);
        if (send(m, (uint16_t)(2 + tn))) { memcpy(last_T, t, tn); last_Tn = tn; last_T_at = now; }
    }
    if (memcmp(r, last_I, MDHE_I_LEN) || now - last_I_at >= MDHE_ROSTER_MS) {
        uint8_t m[2 + MDHE_I_LEN];
        m[0] = 'H'; m[1] = 'I'; memcpy(&m[2], r, MDHE_I_LEN);
        if (send(m, sizeof m)) { memcpy(last_I, r, MDHE_I_LEN); last_I_at = now; }
    }
    if (tstate == MDHE_TS_PLAYING && g.hand_num) {
        for (uint8_t s = 0; s < MDHE_SEATS; s++) {
            if (cur[s].kind != CK_HUMAN || !g.players[s].in_hand || cur[s].have == g.hand_num) continue;
            if (now - cur[s].p_sent >= 1000) dealer_send_cards(s);
        }
    }
}

static int seat_of(const char *sender)
{
    for (int s = 0; s < MDHE_SEATS; s++) if (cur[s].kind == CK_HUMAN && !strcmp(cur[s].id, sender)) return s;
    return -1;
}

static void dealer_in(const char *sender, const uint8_t *m, uint16_t n)
{
    if (n < 3 || m[0] != 'H') return;
    const int s = seat_of(sender);
    if (s < 0) return;
    uint8_t tg[MDHE_TAG];
    if (m[1] == 'A' && n == 2 + 7 + MDHE_TAG && m[2] == (uint8_t)s) {
        tag8(cur[s].key, "MHEA", sender, m, 9, tg);
        if (!sec_equal(tg, &m[9], MDHE_TAG)) { mdhe_stats.bad_tag++; return; }
        cur[s].act = true;
        cur[s].act_turn = (uint16_t)(m[3] << 8 | m[4]);
        cur[s].act_kind = m[5];
        cur[s].act_amt = (uint32_t)mdhe_get3(&m[6]);
        cur[s].beat = now;
    } else if (m[1] == 'B' && n == 2 + 4 + MDHE_TAG && m[2] == (uint8_t)s) {
        tag8(cur[s].key, "MHEB", sender, m, 6, tg);
        if (!sec_equal(tg, &m[6], MDHE_TAG)) { mdhe_stats.bad_tag++; return; }
        cur[s].beat = now;
        cur[s].here = (m[3] & 1) != 0;
        cur[s].have = (uint16_t)(m[4] << 8 | m[5]);
    }
}

/* ================================================================== a seat */
static uint32_t beat_at;
static bool    s_act; static uint16_t s_act_turn; static uint8_t s_act_kind; static uint32_t s_act_amt, s_act_at, s_act_first;

static uint16_t seat_hand(void) { return v_Tn ? (uint16_t)(v_T[MDHE_T_HAND] << 8 | v_T[MDHE_T_HAND + 1]) : 0xFFFF; }
static uint16_t seat_turn(void) { return v_Tn ? (uint16_t)(v_T[MDHE_T_TURN] << 8 | v_T[MDHE_T_TURN + 1]) : 0xFFFF; }

static void seat_send_action(void)
{
    uint8_t m[2 + 7 + MDHE_TAG];
    m[0] = 'H'; m[1] = 'A'; m[2] = my_seat; m[3] = (uint8_t)(s_act_turn >> 8); m[4] = (uint8_t)s_act_turn;
    m[5] = s_act_kind; mdhe_put3(&m[6], s_act_amt);
    tag8(seat_key, "MHEA", my_id, m, 9, &m[9]);
    if (send(m, sizeof m)) s_act_at = now;
}

static void seat_tick(void)
{
    if (!room_up) return;
    const bool here = now - mdhe_console_last() < 2500;
    if (now - beat_at >= MDHE_BEAT_MS) {
        uint8_t m[2 + 4 + MDHE_TAG];
        const uint16_t have = (v_c0 != 0xFF && v_hand == seat_hand()) ? v_hand : 0xFFFF;
        m[0] = 'H'; m[1] = 'B'; m[2] = my_seat; m[3] = here ? 1 : 0; m[4] = (uint8_t)(have >> 8); m[5] = (uint8_t)have;
        tag8(seat_key, "MHEB", my_id, m, 6, &m[6]);
        if (send(m, sizeof m)) beat_at = now;
    }
    if (s_act) {
        if (seat_turn() != s_act_turn || now - s_act_first > 10000) s_act = false;
        else if (now - s_act_at >= MDHE_RESEND_MS) seat_send_action();
    }
}

static void seat_in(const char *sender, const uint8_t *m, uint16_t n)
{
    if (n < 2 || m[0] != 'H' || strcmp(sender, dealer_id)) return;
    if (m[1] == 'T' && n >= 2 + MDHE_T_STATUS && n <= 2 + MDHE_T_MAX) {
        heard_dealer = now;
        view_T(&m[2], (uint8_t)(n - 2));
        if (v_hand != seat_hand() && v_c0 != 0xFF) view_H(seat_hand(), 0xFF, 0xFF);   /* a new hand: last hand's cards go */
    } else if (m[1] == 'I' && n == 2 + MDHE_I_LEN) {
        heard_dealer = now;
        view_I(&m[2]);
    } else if (m[1] == 'P' && n == 7 + MDHE_TAG && m[2] == my_seat) {
        uint8_t tg[MDHE_TAG], pad[2];
        tag8(seat_key, "MHEP", sender, m, 7, tg);
        if (!sec_equal(tg, &m[7], MDHE_TAG)) { mdhe_stats.bad_tag++; return; }
        const uint16_t hand = (uint16_t)(m[3] << 8 | m[4]);
        card_pad(seat_key, my_seat, hand, pad);
        const uint8_t c0 = (uint8_t)(m[5] ^ pad[0]), c1 = (uint8_t)(m[6] ^ pad[1]);
        if (c0 < 52 && c1 < 52 && c0 != c1) {
            view_H(hand, c0, c1);
            beat_at = now - MDHE_BEAT_MS;                        /* tell the dealer straight away */
        }
    }
}

/* ================================================================== the table, both roles */
void mdhe_init(const mdhe_io_t *i, const char id[MDHE_ID])
{
    io = *i;
    memcpy(my_id, id, MDHE_ID); my_id[MDHE_ID] = 0;
    role = MDHE_ROLE_NONE; my_seat = 0xFF; room_up = false; room_name[0] = 0;
    memset(&mdhe_stats, 0, sizeof mdhe_stats);
    v_Tn = 0; v_I_ok = false; v_hand = 0xFFFF; v_c0 = v_c1 = 0xFF;
}

void mdhe_room(bool up, const char *room)
{
    room_up = up;
    if (up && room && strncmp(room_name, room, SEC_ROOM_MAX)) {   /* another table */
        strncpy(room_name, room, SEC_ROOM_MAX); room_name[SEC_ROOM_MAX] = 0;
        if (role == MDHE_ROLE_DEALER) dealer_reset_table();
        v_Tn = 0; v_I_ok = false; v_hand = 0xFFFF; v_c0 = v_c1 = 0xFF; s_act = false;
        view_all_dirty();
    }
    if (up) { last_T_at = last_I_at = 0; beat_at = 0; for (int s = 0; s < MDHE_SEATS; s++) cur[s].p_sent = 0; }
}

void mdhe_room_in(const char *sender, const uint8_t *m, uint16_t n)
{
    mdhe_stats.received++;
    if (role == MDHE_ROLE_DEALER) dealer_in(sender, m, n);
    else if (role == MDHE_ROLE_SEAT) seat_in(sender, m, n);
}

static void console_up_packet(const uint8_t *p, uint8_t n);

void mdhe_tick(uint32_t now_ms)
{
    now = now_ms;
    if (role == MDHE_ROLE_DEALER) dealer_tick();
    else if (role == MDHE_ROLE_SEAT) seat_tick();
}

uint8_t mdhe_status(void)
{
    if (role == MDHE_ROLE_NONE) return MDHE_ST_NOCFG;
    if (!room_up) return MDHE_ST_NONET;
    if (role == MDHE_ROLE_SEAT && (!v_Tn || now - heard_dealer > MDHE_DEALER_GONE)) return MDHE_ST_WAIT;
    return MDHE_ST_TABLE;
}

/* the console asked for something */
static void console_up_packet(const uint8_t *p, uint8_t n)
{
    if (!n) return;
    if (p[0] == 'A' && n == 7) {
        const uint16_t t = (uint16_t)(p[1] << 8 | p[2]);
        const uint8_t k = p[3] <= MDHE_ACT_ALLIN ? p[3] : MDHE_ACT_CALL;
        const uint32_t a = (uint32_t)mdhe_get3(&p[4]);
        if (role == MDHE_ROLE_DEALER && my_seat < MDHE_SEATS) {
            cur[my_seat].act = true; cur[my_seat].act_turn = t; cur[my_seat].act_kind = k; cur[my_seat].act_amt = a;
        } else if (role == MDHE_ROLE_SEAT) {
            if (s_act && s_act_turn == t) return;                /* already going */
            s_act = true; s_act_turn = t; s_act_kind = k; s_act_amt = a; s_act_first = now;
            seat_send_action();
        }
    } else if (p[0] == 'G' && role == MDHE_ROLE_DEALER) {
        go_req = true;
    }
}

/* ================================================================== the console's link (interrupt side) */
#define UPR 256
#define DNR 2048
static uint8_t up_ring[UPR];
static volatile uint32_t up_w, up_r;
static uint8_t dn_ring[DNR];
static volatile uint32_t dn_w, dn_r;
static volatile uint8_t up_exp, up_last, dn_pend, dn_bit, clear_req, hello_seen;
static volatile uint32_t con_last;
static uint8_t pk[MDHE_PKT_MAX + 1]; static uint8_t pk_need, pk_got;

uint32_t mdhe_console_last(void) { return con_last; }

uint16_t mdhe_command(const uint8_t cmd[8], uint8_t *out, uint32_t now_ms)
{
    if (clear_req) { dn_r = dn_w; dn_pend = 0; clear_req = 0; }
    if (cmd[0] == 'M' && cmd[1] == 'D' && cmd[2] == 'H' && cmd[3] == 'E') {
        con_last = now_ms;
        up_exp = 0; up_last = 1;
        dn_r = dn_w; dn_pend = 0; dn_bit = 0;
        hello_seen = 1;
    } else if (cmd[0] == MDHE_CMD_FRAME && (uint8_t)(mdhe_sum(cmd, 7) ^ 0x5A) == cmd[7] && cmd[2] <= MDHE_UP_MAX) {
        con_last = now_ms;
        const uint8_t f = cmd[1];
        if (dn_pend && ((f & MDHE_F_ACK) ? 1 : 0) == dn_bit) { dn_r += dn_pend; dn_pend = 0; dn_bit ^= 1; }
        const uint8_t nu = cmd[2], u = (f & MDHE_F_U) ? 1 : 0;
        if (nu && u == up_exp && UPR - (up_w - up_r) >= nu) {
            for (uint8_t i = 0; i < nu; i++) up_ring[(up_w + i) % UPR] = cmd[3 + i];
            MDHE_BARRIER();
            up_w += nu; up_last = u; up_exp ^= 1;
        }
    }
    if (!dn_pend) {
        const uint32_t have = dn_w - dn_r;
        dn_pend = (uint8_t)(have > MDHE_DOWN_MAX ? MDHE_DOWN_MAX : have);
    }
    const uint8_t n = dn_pend;
    out[0] = MDHE_MAGIC;
    out[1] = (uint8_t)((mdhe_status() & 7) | (mdhe_wifi ? MDHE_S_WIFI : 0) | (dn_bit ? MDHE_S_D : 0) | (up_last ? MDHE_S_UPACK : 0));
    out[2] = n;
    out[3] = (uint8_t)(mdhe_sum(out, 3) ^ 0x5A);
    uint16_t len = MDHE_HDR;
    if (n) {
        uint8_t s = 0;
        for (uint8_t i = 0; i < n; i++) { const uint8_t b = dn_ring[(dn_r + i) % DNR]; out[len++] = b; s = (uint8_t)(s + b); }
        out[len++] = (uint8_t)(s ^ 0xA5);
    }
    while (len & 3) out[len++] = 0;
    return len;
}

/* ================================================================== the console's link (loop side) */
static bool down_put(char type, const uint8_t *p, uint8_t n)
{
    if (DNR - (dn_w - dn_r) < (uint32_t)n + 2u) return false;
    dn_ring[dn_w % DNR] = (uint8_t)(n + 1);
    dn_ring[(dn_w + 1) % DNR] = (uint8_t)type;
    for (uint8_t i = 0; i < n; i++) dn_ring[(dn_w + 2 + i) % DNR] = p[i];
    MDHE_BARRIER();
    dn_w += (uint32_t)n + 2u;
    return true;
}

void mdhe_console_begin(uint32_t now_ms)
{
    up_w = up_r = dn_w = dn_r = 0;
    up_exp = 0; up_last = 1; dn_pend = 0; dn_bit = 0; clear_req = 0; hello_seen = 0;
    pk_need = pk_got = 0;
    con_last = now_ms;
    view_all_dirty();
}

void mdhe_console_end(void) { con_last = 0; }

void mdhe_console_service(uint32_t now_ms)
{
    now = now_ms;
    if (hello_seen) { hello_seen = 0; pk_need = pk_got = 0; view_all_dirty(); }
    while (up_r != up_w) {
        const uint8_t b = up_ring[up_r % UPR];
        MDHE_BARRIER();
        up_r++;
        if (!pk_need) {
            if (b == 0 || b > MDHE_PKT_MAX) continue;
            pk_need = b; pk_got = 0;
            continue;
        }
        pk[pk_got++] = b;
        if (pk_got == pk_need) { pk_need = 0; console_up_packet(pk, pk_got); }
    }
    /* what changed, oldest kind first; nothing new is queued while the console is still taking an old table */
    if (dn_w - dn_r > 600) return;
    if (d_Y) { const uint8_t y[2] = { my_seat, role }; if (down_put('Y', y, 2)) d_Y = false; }
    if (d_I && v_I_ok) { if (down_put('I', v_I, MDHE_I_LEN)) d_I = false; }
    if (d_T && v_Tn) { if (down_put('T', v_T, v_Tn)) d_T = false; }
    if (d_H) { const uint8_t h[4] = { (uint8_t)(v_hand >> 8), (uint8_t)v_hand, v_c0, v_c1 }; if (down_put('H', h, 4)) d_H = false; }
}

/* ================================================================== the table control message's seal */
static void ctl_stream(const uint8_t key[16], const uint8_t *head, uint8_t *p, uint16_t n)
{
    for (uint16_t off = 0, blk = 0; off < n; off += 32, blk++) {
        uint8_t ks[32], b = (uint8_t)blk; hmac_t h;
        hmac_init(&h, key, 16);
        hmac_update(&h, "MHTE", 4); hmac_update(&h, &head[1], MDHE_CTL_HEAD - 1); hmac_update(&h, &b, 1);
        hmac_final(&h, ks);
        for (uint16_t i = 0; i < 32 && off + i < n; i++) p[off + i] ^= ks[i];
    }
}
static void ctl_tag(const uint8_t key[16], const char id[8], const uint8_t *m, uint16_t n, uint8_t t[32])
{
    hmac_t h;
    hmac_init(&h, key, 16);
    hmac_update(&h, "MHTT", 4); hmac_update(&h, id, 8); hmac_update(&h, m, n);
    hmac_final(&h, t);
}

bool mdhe_ctl_open(const uint8_t key[16], const char id[8], const uint8_t *m, uint16_t n, uint32_t *ctr, uint8_t *pt, uint16_t *pn)
{
    uint8_t t[32];
    if (n < MDHE_CTL_HEAD + 1 + MDHE_CTL_TAG || n > MDHE_CTL_MAX || m[0] != 'Q' || m[1] != 1) return false;
    const uint16_t len = (uint16_t)(n - MDHE_CTL_HEAD - MDHE_CTL_TAG);
    ctl_tag(key, id, m, (uint16_t)(n - MDHE_CTL_TAG), t);
    if (!sec_equal(t, &m[n - MDHE_CTL_TAG], MDHE_CTL_TAG)) return false;
    memcpy(pt, &m[MDHE_CTL_HEAD], len);
    ctl_stream(key, m, pt, len);
    *pn = len;
    *ctr = (uint32_t)m[2] << 24 | (uint32_t)m[3] << 16 | (uint32_t)m[4] << 8 | m[5];
    return true;
}

uint16_t mdhe_ctl_seal(const uint8_t key[16], const char id[8], uint32_t ctr, const uint8_t nonce[8], const uint8_t *pt, uint16_t pn, uint8_t *out)
{
    uint8_t t[32];
    out[0] = 'Q'; out[1] = 1;
    out[2] = (uint8_t)(ctr >> 24); out[3] = (uint8_t)(ctr >> 16); out[4] = (uint8_t)(ctr >> 8); out[5] = (uint8_t)ctr;
    memcpy(&out[6], nonce, 8);
    memcpy(&out[MDHE_CTL_HEAD], pt, pn);
    ctl_stream(key, out, &out[MDHE_CTL_HEAD], pn);
    ctl_tag(key, id, out, (uint16_t)(MDHE_CTL_HEAD + pn), t);
    memcpy(&out[MDHE_CTL_HEAD + pn], t, MDHE_CTL_TAG);
    return (uint16_t)(MDHE_CTL_HEAD + pn + MDHE_CTL_TAG);
}
