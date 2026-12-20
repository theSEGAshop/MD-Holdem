/* mdlink.c - the MD-Link adapter in port 2 (see mdlink.h). TSS Studios.
 *
 * Port 2: data $A10005, control $A1000B. Bits 0-3 D0-D3, bit 5 TR (ours: the strobe), bit 6 TH (the adapter's).
 *  1. COMMAND  16 nibbles, high nibble first: nibble on D0-D3 with TR high, TR low; the adapter samples and pulls
 *              TH low; TR high; the adapter lets TH go.
 *  2. TURN     we let go of D0-D3, then pull TR low; the adapter drives D0-D3 and pulls TH low.
 *  3. STREAM   every TR edge moves on one nibble (high nibble of each byte first), in whole 32-bit words.
 *  4. END      one more falling TR edge: the adapter lets go; TR goes high again.
 * The level shifter's pull-ups are slow-ish (microseconds), so every read waits a few microseconds after an edge. */
#include "mdlink.h"
#include "mdhe_proto.h"

#define P2_DATA (*(volatile u8*)0xA10005)
#define P2_CTRL (*(volatile u8*)0xA1000B)
#define TR 0x20
#define TH 0x40

static inline void settle(void)
{
    /* ~6 us: dbra loops of 10 cycles at 7.67 MHz */
    __asm__ volatile("moveq #4,%%d0\n1: dbra %%d0,1b" ::: "d0", "cc");
}

static bool wait_th(u8 want)
{
    u16 n = 800;                           /* ~2 ms at most */
    while ((P2_DATA & TH) != want) if (!--n) return FALSE;
    return TRUE;
}

void mdlink_open(void)
{
    JOY_setSupport(PORT_2, JOY_SUPPORT_OFF);
    P2_DATA = TR;
    P2_CTRL = TR;                          /* idle: TR ours and high, D0-D3 and TH the adapter's */
}

void mdlink_close(void)
{
    P2_CTRL = 0x00;
    P2_DATA = 0x00;
}

static u8 nib_at(u8 tr_high)
{
    if (tr_high) P2_DATA = TR; else P2_DATA = 0;
    settle();
    return P2_DATA & 0x0F;
}

u16 mdlink_xfer(const u8 cmd[8], u8* ans, u16 max)
{
    u16 i, total;
    u8 tr;

    /* 1. command */
    P2_DATA = TR | 0x0F;
    P2_CTRL = TR | 0x0F;
    for (i = 0; i < 16; i++) {
        const u8 nib = (i & 1) ? (cmd[i >> 1] & 0x0F) : (cmd[i >> 1] >> 4);
        P2_DATA = TR | nib;
        P2_DATA = nib;                     /* TR low: take it */
        if (!wait_th(0)) goto fail;
        P2_DATA = TR | nib;
        if (!wait_th(TH)) goto fail;
    }
    /* 2. turn */
    P2_CTRL = TR;
    P2_DATA = 0;
    if (!wait_th(0)) goto fail;
    settle();
    /* 3. the header word: nibble 0 is already there (TR low), then one per edge */
    tr = 0;
    for (i = 0; i < 4; i++) {
        u8 hi, lo;
        if (i == 0) hi = P2_DATA & 0x0F;
        else { tr ^= 1; hi = nib_at(tr); }
        tr ^= 1; lo = nib_at(tr);
        ans[i] = (u8)((hi << 4) | lo);
    }
    total = MDHE_HDR;
    if (ans[0] == MDHE_MAGIC && ans[2] <= MDHE_DOWN_MAX && (u8)(mdhe_sum(ans, 3) ^ 0x5A) == ans[3] && ans[2])
        total = (u16)((MDHE_HDR + ans[2] + 1 + 3) & ~3);
    if (total > max) total = MDHE_HDR;     /* (can't happen: max is sized for the biggest answer) */
    for (i = MDHE_HDR; i < total; i++) {
        u8 hi, lo;
        tr ^= 1; hi = nib_at(tr);
        tr ^= 1; lo = nib_at(tr);
        ans[i] = (u8)((hi << 4) | lo);
    }
    /* 4. end: one more falling edge (TR is high after each word's last nibble) */
    P2_DATA = 0;
    wait_th(TH);
    P2_DATA = TR;
    return total;

fail:
    P2_CTRL = TR;                          /* let go of D0-D3; TR high (the adapter starts afresh after 20 ms of it) */
    P2_DATA = TR;
    return 0;
}
