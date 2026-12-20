#ifndef MDNET_H
#define MDNET_H
/* mdnet.h - MD Hold'em's side of the MD-Link adapter's table link (protocol: mdhe_proto.h). TSS Studios.
 * Portable: the game (with mdlink.c doing the port 2 transactions) and MD-Link's PC test both build it.
 * Call mdnet_frame() once a frame while online: one transaction with the adapter. Packets from the adapter
 * arrive through the callback given to mdnet_init(). */
#include <genesis.h>
#include "mdhe_proto.h"

/* the platform's transaction: send the 8-byte command, read the answer into ans (header first, then the rest as
   the header says). Returns the bytes read (a multiple of 4), or 0 if it failed. */
typedef u16 (*mdnet_xfer_fn)(const u8 cmd[8], u8* ans, u16 max);
typedef void (*mdnet_packet_fn)(u8 type, const u8* p, u8 n);

typedef struct {
    bool  found;          /* the adapter answers */
    u8    state;          /* MDHE_ST_* (valid when found) */
    bool  wifi;
    u16   good, bad;      /* transactions */
} MdNetStatus;

extern MdNetStatus mdnet;

void mdnet_init(mdnet_xfer_fn xfer, mdnet_packet_fn on_packet);
void mdnet_frame(void);
bool mdnet_send(u8 type, const u8* p, u8 n);   /* FALSE: no room (try again next frame) */
#endif
