#ifndef MDLINK_H
#define MDLINK_H
/* mdlink.h - the MD-Link adapter in port 2: one transaction (mdhe_proto.h; the lines as radio/mdmc_proto.h in MD-Link).
 * TSS Studios. The Mega Drive clocks every move, so nothing here depends on the console's speed. */
#include <genesis.h>

void mdlink_open(void);        /* port 2 for the adapter (SGDK stops reading it as a joypad) */
void mdlink_close(void);       /* let go of port 2 */
u16  mdlink_xfer(const u8 cmd[8], u8* ans, u16 max);   /* bytes read (a multiple of 4), 0 = failed */
#endif
