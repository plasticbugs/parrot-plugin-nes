// nessave -- a NES game's battery RAM on the card, as other emulators keep
// it: "<ROM name>.sav" beside the ROM, the RAM's bytes and nothing else, so a
// save goes between the cart and a computer's emulator either way. And a
// save state a game, "<ROM name>.state" beside it (below).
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
//
// A save state is QuickNES's Nes_State as it lies in memory (21,472 bytes
// on the cart), after a sector that names it: "NESSTATE", its layout's
// tag (NES_STATE_TAG in CMakeLists.txt), the state's size, the ROM's sum, the window, and sums of the
// state and of that sector. A state of another layout or another game, or
// one cut short or damaged, isn't loaded. It's written through the journal
// as a .sav is, all of it at once while the game stands still, so a power
// cut leaves the last state or the new one. The .state and the journal are
// made the first time a state is saved, if they aren't there.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "cvlaunch.h"
#include "cvsd.h"

#ifdef __cplusplus
extern "C" {
#endif

// The PSRAM's top 256K is this file's (and the save states'): QuickNES's tile
// cache stays below it. A Nes_State goes at NSV_STATE_AT (through the cache):
// up to 31.5K.
#define NSV_PSRAM_AT   0x7C0000u
#define NSV_PSRAM_SIZE 0x40000u
#define NSV_STATE_AT   (NSV_PSRAM_AT + 0x10000u)
#define NSV_STATE_MAX  (63u * 512u)

// Once, after QuickNES's reset() and before its first frame, with the card
// as the ROM was read (fs mounted, read-only so far). battery: the cart's
// flag (Nes_Emu::has_battery_ram()); header: the iNES header (16 bytes);
// sram: QuickNES's 8K of battery RAM (Nes_Emu::high_mem()), filled from the
// .sav when there is a good one. rom_sum: nsv_sum() of the ROM file (which
// game a state is for). pump: serves the console between the card's steps
// (here and in the save states' calls). Without the battery flag, nothing
// is read or written here: the first state's save or load puts the journal
// right and looks for the .state.
void nsv_start(fs_t *fs, const cvl_t *b, const uint8_t *header, bool battery, uint8_t *sram, uint32_t rom_sum,
               void (*pump)(void));

// A sum of n bytes (n a multiple of 4), h the last one's (or any seed, to start)
uint32_t nsv_sum(const void *p, uint32_t n, uint32_t h);

// Each TV frame, after its list is published: t_frame, when the frame
// started (time_us_32()); g_us, the longest a game frame has taken lately.
void nsv_frame(uint32_t t_frame, uint32_t g_us);

// On the way back to the menu (cvf_on_exit): the last changes.
void nsv_exit(void);

// The window, kept with a state
typedef struct {
    int16_t crop, quantum;
} nsv_view_t;

// The Nes_State at NSV_STATE_AT (size bytes, saved there by QuickNES) into
// the .state, the game standing still. fs_room: sizeof(fs_t) of RAM that
// may be used meanwhile (the picture's buffer): the file system goes there
// to look for the files, and to make them the first time. False if it
// couldn't be written (the last state is still there then).
bool nsv_state_save(uint32_t size, const nsv_view_t *view, void *fs_room);

// The .state into NSV_STATE_AT, if it's this layout's, this game's and
// whole: 1 (the Nes_State's pointers aren't set: placement new them), 0
// when there's no .state, -1 when there's one that won't do. fs_room: as
// for nsv_state_save (the first save or load looks for the files).
int nsv_state_load(uint32_t size, nsv_view_t *view, void *fs_room);

// " sav N W.W" (saves, the slowest sector's write in ms) or " sav-WHY" (not
// saving: full, ro, size, ...), for the menu's note; "" for a game without a
// battery
const char *nsv_note(void);

// What it did, for the tests (and the note)
typedef struct {
    bool battery, on, loaded, made, journal, replayed;
    bool state_file, state_ro;      // a .state is there (read-only)
    uint16_t size, off;             // the .sav's bytes, and where they are in QuickNES's 8K
    const char *off_why;            // why it isn't saving ("" when it is)
    uint32_t saves, sectors, waits, forced, errors;
    uint32_t write_us_max, write_us_last;
} nsv_stats_t;
const nsv_stats_t *nsv_stats(void);

#ifdef __cplusplus
}
#endif
