/* genesis.h - stands in for SGDK's genesis.h when the MD Hold'em engine (holdem.c, poker_eval.c: the same files as
 * the Mega Drive game's src/ and inc/) is built for the adapter (the table's dealer, ../mdhe.c) or the PC tests.
 * Only SGDK's integer types and the C library bits the engine uses. */
#ifndef MDHE_GENESIS_SHIM_H
#define MDHE_GENESIS_SHIM_H
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
typedef uint8_t  u8;
typedef int8_t   s8;
typedef uint16_t u16;
typedef int16_t  s16;
typedef uint32_t u32;
typedef long     s32;          /* 32 bits on the Pico (as on the Mega Drive); the engine prints it with %ld */
#ifndef TRUE
#define TRUE  true
#define FALSE false
#endif
#endif
