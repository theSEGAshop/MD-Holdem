/* mdhe_check.c - MD Hold'em online tables on a PC: up to 8 adapters (mdhe.c, the dealer and the seats) each with
 * its Mega Drive (md-holdem's src/mdnet.c, talking to the adapter's mdhe_command as the console would), on a
 * pretend message server that loses, repeats and delays messages. TSS Studios.
 *
 * Every adapter is its own copy of libmdhe.so (each copy has its own static state), loaded with dlopen.
 * Checks: chips are never made or lost; every player's two cards are their own (no card twice in a hand, the
 * board included) and match what the showdown shows; seats get their cards despite lost messages; actions
 * signed with the wrong seat key are refused; a seat whose console goes away is timed out and play goes on;
 * a player who joins mid-match sits down at the next hand; matches end and restart.
 *
 *   make -C tests mdhe   (or see the Makefile rule)   then   tests/mdhe_check selftest */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <dlfcn.h>
#include "../mdhe_proto.h"

typedef struct { bool (*send)(void *, const uint8_t *, uint16_t); uint32_t (*rand32)(void *); void *ctx; } io_t;
typedef struct { bool found; uint8_t state; bool wifi; uint16_t good, bad; } netst_t;
typedef struct { uint32_t sent, received, dropped, bad_tag, actions, timeouts, hands; uint8_t table_state, seats_taken; } stats_t;

typedef struct {
    void *h;
    void (*init)(const io_t *, const char *);
    bool (*config)(const uint8_t *, uint16_t);
    void (*room)(bool, const char *);
    void (*room_in)(const char *, const uint8_t *, uint16_t);
    void (*tick)(uint32_t);
    uint16_t (*command)(const uint8_t *, uint8_t *, uint32_t);
    void (*con_begin)(uint32_t);
    void (*con_service)(uint32_t);
    uint8_t (*status)(void);
    void (*net_init)(uint16_t (*)(const uint8_t *, uint8_t *, uint16_t), void (*)(uint8_t, const uint8_t *, uint8_t));
    void (*net_frame)(void);
    bool (*net_send)(uint8_t, const uint8_t *, uint8_t);
    netst_t *net;
    stats_t *stats;
    uint16_t (*seal)(const uint8_t *, const char *, uint32_t, const uint8_t *, const uint8_t *, uint16_t, uint8_t *);
    bool (*open)(const uint8_t *, const char *, const uint8_t *, uint16_t, uint32_t *, uint8_t *, uint16_t *);
    char id[9];
    uint8_t akey[16];
    io_t io;
    /* the console's view */
    uint8_t T[MDHE_T_MAX]; int Tn; uint8_t I[MDHE_I_LEN]; bool I_ok; uint8_t my_seat, role;
    uint16_t h_hand; uint8_t c0, c1;
    uint16_t acted_turn; bool acted;
    bool console_on;       /* the Mega Drive is on the table screen */
    uint32_t cards_ok;     /* hands it got its cards for */
    uint32_t cards_due;    /* hands it was dealt into */
    uint16_t due_hand;
} inst_t;

#define N 8
static inst_t A[N];
static int nA, cur_inst;
static uint32_t now, rng = 12345;
static int loss_pct = 15;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %u ms: ", now); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---------------- the pretend message server ---------------- */
typedef struct { int from; uint32_t at; uint16_t n; uint8_t m[256]; } msg_t;
static msg_t Q[20000]; static int qn;
static uint32_t total_msgs;
static bool srv_send(void *ctx, const uint8_t *m, uint16_t n)
{
    int from = (int)(intptr_t)ctx;
    total_msgs++;
    if ((int)(rnd() % 100) < loss_pct) return true;          /* lost on the way */
    int copies = rnd() % 40 == 0 ? 2 : 1;                       /* now and then twice */
    for (int k = 0; k < copies && qn < 20000; k++) {
        msg_t *q = &Q[qn++];
        q->from = from; q->at = now + 20 + rnd() % 180; q->n = n; memcpy(q->m, m, n);
    }
    return true;
}
static uint32_t hw_rand(void *ctx) { (void)ctx; return rnd(); }
static void deliver(void)
{
    for (int i = 0; i < qn;) {
        if (Q[i].at <= now) {
            msg_t q = Q[i];
            Q[i] = Q[--qn];
            for (int k = 0; k < nA; k++) if (k != q.from) A[k].room_in(A[q.from].id, q.m, q.n);
        } else i++;
    }
}

/* ---------------- the consoles ---------------- */
static uint16_t xfer(const uint8_t cmd[8], uint8_t *ans, uint16_t max)
{
    inst_t *a = &A[cur_inst];
    if (!a->console_on) return 0;
    if (rnd() % 50 == 0) return 0;                                /* a transaction lost on the cable */
    uint8_t out[MDHE_ANSWER_MAX + 8];
    uint16_t n = a->command(cmd, out, now);
    if (n > max) return 0;
    if (rnd() % 80 == 0) out[4 + rnd() % 4] ^= 0x10;            /* a nibble read wrong */
    memcpy(ans, out, n);
    return n;
}
static void on_packet(uint8_t type, const uint8_t *p, uint8_t n)
{
    inst_t *a = &A[cur_inst];
    if (type == 'T' && n >= MDHE_T_STATUS) { memset(a->T, 0, sizeof a->T); memcpy(a->T, p, n); a->Tn = n; }
    else if (type == 'I' && n == MDHE_I_LEN) { memcpy(a->I, p, n); a->I_ok = true; }
    else if (type == 'Y' && n == 2) { a->my_seat = p[0]; a->role = p[1]; }
    else if (type == 'H' && n == 4) { a->h_hand = (uint16_t)(p[0] << 8 | p[1]); a->c0 = p[2]; a->c1 = p[3]; }
}
static uint16_t T16(const uint8_t *t, int o) { return (uint16_t)(t[o] << 8 | t[o + 1]); }

static void console_play(int k)
{
    inst_t *a = &A[k];
    if (!a->console_on || !a->Tn) return;
    const uint8_t *t = a->T;
    if (a->role == MDHE_ROLE_DEALER && (t[MDHE_T_STATE] == MDHE_TS_WAITING || t[MDHE_T_STATE] == MDHE_TS_OVER) && rnd() % 120 == 0) {
        cur_inst = k; A[k].net_send('G', 0, 0);
    }
    if (t[MDHE_T_STATE] != MDHE_TS_PLAYING || t[MDHE_T_CURRENT] != a->my_seat) return;
    const uint16_t turn = T16(t, MDHE_T_TURN);
    if (a->acted && a->acted_turn == turn) return;
    if (rnd() % 30) return;                                       /* thinking */
    const uint8_t *me = &t[MDHE_T_HEAD + a->my_seat * MDHE_T_SEAT];
    uint32_t chips = (uint32_t)mdhe_get3(&me[MDHE_TS_CHIPS]), bet = (uint32_t)mdhe_get3(&me[MDHE_TS_BET]);
    uint32_t cb = (uint32_t)mdhe_get3(&t[MDHE_T_CURBET]), mr = (uint32_t)mdhe_get3(&t[MDHE_T_MINRAISE]);
    uint8_t p[6]; int r = rnd() % 100;
    p[0] = (uint8_t)(turn >> 8); p[1] = (uint8_t)turn;
    uint32_t amt = 0;
    if (r < 12) p[2] = MDHE_ACT_FOLD;
    else if (r < 75) p[2] = MDHE_ACT_CALL;
    else if (r < 97) { p[2] = MDHE_ACT_RAISE; amt = cb + mr + (rnd() % 3) * mr; if (amt > chips + bet) amt = chips + bet; }
    else p[2] = MDHE_ACT_ALLIN;
    mdhe_put3(&p[3], amt);
    cur_inst = k;
    if (a->net_send('A', p, 6)) { a->acted = true; a->acted_turn = turn; }
}

/* ---------------- the table control messages, as the page makes them ---------------- */
static uint8_t seat_key[N][16];
static uint16_t build_dealer(uint8_t *pt, int seats, uint32_t chips, int clock, int cpu, const int *humans, int nh)
{
    uint16_t n = 0;
    pt[n++] = MDHE_ROLE_DEALER; pt[n++] = 0;
    char nm[MDHE_TNAME] = "TEST TABLE"; memcpy(&pt[n], nm, MDHE_TNAME); n += MDHE_TNAME;
    pt[n++] = (uint8_t)seats; mdhe_put3(&pt[n], chips); n += 3;
    pt[n++] = 0; pt[n++] = 10; pt[n++] = 0; pt[n++] = 20;          /* blinds 10/20 */
    pt[n++] = (uint8_t)clock; pt[n++] = 5; pt[n++] = (uint8_t)cpu;
    memcpy(&pt[n], "ACE\0\0", 5); n += 5;
    pt[n++] = (uint8_t)nh;
    for (int i = 0; i < nh; i++) {
        const int k = humans[i];
        pt[n++] = (uint8_t)k; memcpy(&pt[n], A[k].id, 8); n += 8; memcpy(&pt[n], seat_key[k], 16); n += 16;
        char nm2[5] = { 'P', (char)('0' + k), 0, 0, 0 }; memcpy(&pt[n], nm2, 5); n += 5;
    }
    return n;
}
static void give(int k, const uint8_t *pt, uint16_t n)
{
    uint8_t sealed[400], back[300], nonce[8] = { 1, 2, 3, 4, 5, 6, 7, (uint8_t)k };
    uint16_t sn = A[k].seal(A[k].akey, A[k].id, 1000 + now / 1000, nonce, pt, n, sealed), bn = 0;
    uint32_t ctr;
    CHECK(A[k].open(A[k].akey, A[k].id, sealed, sn, &ctr, back, &bn) && bn == n && !memcmp(back, pt, n), "control message seal/open");
    sealed[20] ^= 1;
    CHECK(!A[k].open(A[k].akey, A[k].id, sealed, sn, &ctr, back, &bn), "a changed control message opens");
    CHECK(A[k].config(pt, n), "config refused for %d", k);
}
static void give_seat(int k, int seat)
{
    uint8_t pt[2 + 8 + 16];
    pt[0] = MDHE_ROLE_SEAT; pt[1] = (uint8_t)seat; memcpy(&pt[2], A[0].id, 8); memcpy(&pt[10], seat_key[k], 16);
    give(k, pt, sizeof pt);
}

static void load(int k, const char *lib)
{
    char path[64]; snprintf(path, sizeof path, "/tmp/libmdhe_%d.so", k);
    char cmd[256]; snprintf(cmd, sizeof cmd, "cp %s %s", lib, path); if (system(cmd)) exit(2);
    inst_t *a = &A[k];
    a->h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!a->h) { printf("dlopen: %s\n", dlerror()); exit(2); }
#define SYM(f, s) *(void **)&a->f = dlsym(a->h, s); if (!a->f) { printf("no %s\n", s); exit(2); }
    SYM(init, "mdhe_init"); SYM(config, "mdhe_config"); SYM(room, "mdhe_room"); SYM(room_in, "mdhe_room_in");
    SYM(tick, "mdhe_tick"); SYM(command, "mdhe_command"); SYM(con_begin, "mdhe_console_begin");
    SYM(con_service, "mdhe_console_service"); SYM(status, "mdhe_status"); SYM(net_init, "mdnet_init");
    SYM(net_frame, "mdnet_frame"); SYM(net_send, "mdnet_send"); SYM(net, "mdnet"); SYM(stats, "mdhe_stats");
    SYM(seal, "mdhe_ctl_seal"); SYM(open, "mdhe_ctl_open");
    snprintf(a->id, sizeof a->id, "%08x", 0xa0000000u + (unsigned)k * 0x1111u);
    for (int i = 0; i < 16; i++) { a->akey[i] = (uint8_t)rnd(); seat_key[k][i] = (uint8_t)rnd(); }
    a->io.send = srv_send; a->io.rand32 = hw_rand; a->io.ctx = (void *)(intptr_t)k;
    a->init(&a->io, a->id);
    cur_inst = k;
    a->net_init(xfer, on_packet);
    a->con_begin(0);
    a->console_on = true; a->my_seat = 0xFF; a->h_hand = 0xFFFF;
}

/* ---------------- checks on what the consoles see ---------------- */
static uint32_t total_chips = 0, checked_hands, last_hand_seen;
static void check_tables(void)
{
    const inst_t *d = &A[0];
    if (!d->Tn) return;
    const uint8_t *t = d->T;
    if (t[MDHE_T_STATE] != MDHE_TS_PLAYING) return;
    uint32_t sum = 0;
    for (int s = 0; s < 8; s++) sum += (uint32_t)mdhe_get3(&t[MDHE_T_HEAD + s * MDHE_T_SEAT + MDHE_TS_CHIPS]);
    const bool over = t[MDHE_T_STREET] & 0x80;
    const uint16_t hand = T16(t, MDHE_T_HAND);
    if (!over) sum += (uint32_t)mdhe_get3(&t[MDHE_T_POT]);
    static uint16_t lt = 0xFFFF; uint16_t tt = T16(t, MDHE_T_TURN);
    if (getenv("DBG") && tt != lt) { lt = tt; printf("%6u turn %u hand %u st %02x cur %d pot %lu sum %u |", now, tt, hand, t[MDHE_T_STREET], t[MDHE_T_CURRENT], mdhe_get3(&t[MDHE_T_POT]), sum);
        for (int s = 0; s < 8; s++) { const uint8_t *q = &t[MDHE_T_HEAD + s * MDHE_T_SEAT]; printf(" %lu/%lu/%lu a%d f%d", mdhe_get3(q), mdhe_get3(q+3), mdhe_get3(q+6), q[9], q[10]); }
        printf(" '%.36s'\n", (const char *)&t[MDHE_T_STATUS]); }
    if (hand && total_chips) CHECK(sum == total_chips, "chips %u, should be %u (hand %u)", sum, total_chips, hand);
    /* every console that has this hand's cards: no card twice, none on the board */
    uint8_t seen[52] = { 0 };
    for (int i = 0; i < 5; i++) if (t[MDHE_T_BOARD + i] < 52) seen[t[MDHE_T_BOARD + i]]++;
    for (int k = 0; k < nA; k++) {
        const inst_t *a = &A[k];
        if (a->h_hand != hand || a->c0 >= 52) continue;
        CHECK(a->c0 != a->c1, "seat %d has the same card twice", k);
        seen[a->c0]++; seen[a->c1]++;
        /* the showdown shows the same cards */
        const uint8_t *q = &t[MDHE_T_HEAD + a->my_seat * MDHE_T_SEAT];
        if (q[MDHE_TS_CARDS] < 52) {
            CHECK((q[MDHE_TS_CARDS] == a->c0 && q[MDHE_TS_CARDS + 1] == a->c1), "seat %d showed other cards than it was dealt", a->my_seat);
        }
    }
    for (int c = 0; c < 52; c++) CHECK(seen[c] <= 1, "card %d dealt twice in hand %u", c, hand);
    if (hand != last_hand_seen) { last_hand_seen = hand; checked_hands++; }
}

static void run(uint32_t until)
{
    for (; now < until; now++) {
        deliver();
        for (int k = 0; k < nA; k++) A[k].tick(now);
        if (now % 16 == 0) {
            for (int k = 0; k < nA; k++) {
                cur_inst = k;
                A[k].con_service(now);
                A[k].net_frame();
                const uint16_t hand = A[k].Tn ? T16(A[k].T, MDHE_T_HAND) : 0;
                static uint16_t last_ok[N];
                if (A[k].h_hand == hand && A[k].c0 < 52 && last_ok[k] != hand) { last_ok[k] = hand; A[k].cards_ok++; }
                if (A[k].Tn && A[k].my_seat < 8 && A[k].T[MDHE_T_STATE] == MDHE_TS_PLAYING && !(A[k].T[MDHE_T_STREET] & 0x80) &&
                    (A[k].T[MDHE_T_HEAD + A[k].my_seat * MDHE_T_SEAT + MDHE_TS_FLAGS] & MDHE_P_IN) && A[k].due_hand != hand &&
                    A[k].I_ok && (A[k].I[MDHE_TNAME + 3 + A[k].my_seat * 6] & MDHE_R_HUMAN) && !(A[k].I[MDHE_TNAME + 3 + A[k].my_seat * 6] & MDHE_R_CPU)) { A[k].due_hand = hand; A[k].cards_due++; }
                console_play(k);
            }
            check_tables();
        }
    }
}

int main(int argc, char **argv)
{
    const char *lib = argc > 2 ? argv[2] : "tests/libmdhe.so";
    if (argc < 2 || strcmp(argv[1], "selftest")) { printf("usage: mdhe_check selftest [libmdhe.so]\n"); return 2; }
    if (getenv("SEED")) rng = (uint32_t)atoi(getenv("SEED"));
    if (getenv("LOSS")) loss_pct = atoi(getenv("LOSS"));
    if (getenv("SEED")) rng = (uint32_t)atoi(getenv("SEED"));
    if (getenv("LOSS")) loss_pct = atoi(getenv("LOSS"));
    if (getenv("FULL8")) {                             /* 8 adapters: the dealer and 7 seats, every seat a person */
        nA = 8;
        for (int k = 0; k < nA; k++) load(k, lib);
        for (int k = 0; k < nA; k++) A[k].room(true, "HTESTROOM8");
        int h7[7] = { 1, 2, 3, 4, 5, 6, 7 };
        uint8_t pt8[300];
        uint16_t n8 = build_dealer(pt8, 8, 1000, 20, 0, h7, 7);
        give(0, pt8, n8);
        for (int k = 1; k < 8; k++) give_seat(k, k);
        run(5000);
        for (int k = 1; k < 8; k++) CHECK(A[k].status() == MDHE_ST_TABLE, "seat %d isn't at the table (status %d)", k, A[k].status());
        run(15000);
        CHECK(A[0].stats->table_state == MDHE_TS_PLAYING, "the table didn't start");
        total_chips = 8 * 1000;
        uint32_t t_end = now + 1800000; int overs = 0; uint8_t ls = MDHE_TS_PLAYING;
        while (now < t_end && overs < 1) {
            run(now + 1000);
            if (A[0].stats->table_state == MDHE_TS_OVER && ls != MDHE_TS_OVER) { overs++; printf("match over at %u s after %u hands\n", now / 1000, A[0].stats->hands); }
            ls = A[0].stats->table_state;
        }
        CHECK(overs == 1, "no winner in 30 minutes (%u hands)", A[0].stats->hands);
        uint32_t maxq = 0;
        for (int k = 1; k < 8; k++) { CHECK(A[k].cards_ok + 2 >= A[k].cards_due, "seat %d got its cards in only %u of %u hands", k, A[k].cards_ok, A[k].cards_due);
            printf("seat %d: cards in %u of the %u hands it played\n", k, A[k].cards_ok, A[k].cards_due); }
        (void)maxq;
        printf("%u hands, %u moves, %u timeouts, %u messages on the server (%.1f a second), %d failure(s)\n", A[0].stats->hands, A[0].stats->actions,
               A[0].stats->timeouts, total_msgs, total_msgs * 1000.0 / now, fails);
        printf(fails ? "mdhe_check: FAILED\n" : "mdhe_check: all good\n");
        return fails ? 1 : 0;
    }
    nA = 6;                                            /* the dealer, 4 seats now, 1 who joins later */
    for (int k = 0; k < nA; k++) load(k, lib);
    for (int k = 0; k < nA; k++) A[k].room(true, "HTESTROOM1");

    int humans[4] = { 1, 2, 3, 4 };
    uint8_t pt[300];
    uint16_t n = build_dealer(pt, 7, 1000, 20, 1, humans, 4);
    give(0, pt, n);
    for (int k = 1; k <= 4; k++) give_seat(k, k);
    give_seat(5, 5);                                   /* seat 5 has its control, but the host hasn't let it in yet */

    run(5000);
    CHECK(A[0].stats->table_state == MDHE_TS_WAITING || A[0].stats->table_state == MDHE_TS_PLAYING, "the table isn't waiting or playing");
    for (int k = 1; k <= 4; k++) CHECK(A[k].status() == MDHE_ST_TABLE, "seat %d isn't at the table (status %d)", k, A[k].status());
    CHECK(A[5].status() == MDHE_ST_TABLE, "seat 5 should hear the table (status %d)", A[5].status());
    for (int k = 0; k <= 4; k++) CHECK(A[k].net->found, "console %d hasn't found its adapter", k);
    /* the host starts the table: 5 people + 2 CPUs */
    run(12000);
    CHECK(A[0].stats->table_state == MDHE_TS_PLAYING, "the table didn't start");
    total_chips = 7 * 1000;
    run(60000);
    printf("after 60 s: %u hands, %u actions, %u timeouts, %u messages\n", A[0].stats->hands, A[0].stats->actions, A[0].stats->timeouts, total_msgs);
    CHECK(A[0].stats->hands >= 2, "too few hands (%u)", A[0].stats->hands);
    for (int k = 1; k <= 4; k++) CHECK(A[k].cards_ok + 1 >= A[k].cards_due, "seat %d got its cards in only %u of the %u hands it played", k, A[k].cards_ok, A[k].cards_due);

    /* a forged action for seat 2 (signed with seat 3's key) is refused */
    {
        uint32_t before = A[0].stats->bad_tag;
        uint8_t m[2 + 7 + 8] = { 'H', 'A', 2, 0, 0, MDHE_ACT_ALLIN, 0, 0, 0 };
        memset(&m[9], 0x55, 8);
        A[0].room_in(A[2].id, m, sizeof m);
        CHECK(A[0].stats->bad_tag == before + 1, "a forged action wasn't refused");
        /* and a seat can't read another seat's cards: seat 1 ignores seat 2's */
        uint16_t h = A[1].h_hand; uint8_t c = A[1].c0;
        uint8_t p[7 + 8] = { 'H', 'P', 2, 0, 1, 7, 9 };
        A[1].room_in(A[0].id, p, sizeof p);
        CHECK(A[1].h_hand == h && A[1].c0 == c, "a seat took another seat's cards");
    }

    /* seat 3's Mega Drive is switched off: its turns time out, the game goes on */
    A[3].console_on = false;
    uint32_t to = A[0].stats->timeouts, hands = A[0].stats->hands;
    run(now + 60000);
    printf("seat 3 away: %u more hands, %u timeouts\n", A[0].stats->hands - hands, A[0].stats->timeouts - to);
    CHECK(A[0].stats->hands > hands, "play stalled with seat 3 away");
    A[3].console_on = true;

    /* seat 5 joins (the host's page lets it in): it sits down at the next hand */
    total_chips = 0;                                   /* (seat 5 brings new chips and takes over a CPU's) */
    int humans2[5] = { 1, 2, 3, 4, 5 };
    n = build_dealer(pt, 7, 1000, 20, 1, humans2, 5);
    give(0, pt, n);
    run(now + 45000);
    CHECK(A[5].my_seat == 5, "seat 5's console doesn't know its seat");
    CHECK(A[0].I_ok && (A[0].I[MDHE_TNAME + 3 + 5 * 6] & MDHE_R_HUMAN), "seat 5 didn't sit down");
    /* run until a match ends; the host starts another */
    uint32_t t_end = now + 900000;
    int overs = 0; uint8_t last_state = MDHE_TS_PLAYING;
    while (now < t_end && overs < 2) {
        run(now + 1000);
        const uint8_t st = A[0].stats->table_state;
        if (st == MDHE_TS_PLAYING && last_state == MDHE_TS_OVER) total_chips = 7 * 1000;   /* a new match: 5 people, 2 CPUs */
        if (st == MDHE_TS_OVER && last_state != MDHE_TS_OVER) { overs++; printf("match over at %u s (%u hands so far)\n", now / 1000, A[0].stats->hands); }
        last_state = st;
    }
    CHECK(overs >= 1, "no match finished in 15 minutes");
    for (int k = 1; k < nA; k++) { CHECK(A[k].cards_ok + 2 >= A[k].cards_due, "seat %d got its cards in only %u of %u hands", k, A[k].cards_ok, A[k].cards_due); printf("seat %d: cards in %u of the %u hands it played\n", k, A[k].cards_ok, A[k].cards_due); }
    printf("%u hands checked, %u messages sent, %d failure(s)\n", checked_hands, total_msgs, fails);
    printf(fails ? "mdhe_check: FAILED\n" : "mdhe_check: all good\n");
    return fails ? 1 : 0;
}
