/* mdnet.c - MD Hold'em's side of the MD-Link adapter's table link (see mdnet.h, mdhe_proto.h). TSS Studios. */
#include "mdnet.h"

MdNetStatus mdnet;

static mdnet_xfer_fn xfer;
static mdnet_packet_fn on_pk;
static bool synced;
static u8 fails, wait_frames;
/* up: bytes queued for the adapter */
#define UPQ 128
static u8 upq[UPQ];
static u8 up_head, up_count, up_sent, up_bit;
/* down */
static u8 last_d;
static u8 pk[MDHE_PKT_MAX];
static u8 pk_need, pk_got;
static u8 ans[MDHE_ANSWER_MAX + 4];

void mdnet_init(mdnet_xfer_fn x, mdnet_packet_fn p)
{
    xfer = x; on_pk = p;
    synced = FALSE; fails = 0; wait_frames = 0;
    up_head = up_count = up_sent = 0; up_bit = 0;
    last_d = 1; pk_need = pk_got = 0;
    mdnet.found = FALSE; mdnet.state = 0; mdnet.wifi = FALSE; mdnet.good = mdnet.bad = 0;
}

bool mdnet_send(u8 type, const u8* p, u8 n)
{
    u8 i, need = (u8)(n + 2);
    if (n + 1 > MDHE_PKT_MAX || UPQ - up_count < need) return FALSE;
    upq[(u8)(up_head + up_count) % UPQ] = (u8)(n + 1); up_count++;
    upq[(u8)(up_head + up_count) % UPQ] = type; up_count++;
    for (i = 0; i < n; i++) { upq[(u8)(up_head + up_count) % UPQ] = p[i]; up_count++; }
    return TRUE;
}

static void down_byte(u8 b)
{
    if (!pk_need) {
        if (b == 0 || b > MDHE_PKT_MAX) return;
        pk_need = b; pk_got = 0;
        return;
    }
    pk[pk_got++] = b;
    if (pk_got == pk_need) {
        pk_need = 0;
        if (on_pk) on_pk(pk[0], &pk[1], (u8)(pk_got - 1));
    }
}

static bool header_ok(u16 got)
{
    return got >= MDHE_HDR && ans[0] == MDHE_MAGIC && (u8)(mdhe_sum(ans, 3) ^ 0x5A) == ans[3] && ans[2] <= MDHE_DOWN_MAX;
}

static void failed(void)
{
    mdnet.bad++;
    wait_frames = 3;                       /* TR stays high a while: the adapter starts afresh */
    if (++fails >= 20) { synced = FALSE; mdnet.found = FALSE; fails = 20; }
}

void mdnet_frame(void)
{
    u8 cmd[8];
    u16 got;
    u8 i, n;
    if (!xfer) return;
    if (wait_frames) { wait_frames--; return; }
    if (!synced) {
        cmd[0] = 'M'; cmd[1] = 'D'; cmd[2] = 'H'; cmd[3] = 'E'; cmd[4] = MDHE_VERSION; cmd[5] = 0; cmd[6] = 0; cmd[7] = 0;
        got = xfer(cmd, ans, sizeof(ans));
        if (!header_ok(got)) { failed(); if (!mdnet.found) wait_frames = 10; return; }
        synced = TRUE; fails = 0;
        up_sent = 0; up_bit = 0; last_d = 1; pk_need = pk_got = 0;
        mdnet.found = TRUE;
        mdnet.state = ans[1] & 7; mdnet.wifi = (ans[1] & MDHE_S_WIFI) != 0;
        mdnet.good++;
        return;                            /* (a HELLO's answer carries nothing: the streams start with the next FRAME) */
    }
    n = up_count > MDHE_UP_MAX ? MDHE_UP_MAX : up_count;
    cmd[0] = MDHE_CMD_FRAME;
    cmd[1] = (u8)((last_d ? MDHE_F_ACK : 0) | (up_bit ? MDHE_F_U : 0));
    cmd[2] = n;
    for (i = 0; i < 4; i++) cmd[3 + i] = i < n ? upq[(u8)(up_head + i) % UPQ] : 0;
    cmd[7] = (u8)(mdhe_sum(cmd, 7) ^ 0x5A);
    up_sent = n;
    got = xfer(cmd, ans, sizeof(ans));
    if (!header_ok(got)) { failed(); return; }
    fails = 0;
    mdnet.good++;
    mdnet.found = TRUE;
    mdnet.state = ans[1] & 7; mdnet.wifi = (ans[1] & MDHE_S_WIFI) != 0;
    /* our up-bytes taken? */
    if (up_sent && ((ans[1] & MDHE_S_UPACK) ? 1 : 0) == up_bit) {
        up_head = (u8)((up_head + up_sent) % UPQ); up_count -= up_sent; up_bit ^= 1;
    }
    up_sent = 0;
    /* a new chunk for us? */
    n = ans[2];
    if (n) {
        u8 s = 0, d = (ans[1] & MDHE_S_D) ? 1 : 0;
        if (got < (u16)(MDHE_HDR + n + 1)) return;
        for (i = 0; i < n; i++) s = (u8)(s + ans[MDHE_HDR + i]);
        if ((u8)(s ^ 0xA5) != ans[MDHE_HDR + n]) { mdnet.bad++; return; }
        if (d == last_d) return;           /* a repeat */
        last_d = d;
        for (i = 0; i < n; i++) down_byte(ans[MDHE_HDR + i]);
    }
}
