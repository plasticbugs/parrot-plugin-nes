// cvpace.h -- how many of its own frames an emulator runs for each of the
// TV's, so a game that expects 60 a second keeps its speed on a PAL console.
//
//   static cvpace_t pace;
//   cvpace_start(&pace, cvf_tv_t());                // before the loop
//   ... a TV frame started, `n` of them since the last (cvf_frames()):
//   int run = cvpace_frames(&pace, n);
//   while (run > 1) { run the game a frame, no picture; run--; }
//   run it a frame, with its picture if there's room for one, and its sound
//   ... then the list: wait for cvf_publish() to take it, not before the
//   game's frame for cvf_waiting(), so a list of two frames that takes
//   longer than the TV's frame costs nothing after it
//
// On an NTSC console cvpace_frames() is always 1: a frame of the game for
// each list, and a TV frame the plugin missed isn't caught up, as before.
// On a PAL one it is 1, and 2 about every fifth time (71,364 / 59,736 of the
// game's frames for each of the TV's: six in five, near enough), so the game
// runs 59.92 frames a second there too. TV frames missed are made up for, by
// lists of two frames, but no more than CVPACE_OWED frames of them: a game
// too heavy for the cart runs slower, and never falls further and further
// behind.
//
// Plain C, header-only.
#pragma once
#include <stdint.h>

#define CVPACE_NTSC_T 59736u        // the TV frame an emulator's frame stands for
#define CVPACE_MOST 2               // frames of the game in one list
#define CVPACE_OWED 2               // frames it may still owe after a list

typedef struct {
    uint32_t step;                  // the game's frames in a TV frame, << 16
    uint32_t owed;                  // the same: due and not run yet
    uint32_t dropped;               // whole frames given up (too heavy a game)
} cvpace_t;

// tv_t: cvf_tv_t()
static inline void cvpace_start(cvpace_t *p, uint32_t tv_t) {
    p->step = (uint32_t)(((uint64_t)tv_t << 16) / CVPACE_NTSC_T);
    p->owed = p->dropped = 0;
}

// tv_frames: the TV frames started since the last call (1, or more when some
// were missed). The frames of the game to run for the next list, 1 or 2.
static inline int cvpace_frames(cvpace_t *p, uint32_t tv_frames) {
    if (p->step == 1u << 16) return 1;
    p->owed += (tv_frames < 8 ? tv_frames : 8) * p->step;
    uint32_t n = p->owed >> 16;
    if (n > CVPACE_MOST) n = CVPACE_MOST;
    p->owed -= n << 16;
    if (p->owed >> 16 > CVPACE_OWED) {
        p->dropped += (p->owed >> 16) - CVPACE_OWED;
        p->owed = CVPACE_OWED << 16 | (p->owed & 0xFFFF);
    }
    return (int)n;
}
