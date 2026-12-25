/* YAYAEP - board configuration */
#pragma once
#define BAUD_RATE 115200UL      /* 8N1, U2X */

/* CE = ZIF 22, OE = ZIF 24. PD2 and PD3 are the only MCU pins left free by
 * the address/data/serial wiring. Swap the two numbers if the board is wired
 * the other way round ("X 22 1" plus a multimeter tells you). */
#ifndef CE_BIT
#define CE_BIT 2
#define OE_BIT 3
#endif
