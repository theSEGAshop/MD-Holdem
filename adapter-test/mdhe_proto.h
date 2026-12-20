/* mdhe_proto.h - MD Hold'em (MDHE) online tables on the MD-Link adapter. TSS Studios.
 * Shared by the adapter firmware (mdhe.c), its PC test (tests/mdhe_check.c), the Mega Drive game (md-holdem's
 * src/mdlink.c, which keeps a copy of this file in inc/) and the lobby page (the same numbers in JavaScript).
 *
 * Up to 8 Mega Drives (or browser seats) at one table. The adapter of the player who opened the table is the
 * DEALER: it runs the game (holdem/holdem.c, the same engine as the Mega Drive game's single player), shuffles
 * with the Pico's hardware random numbers, deals, keeps the action clock and plays the CPU seats. Every other
 * adapter at the table is a SEAT: it passes the dealer's public table to its console, opens its player's own
 * two cards, and sends the player's actions to the dealer. The consoles only show the table and read the pad.
 *
 * ------------------------------------------------------------------ 1. console <-> adapter (port 2)
 * Lines, nibble handshake and transactions: exactly the Mega Drive Media Centre's (radio/mdmc_proto.h steps 1-4,
 * radio/mdmc_link.pio): the console sends an 8-byte COMMAND as 16 nibbles, then clocks the answer in.
 * The adapter spots the console's HELLO ("MDHE" as the first 8 nibbles) while its own link is idle, as it spots
 * MDMC's, and runs this mode until the console has been quiet for MDHE_IDLE_MS.
 *
 * Command (8 bytes):
 *   HELLO  'M' 'D' 'H' 'E' version flags 0 0
 *   FRAME  0xB6  flags  n  b0 b1 b2 b3  check
 *          flags: bit 3 ACK (the D bit of the last down-chunk the console took), bit 7 U (these up-bytes' bit)
 *          n: up-bytes in b0..b3 (0..4); check = (sum of bytes 0..6) ^ 0x5A
 * Answer: header (4 bytes), then n down-bytes and their check byte, then padding to a whole 32-bit word:
 *   [0] 0xD1  [1] state: bits 0-2 MDHE_ST_*, bit 4 Wi-Fi up, bit 6 D (this chunk's bit),
 *                        bit 7 UPACK (the U bit of the last up-bytes the adapter took)
 *   [2] n down-bytes (0..MDHE_DOWN_MAX)   [3] (sum of [0..2]) ^ 0x5A
 *   then n bytes, then (sum of those n bytes) ^ 0xA5 (only when n > 0)
 *   The console works out the length from the header: 4 + (n ? n + 1 : 0), rounded up to a multiple of 4.
 * Keeping in step: as Neo-Pool SMS (npsm_proto.h): the console drops its up-bytes only when UPACK equals the U it
 * sent them with; the adapter repeats a down-chunk (same D) until a FRAME's ACK equals that D. HELLO starts both
 * streams afresh (U = 0, D = 0, the console's "last D taken" = 1).
 *
 * The two byte streams carry packets: [length][type][payload...], length = 1 + payload (1..MDHE_PKT_MAX).
 * Adapter -> console:
 *   'Y' you:    my seat (0..7, 0xFF none), role (MDHE_ROLE_*)
 *   'I' roster: as the dealer's room message 'I' below (MDHE_I_LEN bytes)
 *   'T' table:  as the dealer's room message 'T' below
 *   'H' cards:  hand number (2), card 0, card 1 (0xFF: none this hand)
 * Console -> adapter:
 *   'A' action: turn (2), action (MDHE_ACT_*), amount (3: the total bet to raise to)
 *   'G' go:     (the dealer's own console only) start the table, or a new match after the last one ended
 *
 * ------------------------------------------------------------------ 2. adapter <-> adapter (the room)
 * All the table's adapters are in one room on the message server (neopoolmd/v1/room/<room>/<id>), each message
 * signed with the room key exactly as Neo-Pool's (npl_sec.h). The lobby page gives each adapter the room and room
 * key in its usual control message (adapter/<id>/room) and the table's details in a second one, sealed the same
 * way with the adapter's own key (adapter/<id>/table, below). Every message starts with 'H' and a kind:
 *   dealer -> everyone:
 *     'H' 'I' roster (MDHE_I_LEN)          on any change, and every MDHE_ROSTER_MS
 *     'H' 'T' table  (MDHE_T_HEAD + 13 x 8 + status text)   on any change, and every MDHE_TABLE_MS
 *   dealer -> one seat (hole cards: only that seat can open them):
 *     'H' 'P' seat hand(2) e0 e1 tag(8)    e = card ^ HMAC(seat key, "MHEC" room seat hand)[0/1]
 *                                          tag = HMAC(seat key, "MHEP" dealer-id | the 7 bytes before it), 8 bytes
 *                                          sent when the hand starts and again until the seat's 'B' says it has them
 *   seat -> dealer:
 *     'H' 'A' seat turn(2) action amount(3) tag(8)   tag = HMAC(seat key, "MHEA" seat-id | the 8 bytes before it)
 *                                          sent again every MDHE_RESEND_MS until the table's turn moves on
 *     'H' 'B' seat flags hand(2) tag(8)    flags: bit 0 the console is on the table screen. hand: the hand whose
 *                                          cards it has. tag as 'A' ("MHEB"). Every MDHE_BEAT_MS.
 * The room key lets every player's page read and sign room messages, so anything private uses the seat key that
 * only the dealer and that seat (and their two pages) know: a player can't read another's cards or act for them.
 *
 * ------------------------------------------------------------------ 3. the table control message (page -> adapter)
 * Retained on neopoolmd/v1/adapter/<id>/table, sealed with the adapter key like the room's control message
 * (npl_sec.h), with its own labels:
 *   'Q' 1 | ctr (4, big-endian) | nonce (8) | sealed plaintext | tag (16)
 *   sealed: XORed with HMAC-SHA256(adapter key, "MHTE" 1 ctr nonce block) blocks; the tag is
 *   HMAC-SHA256(adapter key, "MHTT" id | everything before the tag), cut to 16 bytes.
 * Plaintext:
 *   role (MDHE_ROLE_*) | my seat
 *   role SEAT:   dealer id (8) | seat key (16)
 *   role DEALER: table name (12, NUL-padded) | seats (2..8) | starting chips (3) | small blind (2) | big blind (2)
 *                | clock seconds (0 = none) | blind rise every N hands (0 = never) | CPU fill (0/1)
 *                | the host's name (5, NUL-padded)
 *                | count | count x { seat | id (8) | seat key (16) | name (5, NUL-padded) }   (other players only)
 *   role NONE:   nothing (left the table)
 */
#ifndef MDHE_PROTO_H
#define MDHE_PROTO_H

#define MDHE_VERSION      1
#define MDHE_CMD_FRAME    0xB6
#define MDHE_MAGIC        0xD1
#define MDHE_HDR          4
#define MDHE_DOWN_MAX     48
#define MDHE_UP_MAX       4
#define MDHE_PKT_MAX      200
#define MDHE_IDLE_MS      3000
#define MDHE_ANSWER_MAX   (MDHE_HDR + MDHE_DOWN_MAX + 1 + 3)

#define MDHE_F_ACK        0x08
#define MDHE_F_U          0x80
#define MDHE_S_WIFI       0x10
#define MDHE_S_D          0x40
#define MDHE_S_UPACK      0x80

/* the console's state line (answer byte 1, bits 0-2) */
#define MDHE_ST_NOCFG     0       /* no table: join or open one in the lobby page */
#define MDHE_ST_NONET     1       /* not on the message server (Wi-Fi or server down) */
#define MDHE_ST_WAIT      2       /* at a table, waiting for the dealer's adapter */
#define MDHE_ST_TABLE     3       /* the table is live */

#define MDHE_ROLE_NONE    0
#define MDHE_ROLE_DEALER  1
#define MDHE_ROLE_SEAT    2

#define MDHE_ACT_FOLD     0
#define MDHE_ACT_CALL     1       /* check or call */
#define MDHE_ACT_RAISE    2       /* bet or raise to the amount */
#define MDHE_ACT_ALLIN    3

#define MDHE_SEATS        8
#define MDHE_NAME         5
#define MDHE_TNAME        12
#define MDHE_KEY          16      /* a seat key */
#define MDHE_ID           8

/* the roster ('I'): table name (12) | seats | state (MDHE_TS_*) | dealer's seat | 8 x { flags | name (5) } */
#define MDHE_I_LEN        (MDHE_TNAME + 3 + MDHE_SEATS * (1 + MDHE_NAME))   /* 63 */
#define MDHE_R_TAKEN      0x01    /* someone (or a CPU) sits here */
#define MDHE_R_HUMAN      0x02
#define MDHE_R_AWAY       0x04    /* a person whose adapter or console isn't there: their turns time out quickly */
#define MDHE_R_CPU        0x08
#define MDHE_R_DEALER     0x10    /* the table's host */

#define MDHE_TS_WAITING   0       /* not started: the host presses START */
#define MDHE_TS_PLAYING   1
#define MDHE_TS_OVER      2       /* one player has every chip: the host presses START for a new match */

/* the table ('T') */
#define MDHE_T_TURN       0       /* 2: moves on with every action, street and hand (actions name it) */
#define MDHE_T_HAND       2       /* 2 */
#define MDHE_T_STREET     4       /* street 0-4 | 0x80 hand over | 0x40 showdown reached */
#define MDHE_T_STATE      5       /* MDHE_TS_* */
#define MDHE_T_DEALER     6       /* the button's seat (0xFF none) */
#define MDHE_T_CURRENT    7       /* whose turn (0xFF nobody) */
#define MDHE_T_CLOCK      8       /* seconds left on the action clock (0 none) */
#define MDHE_T_POT        9       /* 3 each: */
#define MDHE_T_CURBET     12
#define MDHE_T_MINRAISE   15
#define MDHE_T_SB         18
#define MDHE_T_BB         21
#define MDHE_T_BOARD      24      /* 5 cards (0xFF none) */
#define MDHE_T_HEAD       29
#define MDHE_T_SEAT       13      /* per seat: chips (3) bet (3) won (3) last action | flags | card 0 | card 1 */
#define MDHE_TS_CHIPS     0
#define MDHE_TS_BET       3
#define MDHE_TS_WON       6
#define MDHE_TS_ACT       9
#define MDHE_TS_FLAGS     10      /* MDHE_P_* */
#define MDHE_TS_CARDS     11      /* shown only at a showdown, else 0xFF */
#define MDHE_P_IN         0x01
#define MDHE_P_FOLDED     0x02
#define MDHE_P_ALLIN      0x04
#define MDHE_T_STATUS     (MDHE_T_HEAD + MDHE_SEATS * MDHE_T_SEAT)   /* 133: the status line, up to 36 chars */
#define MDHE_STATUS_MAX   36
#define MDHE_T_MAX        (MDHE_T_STATUS + MDHE_STATUS_MAX)          /* 169 */

/* timing (ms) */
#define MDHE_TABLE_MS     1000
#define MDHE_ROSTER_MS    3000
#define MDHE_BEAT_MS      2000
#define MDHE_RESEND_MS    500
#define MDHE_DEALER_GONE  6000    /* a seat hears nothing from the dealer this long: "waiting for the dealer" */
#define MDHE_SEAT_AWAY    8000    /* the dealer hears no beat from a seat this long: away */
#define MDHE_AWAY_CLOCK   4       /* seconds an away player gets for a turn */
#define MDHE_TAG          8

static inline unsigned char mdhe_sum(const unsigned char *p, unsigned char n)
{
    unsigned char s = 0;
    while (n--) s = (unsigned char)(s + *p++);
    return s;
}
static inline void mdhe_put3(unsigned char *p, unsigned long v) { p[0] = (unsigned char)(v >> 16); p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)v; }
static inline unsigned long mdhe_get3(const unsigned char *p)   /* (volatile: never one word read at an odd address on a 68000) */
{ const volatile unsigned char *v = p; return ((unsigned long)v[0] << 16) | ((unsigned long)v[1] << 8) | v[2]; }

#endif
