/* mdhe_bridge.c - one MD-Link adapter running MD Hold'em (mdhe.c) with its Mega Drive (md-holdem's mdnet.c, played by a
 * bot), for the lobby page's test (md-holdem's tests/web_table_test.mjs). It stands in for the Pico's core 0: the test
 * passes it what the message server delivers on adapter/<id>/room, adapter/<id>/table and room/<room>/+, and it prints
 * what the adapter publishes to its room (signed with the room key, as main.c does). TSS Studios.
 *
 *   mdhe_bridge <adapter id> <adapter key, 32 hex>
 *   stdin:  ctl <hex> | tbl <hex> | in <sender id> <hex> | quit
 *   stdout: room <room>   (joined: subscribe room/<room>/+)
 *           out <hex>     (publish to room/<room>/<id>)
 *           log ...       (state, for the test's eyes) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <poll.h>
#include <time.h>
#include <unistd.h>
#include "../mdhe.h"
#include "../npl_sec.h"
#include "mdnet.h"

static char id[9]; static uint8_t akey[16];
static char room[SEC_ROOM_MAX + 1]; static uint8_t rk[SEC_ROOM_KEY]; static bool have_room;
static uint32_t ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
static uint32_t rng = 777;
static uint32_t rnd(void *c) { (void)c; rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static void hex_out(const char *tag, const uint8_t *m, size_t n)
{
    printf("%s ", tag);
    for (size_t i = 0; i < n; i++) printf("%02x", m[i]);
    printf("\n"); fflush(stdout);
}
static bool room_send(void *c, const uint8_t *m, uint16_t n)
{
    (void)c;
    if (!have_room) return false;
    uint8_t s[300];
    memcpy(s, m, n);
    sec_room_tag(rk, id, m, n, &s[n]);
    hex_out("out", s, n + SEC_TAG);
    return true;
}
static size_t unhex(const char *h, uint8_t *out, size_t max)
{
    size_t n = 0;
    while (h[0] && h[1] && n < max) { unsigned v; if (sscanf(h, "%2x", &v) != 1) break; out[n++] = (uint8_t)v; h += 2; }
    return n;
}

/* the console */
static uint8_t T[MDHE_T_MAX]; static int Tn; static uint8_t my_seat = 0xFF, my_role; static uint16_t acted = 0xFFFF;
static uint16_t xfer(const uint8_t cmd[8], uint8_t *ans, uint16_t max) { uint8_t o[80]; uint16_t n = mdhe_command(cmd, o, ms()); if (n > max) return 0; memcpy(ans, o, n); return n; }
static void pk(uint8_t t, const uint8_t *p, uint8_t n)
{
    if (t == 'T') { memset(T, 0, sizeof T); memcpy(T, p, n); Tn = n; }
    else if (t == 'Y') { my_seat = p[0]; my_role = p[1]; }
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: mdhe_bridge id key\n"); return 2; }
    strncpy(id, argv[1], 8); id[8] = 0;
    unhex(argv[2], akey, 16);
    rng ^= (uint32_t)getpid();
    setvbuf(stdin, NULL, _IONBF, 0);                   /* (poll() only sees what stdio hasn't read ahead yet) */
    static const mdhe_io_t io = { room_send, rnd, 0 };
    mdhe_init(&io, id);
    mdnet_init(xfer, pk);
    mdhe_console_begin(ms());
    char line[4096];
    uint32_t next_frame = ms(), last_log = 0, gos = 0;
    for (;;) {
        struct pollfd pf = { 0, POLLIN, 0 };
        if (poll(&pf, 1, 2) > 0) {
            if (!fgets(line, sizeof line, stdin)) break;
            line[strcspn(line, "\r\n")] = 0;
            uint8_t b[1024]; size_t n;
            if (!strncmp(line, "ctl ", 4)) {
                n = unhex(line + 4, b, sizeof b);
                uint32_t ctr; char r[SEC_ROOM_MAX + 1]; uint8_t k[SEC_ROOM_KEY];
                if (n && sec_ctl_open(akey, id, b, n, &ctr, r, k)) {
                    strcpy(room, r); memcpy(rk, k, sizeof rk); have_room = r[0] != 0;
                    mdhe_room(have_room, room);
                    printf("room %s\n", room); fflush(stdout);
                } else if (n) printf("log a room control that doesn't open\n");
            } else if (!strncmp(line, "tbl ", 4)) {
                n = unhex(line + 4, b, sizeof b);
                uint8_t pt[MDHE_CTL_PT + 16]; uint16_t pn = 0; uint32_t ctr;
                if (!n) { pt[0] = 0; pt[1] = 0; pn = 2; }
                else if (!mdhe_ctl_open(akey, id, b, (uint16_t)n, &ctr, pt, &pn)) { printf("log a table control that doesn't open\n"); fflush(stdout); continue; }
                printf("log table control: %s\n", mdhe_config(pt, pn) ? "taken" : "REFUSED"); fflush(stdout);
            } else if (!strncmp(line, "in ", 3) && strlen(line) > 12) {
                char sender[9]; memcpy(sender, line + 3, 8); sender[8] = 0;
                n = unhex(line + 12, b, sizeof b);
                if (!strcmp(sender, id)) continue;
                if (n > SEC_TAG && have_room && sec_room_verify(rk, sender, b, n)) mdhe_room_in(sender, b, (uint16_t)(n - SEC_TAG));
            } else if (!strcmp(line, "quit")) break;
        }
        const uint32_t now = ms();
        mdhe_tick(now);
        if ((int32_t)(now - next_frame) >= 0) {
            next_frame = now + 16;
            mdhe_console_service(now);
            mdnet_frame();
            if (Tn) {
                if (my_role == MDHE_ROLE_DEALER && T[MDHE_T_STATE] != MDHE_TS_PLAYING && gos < 50 && rnd(0) % 60 == 0) { mdnet_send('G', 0, 0); gos++; }
                const uint16_t turn = (uint16_t)(T[0] << 8 | T[1]);
                if (T[MDHE_T_STATE] == MDHE_TS_PLAYING && T[MDHE_T_CURRENT] == my_seat && acted != turn && rnd(0) % 20 == 0) {
                    uint8_t p[6] = { (uint8_t)(turn >> 8), (uint8_t)turn, MDHE_ACT_CALL, 0, 0, 0 };
                    if (mdnet_send('A', p, 6)) acted = turn;
                }
            }
        }
        if (now - last_log > 1000) {
            last_log = now;
            printf("log status %u role %u seat %u state %d hand %d hands %u actions %u bad %u\n", mdhe_status(), mdhe_role(), my_seat,
                   Tn ? T[MDHE_T_STATE] : -1, Tn ? (T[2] << 8 | T[3]) : -1, mdhe_stats.hands, mdhe_stats.actions, mdhe_stats.bad_tag);
            fflush(stdout);
        }
    }
    return 0;
}
