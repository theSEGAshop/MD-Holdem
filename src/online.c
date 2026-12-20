/* online.c - MD Hold'em's online tables through the MD-Link adapter in port 2 (protocol: mdhe_proto.h). TSS Studios.
 *
 * The adapter of the player who opened the table is the dealer and runs the game; this console only shows the
 * table and sends this player's moves. Every table seat number is the dealer's; the screen turns the table round
 * so this player always sits at the bottom (seat k on screen = table seat (my seat + k) mod 8), and draws it with
 * the single player's table (ui_draw_table) from a HoldemGame filled in from the dealer's table. */
#include <genesis.h>
#include "holdem.h"
#include "ui_md.h"
#include "mdnet.h"
#include "mdlink.h"
#include "online.h"

#define LOBBY_URL1 "THESEGASHOP.GITHUB.IO/MD-HOLDEM"

enum { SCR_SEARCH = 0, SCR_NOCFG, SCR_NONET, SCR_WAIT, SCR_JOINING, SCR_LOBBY, SCR_TABLE, SCR_OVER };

static HoldemGame view;
static u8 T[MDHE_T_MAX]; static u8 Tn;
static u8 R[MDHE_I_LEN]; static bool have_R;
static u8 my_seat, my_role;
static u16 h_hand; static u8 h_c0, h_c1;
static bool dirty;
static u8 screen, shown_screen;
static u8 shown_clock;
static u8 cursor_action;
static s32 raise_amount;
static u16 sent_turn; static u16 sent_frames;
static bool leave_prompt;
static char footer[41], info[41];
static char lines[14][40];
static const char* lp[14];

/* Byte by byte through a volatile pointer: packets sit at odd addresses, and GCC (when it doesn't know the 68000
   can't read a word there) would otherwise join two byte reads into one word read: an ADDRESS ERROR. */
static u16 rd16(const u8* p) { const volatile u8* v = p; return (u16)((v[0] << 8) | v[1]); }
static s32 rd24(const u8* p) { const volatile u8* v = p; return (s32)(((u32)v[0] << 16) | ((u32)v[1] << 8) | v[2]); }
static u16 t16(u8 o) { return rd16(&T[o]); }
static s32 t24(u8 o) { return rd24(&T[o]); }
static const u8* rseat(u8 s) { return &R[MDHE_TNAME + 3 + s * (1 + MDHE_NAME)]; }
static u8 base_seat(void) { return my_seat < MDHE_SEATS ? my_seat : 0; }
static u8 to_table(u8 k) { return (u8)((base_seat() + k) % MDHE_SEATS); }
static s8 to_screen(u8 s) { return s < MDHE_SEATS ? (s8)((s + MDHE_SEATS - base_seat()) % MDHE_SEATS) : -1; }
static bool seated(void)
{
    if (!have_R || my_seat >= MDHE_SEATS) return FALSE;
    return (rseat(my_seat)[0] & (MDHE_R_HUMAN | MDHE_R_CPU)) == MDHE_R_HUMAN;
}
static void seat_name(u8 s, char* out)
{
    u8 i;
    const u8* r = rseat(s);
    for (i = 0; i < MDHE_NAME && r[1 + i]; i++) out[i] = (char)r[1 + i];
    out[i] = 0;
}

/* ---------------------------------------------------------------- the dealer's table -> a HoldemGame to draw */
static void build_view(void)
{
    u8 k, i;
    memset(&view, 0, sizeof(view));
    view.hand_num = t16(MDHE_T_HAND);
    view.street = (Street)(T[MDHE_T_STREET] & 7);
    view.hand_over = (T[MDHE_T_STREET] & 0x80) != 0;
    view.showdown_reached = (T[MDHE_T_STREET] & 0x40) != 0;
    view.dealer_seat = to_screen(T[MDHE_T_DEALER]);
    view.current_seat = to_screen(T[MDHE_T_CURRENT]);
    view.pot = t24(MDHE_T_POT);
    view.current_bet = t24(MDHE_T_CURBET);
    view.min_raise = t24(MDHE_T_MINRAISE);
    view.small_blind = t24(MDHE_T_SB);
    view.big_blind = t24(MDHE_T_BB);
    for (i = 0; i < 5; i++) {
        view.board[i] = T[MDHE_T_BOARD + i];
        if (view.board[i] < 52) view.board_count = (u8)(i + 1);
    }
    for (k = 0; k < MDHE_SEATS; k++) {
        const u8 s = to_table(k);
        const u8* q = &T[MDHE_T_HEAD + s * MDHE_T_SEAT];
        Player* p = &view.players[k];
        if (have_R && (rseat(s)[0] & MDHE_R_TAKEN)) seat_name(s, p->name);
        p->chips = rd24(&q[MDHE_TS_CHIPS]);
        p->bet = rd24(&q[MDHE_TS_BET]);
        p->won_amount = rd24(&q[MDHE_TS_WON]);
        p->last_action = (PlayerAction)q[MDHE_TS_ACT];
        p->in_hand = (q[MDHE_TS_FLAGS] & MDHE_P_IN) != 0;
        p->folded = (q[MDHE_TS_FLAGS] & MDHE_P_FOLDED) != 0;
        p->all_in = (q[MDHE_TS_FLAGS] & MDHE_P_ALLIN) != 0;
        p->style = AI_HUMAN;
        if (q[MDHE_TS_CARDS] < 52) { p->hole[0] = q[MDHE_TS_CARDS]; p->hole[1] = q[MDHE_TS_CARDS + 1]; }
        else if (k == 0 && seated() && h_hand == view.hand_num && h_c0 < 52) { p->hole[0] = h_c0; p->hole[1] = h_c1; }
        else if (k != 0 && p->in_hand && !p->folded) { p->hole[0] = 0; p->hole[1] = 0; }   /* face down */
        else { p->hole[0] = CARD_NONE; p->hole[1] = CARD_NONE; }
    }
    if (!seated()) view.players[0].name[0] = 0;
    for (i = 0; i < MDHE_STATUS_MAX && MDHE_T_STATUS + i < Tn && T[MDHE_T_STATUS + i]; i++) view.status_msg[i] = (char)T[MDHE_T_STATUS + i];
    view.status_msg[i] = 0;
}

/* ---------------------------------------------------------------- packets from the adapter */
static void table_sounds(const u8* old, const u8* nw)
{
    u8 s;
    const bool was_over = (old[MDHE_T_STREET] & 0x80) != 0, over = (nw[MDHE_T_STREET] & 0x80) != 0;
    if (over && !was_over) { sfx_play(SFX_WIN); return; }
    if (rd16(&nw[MDHE_T_HAND]) != rd16(&old[MDHE_T_HAND])) { sfx_play(SFX_DEAL); return; }
    if (nw[MDHE_T_BOARD + 2] != old[MDHE_T_BOARD + 2] || nw[MDHE_T_BOARD + 3] != old[MDHE_T_BOARD + 3] || nw[MDHE_T_BOARD + 4] != old[MDHE_T_BOARD + 4]) { sfx_play(SFX_DEAL); return; }
    for (s = 0; s < MDHE_SEATS; s++) {
        const u8 o = old[MDHE_T_HEAD + s * MDHE_T_SEAT + MDHE_TS_FLAGS], n = nw[MDHE_T_HEAD + s * MDHE_T_SEAT + MDHE_TS_FLAGS];
        if ((n & MDHE_P_FOLDED) && !(o & MDHE_P_FOLDED) && (n & MDHE_P_IN)) { sfx_play(SFX_FOLD); return; }
    }
    if (rd24(&nw[MDHE_T_POT]) > rd24(&old[MDHE_T_POT])) { sfx_play(SFX_CHIP); return; }
    if (nw[MDHE_T_CURRENT] == my_seat && old[MDHE_T_CURRENT] != my_seat) sfx_play(SFX_MOVE);
}

static void on_packet(u8 type, const u8* p, u8 n)
{
    if (type == 'T' && n >= MDHE_T_STATUS && n <= MDHE_T_MAX) {
        if (Tn && T[MDHE_T_STATE] == MDHE_TS_PLAYING) table_sounds(T, p);
        memset(T, 0, sizeof(T));
        memcpy(T, p, n); Tn = n;
        dirty = TRUE;
    } else if (type == 'I' && n == MDHE_I_LEN) {
        memcpy(R, p, n); have_R = TRUE; dirty = TRUE;
    } else if (type == 'Y' && n == 2) {
        my_seat = p[0]; my_role = p[1]; dirty = TRUE;
    } else if (type == 'H' && n == 4) {
        h_hand = rd16(p); h_c0 = p[2]; h_c1 = p[3]; dirty = TRUE;
    }
}

/* ---------------------------------------------------------------- screens */
static u8 pick_screen(void)
{
    if (!mdnet.found) return SCR_SEARCH;
    if (mdnet.state == MDHE_ST_NOCFG) return SCR_NOCFG;
    if (mdnet.state == MDHE_ST_NONET) return SCR_NONET;
    if (mdnet.state == MDHE_ST_WAIT) return SCR_WAIT;
    if (!Tn || !have_R) return SCR_JOINING;
    if (T[MDHE_T_STATE] == MDHE_TS_WAITING) return SCR_LOBBY;
    if (T[MDHE_T_STATE] == MDHE_TS_OVER) return SCR_OVER;
    return SCR_TABLE;
}

static void draw_message(u8 scr)
{
    u8 n = 0;
    const char* title = "";
    const char* foot = "B: BACK TO THE TITLE";
    switch (scr) {
    case SCR_SEARCH:
        title = "LOOKING FOR THE MD-LINK ADAPTER";
        lp[n++] = "THE ADAPTER GOES IN PORT 2";
        lp[n++] = "(PLUG IT IN WITH THE CONSOLE OFF)";
        lp[n++] = "";
        lp[n++] = "IT NEEDS ITS USB POWER, AND A";
        lp[n++] = "RECENT MD-LINK FIRMWARE.";
        break;
    case SCR_NOCFG:
        title = "ADAPTER FOUND";
        lp[n++] = mdnet.wifi ? ">WI-FI: CONNECTED" : "!WI-FI: NOT CONNECTED YET";
        lp[n++] = "";
        lp[n++] = "OPEN THE LOBBY PAGE ON A PC OR";
        lp[n++] = "PHONE, THEN OPEN A TABLE OR JOIN";
        lp[n++] = "ONE. THIS SCREEN MOVES ON BY";
        lp[n++] = "ITSELF WHEN YOU HAVE A SEAT.";
        lp[n++] = "";
        lp[n++] = ">" LOBBY_URL1;
        break;
    case SCR_NONET:
        title = "NOT ON THE MESSAGE SERVER";
        lp[n++] = mdnet.wifi ? ">WI-FI: CONNECTED" : "!WI-FI: NOT CONNECTED";
        lp[n++] = "";
        lp[n++] = mdnet.wifi ? "THE ADAPTER IS STILL REACHING" : "CHECK THE WI-FI NAME AND";
        lp[n++] = mdnet.wifi ? "THE SERVER. GIVE IT A MOMENT." : "PASSWORD IN THE ADAPTER FILE.";
        break;
    case SCR_WAIT:
        title = "WAITING FOR THE HOST";
        lp[n++] = "YOU HAVE A SEAT, BUT THE HOST'S";
        lp[n++] = "ADAPTER ISN'T ANSWERING YET.";
        lp[n++] = "";
        lp[n++] = "IT NEEDS POWER AND WI-FI; THE";
        lp[n++] = "HOST'S MEGA DRIVE CAN BE OFF.";
        break;
    default:
        title = "JOINING THE TABLE...";
        break;
    }
    ui_draw_lines(title, lp, n, foot);
}

static void draw_lobby(bool over)
{
    u8 s, n = 0;
    char nm[MDHE_NAME + 1];
    char tname[MDHE_TNAME + 1];
    const bool host = my_role == MDHE_ROLE_DEALER;
    memcpy(tname, R, MDHE_TNAME); tname[MDHE_TNAME] = 0;
    sprintf(lines[n], "TABLE: %s", tname); lp[n] = lines[n]; n++;
    if (over) {
        s32 best = -1; u8 bs = 0xFF;
        for (s = 0; s < MDHE_SEATS; s++) {
            s32 c = rd24(&T[MDHE_T_HEAD + s * MDHE_T_SEAT + MDHE_TS_CHIPS]);
            if ((rseat(s)[0] & MDHE_R_TAKEN) && c > best) { best = c; bs = s; }
        }
        if (bs < MDHE_SEATS) { seat_name(bs, nm); sprintf(lines[n], ">%s WINS THE MATCH!", bs == my_seat ? "YOU" : nm); lp[n] = lines[n]; n++; }
        sprintf(lines[n], "HANDS PLAYED: %u", t16(MDHE_T_HAND)); lp[n] = lines[n]; n++;
    }
    lp[n++] = "";
    for (s = 0; s < R[MDHE_TNAME] && s < MDHE_SEATS; s++) {
        const u8 f = rseat(s)[0];
        seat_name(s, nm);
        if (!(f & MDHE_R_TAKEN)) sprintf(lines[n], "SEAT %u  ----", s + 1);
        else {
            s32 c = rd24(&T[MDHE_T_HEAD + s * MDHE_T_SEAT + MDHE_TS_CHIPS]);
            if (over) sprintf(lines[n], "%sSEAT %u  %-5s $%ld%s", s == my_seat ? ">" : "", s + 1, nm, c, (f & MDHE_R_DEALER) ? " HOST" : "");
            else sprintf(lines[n], "%sSEAT %u  %-5s %s%s%s", s == my_seat ? ">" : "", s + 1, nm,
                         (f & MDHE_R_DEALER) ? "HOST " : "", (f & MDHE_R_CPU) ? "CPU " : "", (f & MDHE_R_AWAY) ? "(AWAY)" : "");
        }
        lp[n] = lines[n]; n++;
    }
    ui_draw_lines(over ? "MATCH OVER" : "WAITING TO DEAL", lp, n,
                  host ? (over ? "START: NEW MATCH   B: LEAVE" : "START: DEAL   B: LEAVE") :
                         (over ? "WAITING FOR THE HOST   B: LEAVE" : "THE HOST DEALS   B: LEAVE"));
}

static s32 min_raise_total(void)
{
    const Player* me = &view.players[0];
    s32 mn = view.current_bet + view.min_raise, mx = me->bet + me->chips;
    return mn > mx ? mx : mn;
}

static bool my_turn(void)
{
    return seated() && !view.hand_over && view.current_seat == 0 && T[MDHE_T_STATE] == MDHE_TS_PLAYING;
}

static void draw_table(void)
{
    const u8 clk = T[MDHE_T_CLOCK];
    const bool mine = my_turn();
    const bool controls = mine && sent_turn != t16(MDHE_T_TURN) && !leave_prompt;
    info[0] = 0;
    if (!seated()) strcpy(info, "WATCHING: YOU SIT DOWN NEXT HAND");
    else if (mine) { if (clk) sprintf(info, ">> YOUR TURN  %u", clk); else strcpy(info, ">> YOUR TURN"); }
    else if (view.current_seat > 0 && !view.hand_over) {
        if (clk) sprintf(info, "%s TO ACT  %u", view.players[view.current_seat].name, clk);
        else sprintf(info, "%s TO ACT", view.players[view.current_seat].name);
    }
    if (leave_prompt) strcpy(footer, "LEAVE THE TABLE?  A:YES  B:NO");
    else if (view.hand_over) strcpy(footer, "NEXT HAND SOON   START: LEAVE");
    else strcpy(footer, "START: LEAVE THE TABLE");
    ui_set_online(footer, info);
    if (raise_amount < min_raise_total()) raise_amount = min_raise_total();
    ui_draw_table(&view, cursor_action, raise_amount, controls);
}

static void send_action(u8 act, s32 amount)
{
    u8 p[6];
    const u16 turn = t16(MDHE_T_TURN);
    p[0] = (u8)(turn >> 8); p[1] = (u8)turn; p[2] = act;
    mdhe_put3(&p[3], (unsigned long)(amount > 0 ? amount : 0));
    if (mdnet_send('A', p, 6)) { sent_turn = turn; sent_frames = 0; }
}

/* the player's move, as in single player: L/R choose, U/D the amount, A/C do it, B folds */
static void turn_input(u16 pressed)
{
    const Player* me = &view.players[0];
    const s32 mn = min_raise_total(), mx = me->bet + me->chips;
    if (raise_amount < mn) raise_amount = mn;
    if (raise_amount > mx) raise_amount = mx;
    if (pressed & BUTTON_LEFT) { cursor_action = cursor_action == 0 ? 3 : (u8)(cursor_action - 1); sfx_play(SFX_MOVE); dirty = TRUE; }
    else if (pressed & BUTTON_RIGHT) { cursor_action = (u8)((cursor_action + 1) % 4); sfx_play(SFX_MOVE); dirty = TRUE; }
    else if (pressed & BUTTON_UP) { raise_amount += view.big_blind; if (raise_amount > mx) raise_amount = mx; cursor_action = 2; sfx_play(SFX_MOVE); dirty = TRUE; }
    else if (pressed & BUTTON_DOWN) { raise_amount -= view.big_blind; if (raise_amount < mn) raise_amount = mn; cursor_action = 2; sfx_play(SFX_MOVE); dirty = TRUE; }
    else if (pressed & BUTTON_B) { send_action(MDHE_ACT_FOLD, 0); sfx_play(SFX_FOLD); dirty = TRUE; }
    else if (pressed & (BUTTON_A | BUTTON_C)) {
        static const u8 acts[4] = { MDHE_ACT_FOLD, MDHE_ACT_CALL, MDHE_ACT_RAISE, MDHE_ACT_ALLIN };
        send_action(acts[cursor_action], cursor_action == 2 ? raise_amount : 0);
        sfx_play(cursor_action == 0 ? SFX_FOLD : SFX_CHIP);
        dirty = TRUE;
    }
}

/* ---------------------------------------------------------------- the mode */
void online_enter(void)
{
    Tn = 0; have_R = FALSE; my_seat = 0xFF; my_role = 0;
    h_hand = 0xFFFF; h_c0 = h_c1 = 0xFF;
    cursor_action = 1; raise_amount = 0;
    sent_turn = 0xFFFF; sent_frames = 0; leave_prompt = FALSE;
    screen = shown_screen = 0xFF; shown_clock = 0xFF; dirty = TRUE;
    mdlink_open();
    mdnet_init(mdlink_xfer, on_packet);
}

bool online_frame(u16 pressed)
{
    u8 last_state = mdnet.found ? mdnet.state : 0xFF;
    mdnet_frame();
    if ((mdnet.found ? mdnet.state : 0xFF) != last_state) dirty = TRUE;
    screen = pick_screen();
    if (screen != shown_screen) { dirty = TRUE; leave_prompt = FALSE; }

    if (screen == SCR_TABLE) {
        const u16 turn = t16(MDHE_T_TURN);
        if (sent_turn == turn && ++sent_frames > 600) sent_turn = 0xFFFF;     /* 10 s and nothing: let them try again */
        if (leave_prompt) {
            if (pressed & BUTTON_A) goto leave;
            if (pressed & (BUTTON_B | BUTTON_START)) { leave_prompt = FALSE; dirty = TRUE; }
        } else if (pressed & BUTTON_START) { leave_prompt = TRUE; dirty = TRUE; }
        else if (my_turn() && sent_turn != turn) turn_input(pressed);
        if (T[MDHE_T_CLOCK] != shown_clock) dirty = TRUE;
    } else if (screen == SCR_LOBBY || screen == SCR_OVER) {
        if ((pressed & BUTTON_START) && my_role == MDHE_ROLE_DEALER) { mdnet_send('G', 0, 0); sfx_play(SFX_DEAL); }
        if (pressed & BUTTON_B) goto leave;
    } else {
        if (pressed & BUTTON_B) goto leave;
    }

    if (dirty) {
        dirty = FALSE;
        shown_screen = screen;
        if (screen == SCR_TABLE) {
            const u16 turn = t16(MDHE_T_TURN);
            build_view();
            if (my_turn() && sent_turn != turn && view.players[0].chips > 0) {
                /* a fresh turn: back to CHECK/CALL at the smallest raise */
                static u16 fresh_turn = 0xFFFF;
                if (fresh_turn != turn) { fresh_turn = turn; cursor_action = 1; raise_amount = min_raise_total(); }
            }
            shown_clock = T[MDHE_T_CLOCK];
            draw_table();
        } else {
            ui_set_online(0, 0);
            if (screen == SCR_LOBBY) draw_lobby(FALSE);
            else if (screen == SCR_OVER) draw_lobby(TRUE);
            else draw_message(screen);
        }
    }
    return TRUE;

leave:
    ui_set_online(0, 0);
    mdlink_close();
    sfx_play(SFX_MOVE);
    return FALSE;
}
