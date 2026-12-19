// nessave -- a NES game's battery RAM on the card, as other emulators keep
// it: "<ROM name>.sav" beside the ROM, the RAM's bytes and nothing else, so a
// save goes between the cart and a computer's emulator either way.
//
//   at the start    nsv_start(): the .sav found (and loaded into QuickNES's
//                   battery RAM) or made, after any write a power cut broke
//                   off is put right (the journal, below)
//   each TV frame   nsv_frame(), after the frame's list is out: the RAM
//                   watched a sector (512 bytes) at a time; a second and a
//                   half after a sector stops changing, every sector that
//                   differs from the card is written, one sector a frame and
//                   only in a frame with the time to spare
//   going back      nsv_exit(): whatever differs from the card, written
//
// Only what differs from the card is written. A game that keeps changing a
// sector (work RAM, as Kirby's Adventure uses it) has that sector written
// with the others, and at the way back, and once a minute at most while
// nothing else settles.
//
// The journal, /NES/Saves.jnl: a write goes there first (the sectors, then a
// header that says where they go and sums them), then into the .sav, then
// the header is marked done. A power cut in the .sav's write leaves the
// header pending, and the next start of any game writes the sectors again:
// if the file is still the one the header names, and each of its sectors is
// still the old one or the new one (one changed on a computer since is
// left alone). A cut before the header leaves the .sav as it was. So the
// .sav is always a whole save, the last or the one before, and stays plain.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "cvlaunch.h"
#include "cvsd.h"

#ifdef __cplusplus
extern "C" {
#endif

// The PSRAM's top 256K is this file's (and the save states'): QuickNES's tile
// cache stays below it.
#define NSV_PSRAM_AT   0x7C0000u
#define NSV_PSRAM_SIZE 0x40000u

// Once, after QuickNES's reset() and before its first frame, with the card
// as the ROM was read (fs mounted, read-only so far). battery: the cart's
// flag (Nes_Emu::has_battery_ram()); header: the iNES header (16 bytes);
// sram: QuickNES's 8K of battery RAM (Nes_Emu::high_mem()), filled from the
// .sav when there is a good one. pump: serves the console between the card's
// steps. Nothing at all without the battery flag.
void nsv_start(fs_t *fs, const cvl_t *b, const uint8_t *header, bool battery, uint8_t *sram, void (*pump)(void));

// Each TV frame, after its list is published: t_frame, when the frame
// started (time_us_32()); g_us, the longest a game frame has taken lately.
void nsv_frame(uint32_t t_frame, uint32_t g_us);

// On the way back to the menu (cvf_on_exit): the last changes.
void nsv_exit(void);

// " sav N W.W" (saves, the slowest sector's write in ms) or " sav-WHY" (not
// saving: full, ro, size, ...), for the menu's note; "" for a game without a
// battery
const char *nsv_note(void);

// What it did, for the tests (and the note)
typedef struct {
    bool battery, on, loaded, made, journal, replayed;
    uint16_t size, off;             // the .sav's bytes, and where they are in QuickNES's 8K
    const char *off_why;            // why it isn't saving ("" when it is)
    uint32_t saves, sectors, waits, forced, errors;
    uint32_t write_us_max, write_us_last;
} nsv_stats_t;
const nsv_stats_t *nsv_stats(void);

#ifdef __cplusplus
}
#endif
