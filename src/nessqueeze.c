// nessqueeze.c: see nessqueeze.h.
#include "nessqueeze.h"

typedef struct { uint32_t w[4]; } part_t;  // (a load and a store of four registers)
#define PARTS ((NESCV_COLS * 8 + 16) / 16) // a line as far as nescv reads it, and a little: 256 pixels from column 1 to 8

void nessq_bands(uint8_t *px, long pitch, const uint8_t *log, int quantum, nescv_picture_t *p) {
    for (int b = 0; b < NESCV_ROWS; b++) {
        const int top = nessq_line(8 * b);
        int fx = log[top * 2] == 0xFF ? 0 : log[top * 2] & (quantum - 1);
        for (int i = 1; i < 8; i++) {
            const int from = nessq_line(8 * b + i);
            if (log[from * 2] != log[top * 2]) fx = 0;   // (scrolled line by line: as it is)
            if (from == top + i) continue;
            const part_t *s = (const part_t *)(const void *)(px + from * pitch);
            part_t *d = (part_t *)(void *)(px + (top + i) * pitch);
            for (int n = 0; n < PARTS; n++) d[n] = s[n];
        }
        p->line[b] = (uint8_t)top;
        p->col[b] = (uint16_t)(8 - fx);
    }
}
