// cvtv.h -- is the TV's frame an NTSC console's or a PAL one's? cvframes.c's
// cvf_tv_t() asks it, with the frames the console has started (core 1's
// count) and the cart's own timer. Plain C, header-only: the Mac's tests run
// the same code (test/cvtv_test.c).
//
// An NTSC frame is 16,688 us and a PAL one 19,937, so one frame timed is
// enough to tell. The answer is the first CVTV_SAME frames in a row that
// agree. A frame of any other length (one missed: two frames' time) starts
// the row again, and a frame count that went up by more than one does too.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define CVTV_NTSC_T 59736u          // Z80 cycles a frame: 262 lines of 228
#define CVTV_PAL_T  71364u          // 313
#define CVTV_NO_CONSOLE 1u          // (cvtv_step) nothing drives the bus
#define CVTV_SAME   3               // frames in a row
#define CVTV_NTSC_US_MIN 15900u     // 16,688, give or take 5%
#define CVTV_NTSC_US_MAX 17500u
#define CVTV_PAL_US_MIN  18950u     // 19,937
#define CVTV_PAL_US_MAX  20950u
#define CVTV_OFF_US   100000u       // no console for this long: none
#define CVTV_START_US 16000000u     // a console on, and no frame in this long (the BIOS's title takes 13 s)
#define CVTV_TRIES    100           // frames looked at before it gives up

typedef struct {
    uint32_t t0;                    // the start
    uint32_t t, frames;             // the last frame seen to start
    uint8_t row;                    // frames in a row that agree
    uint8_t tries;
    bool pal;                       // on which
    bool edge;                      // t is a frame's start
} cvtv_t;

static inline void cvtv_start(cvtv_t *m, uint32_t now_us, uint32_t frames) {
    *m = (cvtv_t){.t0 = now_us, .frames = frames};
}

// over and over, quickly: the time, the frames the console has started, and
// whether it is on. 0: not known yet; else CVTV_NTSC_T, CVTV_PAL_T or
// CVTV_NO_CONSOLE
static inline uint32_t cvtv_step(cvtv_t *m, uint32_t now_us, uint32_t frames, bool on) {
    const uint32_t up = frames - m->frames;
    if (!up) {
        if (m->edge) return now_us - m->t > 1000000u ? CVTV_NTSC_T : 0;    // (the frames stopped)
        if (!on && now_us - m->t0 > CVTV_OFF_US) return CVTV_NO_CONSOLE;
        return now_us - m->t0 > CVTV_START_US ? CVTV_NTSC_T : 0;
    }
    const uint32_t us = now_us - m->t;
    const bool ntsc = us >= CVTV_NTSC_US_MIN && us <= CVTV_NTSC_US_MAX;
    const bool pal = us >= CVTV_PAL_US_MIN && us <= CVTV_PAL_US_MAX;
    if (!m->edge || up != 1 || !(ntsc || pal)) m->row = 0;
    else if (m->row && m->pal == pal) m->row++;
    else {
        m->row = 1;
        m->pal = pal;
    }
    m->edge = true;
    m->t = now_us;
    m->frames = frames;
    if (m->row >= CVTV_SAME) return m->pal ? CVTV_PAL_T : CVTV_NTSC_T;
    return ++m->tries >= CVTV_TRIES ? CVTV_NTSC_T : 0;
}
