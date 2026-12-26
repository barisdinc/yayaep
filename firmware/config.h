/* YAYAEP - board configuration */
#pragma once
#define BAUD_RATE 115200UL      /* 8N1, U2X */

/* CE = ZIF 22, OE = ZIF 24. Confirmed on the board with the wire test
 * ("X 22 1", "X 24 1"). Swap the two numbers for a board wired the other
 * way round. */
#ifndef CE_BIT
#define CE_BIT 2
#define OE_BIT 3
#endif
