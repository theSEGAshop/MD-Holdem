/* mdhe.h - MD Hold'em online tables, the adapter's side (mdhe.c; the protocol: mdhe_proto.h). TSS Studios.
 * Platform independent: the Pico (pico/main.c, radio/radio_pico.c) and the PC test (tests/mdhe_check.c) run it.
 *
 * Two halves:
 *   the table   mdhe_config / mdhe_room / mdhe_room_in / mdhe_tick: the dealer (runs the game) or a seat (passes
 *               the dealer's table on). Runs on core 1's loop whatever the console is doing, so a dealer keeps
 *               its table going while its own Mega Drive is switched off or playing something else.
 *   the console mdhe_command (core 1's link interrupt) and mdhe_console_service (core 1's loop), only while the
 *               Mega Drive game is talking to the adapter (radio_pico.c's mdhe_core1). */
#ifndef MDHE_H
#define MDHE_H
#include <stdint.h>
#include <stdbool.h>
#include "mdhe_proto.h"

typedef struct {
    bool     (*send)(void *ctx, const uint8_t *m, uint16_t n);   /* to the room (the caller signs it); false: not now */
    uint32_t (*rand32)(void *ctx);                                 /* good random numbers (the deck) */
    void      *ctx;
} mdhe_io_t;

void     mdhe_init(const mdhe_io_t *io, const char my_id[MDHE_ID]);
/* the opened table control message (its plaintext, mdhe_proto.h section 3); false: not a valid one */
bool     mdhe_config(const uint8_t *pt, uint16_t n);
bool     mdhe_active(void);                 /* at a table (dealer or seat): the room is the table's */
uint8_t  mdhe_role(void);
void     mdhe_room(bool up, const char *room);             /* in the room (its name) / out of it */
void     mdhe_room_in(const char *sender, const uint8_t *m, uint16_t n);   /* a signed-and-checked room message */
void     mdhe_tick(uint32_t now_ms);        /* often */
uint8_t  mdhe_status(void);                 /* MDHE_ST_* */

/* the console */
uint16_t mdhe_command(const uint8_t cmd[8], uint8_t *out, uint32_t now_ms);   /* interrupt: the command -> answer */
void     mdhe_console_begin(uint32_t now_ms);
void     mdhe_console_service(uint32_t now_ms);          /* loop */
void     mdhe_console_end(void);
uint32_t mdhe_console_last(void);           /* the console's last good command (ms) */
extern volatile uint8_t mdhe_wifi;          /* Wi-Fi up (for the console's state byte) */

/* the seal of the table control message (also for the tests and the page's cross-check) */
#define MDHE_CTL_HEAD 14
#define MDHE_CTL_TAG  16
#define MDHE_CTL_PT   (2 + MDHE_TNAME + 17 + 7 * (1 + MDHE_ID + MDHE_KEY + MDHE_NAME))   /* 241 */
#define MDHE_CTL_MAX  (MDHE_CTL_HEAD + MDHE_CTL_PT + MDHE_CTL_TAG)
bool     mdhe_ctl_open(const uint8_t key[16], const char id[8], const uint8_t *m, uint16_t n,
                       uint32_t *ctr, uint8_t *pt, uint16_t *pn);
uint16_t mdhe_ctl_seal(const uint8_t key[16], const char id[8], uint32_t ctr, const uint8_t nonce[8],
                       const uint8_t *pt, uint16_t pn, uint8_t *out);

/* for the serial log and the tests */
typedef struct {
    uint32_t sent, received, dropped, bad_tag, actions, timeouts, hands;
    uint8_t  table_state, seats_taken;
} mdhe_stats_t;
extern mdhe_stats_t mdhe_stats;
#endif
