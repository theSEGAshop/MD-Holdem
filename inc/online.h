#ifndef ONLINE_H
#define ONLINE_H
/* online.h - MD Hold'em's online tables through the MD-Link adapter (online.c). TSS Studios. */
#include <genesis.h>
void online_enter(void);
bool online_frame(u16 pressed);    /* once a frame; FALSE: the player left (back to the title) */
#endif
