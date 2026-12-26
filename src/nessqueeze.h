// nessqueeze: 224 of the NES's 240 lines on the ColecoVision's 192 (the
// plugin's keypad 3). Portable C (no pico-sdk).
//
// Lines 8 to 231, the ones a TV of the NES's time showed: the 8 above and
// the 8 below were behind its bezel, and games leave rubbish there. One
// line in seven is left out and the others go across as they are, never
// mixed: each 8-pixel row of the console's has two colours, and a line
// that is one of the game's needs no more of them than it did. Which lines
// go is fixed on the screen (the seventh, the fourteenth ...), so nothing
// shimmers while the picture stands still.
#pragma once
#include <stdint.h>

#include "nescv.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NESSQ_TOP   8            // the first NES line shown
#define NESSQ_LINES 224

// the NES line on the screen's line y (0-191)
static inline int nessq_line(int y) { return NESSQ_TOP + y * NESSQ_LINES / (8 * NESCV_ROWS); }

// In place of nescv_bands(): px is the picture buffer from column 0 (word
// aligned, its lines pitch apart: a multiple of 4, 272 or more), log the
// scroll log, p the picture whose line[] and col[] are filled in. nescv
// takes a band as 8 lines one after another, so the lines past one left out
// move up in px, inside their own band: the buffer is only good for this
// picture afterwards (the emulator draws all of it again for the next).
// quantum as nescv_bands()'s, but across only: with 8, a band whose lines
// all scroll alike is cut along the background's tiles. Down, with lines
// left out, there is no grid to meet.
void nessq_bands(uint8_t *px, long pitch, const uint8_t *log, int quantum, nescv_picture_t *p);

#ifdef __cplusplus
}
#endif
