// cvtv_test.c -- cvtv.h (which TV the console drives) and cvpace.h (an
// emulator's frames for each of the TV's), run by test/run.sh.
//
// The console here starts a frame every 59,736 or 71,364 cycles of
// 3,579,545 a second. Core 0 looks at the count as cvf_tv_t() does, every
// few us, sometimes held up. Tried: every phase of the frame at the start,
// a console that starts late (0.2 s, and the BIOS's title), frames core 1
// didn't see (a Collectorvision Phoenix's short selects), selects counted
// twice, no console, one that stops, and frames of no TV's length.
#include <stdio.h>
#include <stdlib.h>

#include "cvpace.h"
#include "cvtv.h"

static int fails;
#define CHECK(ok, ...) do { if (!(ok)) { fails++; printf("cvtv_test: " __VA_ARGS__); printf("\n"); } } while (0)
static double rnd(void) { return rand() / (RAND_MAX + 1.0); }

typedef struct {
    double frame_t;             // Z80 cycles a frame
    double start_us;            // its first frame, after the plugin asks
    double miss, twice;         // odds of a frame not counted, and of one counted twice
    double hold;                // odds of core 0 being held up at a look
    double hold_us;             // for up to this long
    double stop_us;             // the frames stop here (0: never)
    bool on;
} tv_t;

static uint32_t ask(const tv_t *c, double *took) {
    cvtv_t m;
    const double f_us = c->frame_t / 3.579545;
    uint32_t base = (uint32_t)rand() * 5u, frames = 7;          // (the timer may go round meanwhile)
    double now = 0, next = c->start_us;
    cvtv_start(&m, base, frames);
    for (;;) {
        now += 2 + 3 * rnd();
        if (rnd() < c->hold) now += rnd() * c->hold_us;
        while (now >= next && c->on && !(c->stop_us > 0 && next > c->stop_us)) {
            if (rnd() >= c->miss) frames++;
            if (rnd() < c->twice) frames++;
            next += f_us;
        }
        const uint32_t got = cvtv_step(&m, base + (uint32_t)now, frames, c->on);
        if (got) { *took = now / 1000; return got; }
        if (now > 60e6) return 0;
    }
}

// n consoles like c, starting at any point in the frame: all `want`
static void all(const char *what, tv_t c, int n, uint32_t want) {
    double worst = 0, sum = 0;
    const double start = c.start_us;
    int wrong = 0;
    for (int i = 0; i < n; i++) {
        double took = 0;
        c.start_us = start + c.frame_t / 3.579545 * i / n;
        if (ask(&c, &took) != want) wrong++;
        sum += took - start / 1000;
        if (took - start / 1000 > worst) worst = took - start / 1000;
    }
    CHECK(!wrong, "%s: %d of %d wrong", what, wrong, n);
    printf("cvtv: %-52s %4d of %4d right, %5.0f ms (at worst %.0f)\n", what, n - wrong, n, sum / n, worst);
}

static void pace(void) {
    cvpace_t p;
    cvpace_start(&p, CVTV_NTSC_T);
    for (int i = 0; i < 1000; i++) CHECK(cvpace_frames(&p, 1 + i % 3) == 1, "NTSC: not one frame a list");
    cvpace_start(&p, CVTV_PAL_T);
    int ran = 0, twos = 0, row = 0;
    for (int i = 0; i < 50159; i++) {               // 1,000 s of a PAL console
        const int n = cvpace_frames(&p, 1);
        CHECK(n == 1 || n == 2, "PAL: %d frames", n);
        row = n == 2 ? row + 1 : 0;
        CHECK(row < 2, "PAL: two lists of two frames in a row");
        ran += n;
        twos += n == 2;
    }
    CHECK(abs(ran - 59922) <= 2, "PAL: %d frames in 1,000 s", ran);
    printf("cvpace: PAL, 1,000 s: %d frames (59,922.7 on NTSC), %d lists of two\n", ran, twos);
    // frames missed are made up for: 2 missed in every 50 of the TV's
    cvpace_start(&p, CVTV_PAL_T);
    ran = 0;
    for (int i = 0; i < 1000; i++) for (int k = 0; k < 48; k++) ran += cvpace_frames(&p, k ? 1 : 3);
    CHECK(abs(ran - 59733) <= 3 && !p.dropped, "PAL, frames missed: %d of 59,733, %u given up", ran, p.dropped);
    // a game too heavy: a list of two frames takes three of the TV's, one frame two. It never runs away
    cvpace_start(&p, CVTV_PAL_T);
    int n = 1;
    for (int tv = 0; tv < 3000;) { const int took = n == 2 ? 3 : 2; tv += took; n = cvpace_frames(&p, (uint32_t)took); CHECK(p.owed >> 16 <= CVPACE_OWED, "it owes %u", p.owed >> 16); }
    CHECK(p.dropped > 0, "a game too heavy gave nothing up");
    // and once it's light again, it owes nothing within a few lists
    for (int i = 0; i < 8; i++) cvpace_frames(&p, 1);
    CHECK(p.owed >> 16 == 0, "still behind after 8 light lists");
}

int main(void) {
    srand(1);
    const double T[2] = {CVTV_NTSC_T, CVTV_PAL_T};
    for (int k = 0; k < 2; k++) {
        const uint32_t want = (uint32_t)T[k];
        const char *n = k ? "PAL" : "NTSC";
        char what[80];
#define ALL(count, text, ...) (snprintf(what, sizeof what, "%s, %s", n, text), all(what, (tv_t){.frame_t = T[k], .on = true, __VA_ARGS__}, count, want))
        ALL(2000, "running, every phase", .start_us = 0);
        ALL(500, "starts 0.23 s later", .start_us = 230e3);
        ALL(40, "starts after the BIOS's title, 12.9 s", .start_us = 12.9e6);
        ALL(500, "one frame in 10 not seen", .miss = 0.1);
        ALL(500, "one frame in 3 not seen", .miss = 1 / 3.0);
        ALL(500, "one frame in 20 counted twice", .twice = 0.05);
        ALL(500, "core 0 often held up, to 0.5 ms", .hold = 0.01, .hold_us = 500);
        ALL(300, "both, and one frame in 10 not seen", .hold = 0.01, .hold_us = 500, .miss = 0.1, .twice = 0.05);
        all(k ? "PAL, Z80 1% slow" : "NTSC, Z80 1% slow", (tv_t){.frame_t = T[k] * 1.01, .on = true}, 500, want);
    }
    all("no console", (tv_t){.frame_t = T[0], .on = false}, 20, CVTV_NO_CONSOLE);
    all("a console on that never starts a frame", (tv_t){.frame_t = T[1], .on = true, .start_us = 50e6}, 3, CVTV_NTSC_T);
    all("frames that stop after two", (tv_t){.frame_t = T[1], .on = true, .stop_us = 22e3}, 20, CVTV_NTSC_T);
    all("frames of neither length (18.2 ms)", (tv_t){.frame_t = 65000, .on = true}, 50, CVTV_NTSC_T);
    pace();
    printf(fails ? "cvtv_test: %d FAILED\n" : "cvtv_test: ok\n", fails);
    return fails != 0;
}
