// nessave.c -- the .sav, the .state and their journal (nessave.h)
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"

#include "cvframes.h"
#include "cvpsram.h"
#include "nessave.h"

// NSV_TRACE=1 (the Mac's tests): what it does, on the standard output, and
// test switches, read from the environment: NSV_CUT=N cuts the power (the
// run stops there and then) before the card's Nth write (NSV_TORN=1: half
// way through it, the sector half written), NSV_WTRACE=1 lists
// the writes, NSV_STARTONLY=1 stops the run once the start is done, and
// NSV_DUMP=FILE gets QuickNES's 8K of battery RAM as the game left it, at
// the way back.
#if defined(NSV_TRACE) && NSV_TRACE
#include <stdlib.h>
#include <unistd.h>
#define TRACE(...) printf(__VA_ARGS__)
#else
#define TRACE(...) ((void)0)
#endif

#define SEC         512
#define SAV_SECS    16                  // QuickNES's battery RAM: 8K
#define JNL_DATA    64                  // the journal's room for sectors: 32K (a save state's fit)
#define JNL_SECS    (1 + JNL_DATA)      // and its header
#define FRAME_US    (cvf_tv_pal() ? 19937u : 16683u)
#define SETTLE      90                  // a changed sector is written once it has stayed the same 1.5 s
#define MAX_AGE     3600                // and a change at most a minute old while none settles
#define WAIT_MAX    300                 // a step waits 5 s at most for a frame with the time, then goes
#define CHECKS      2                   // sectors summed a frame: all 16 in 8 frames
#define MARGIN_US   1500
#define W_FIRST     3000                // a sector's write, as guessed before the first
#define W_MIN       800
#define BACKOFF     600                 // frames after a failed write before the next try
#define ERRORS_MAX  8                   // failed writes before it stops trying
#define EXIT_US     2000000             // the way back's writes stop after 2 s (its limit is 3)

// The PSRAM's part (nessave.h). A .sav's sectors are kept there as they go
// out (P_STAGE, uncached, a word at a time, so the game's ROM keeps the XIP
// cache); the rest goes through the cache, but for the file system's copy.
#define P_STAGE     (NSV_PSRAM_AT)                  // JNL_DATA sectors
#define P_JLBA      (NSV_PSRAM_AT + 0x8000)         // the journal's sectors on the card
#define P_SLBA      (P_JLBA + 0x200)                // the .sav's
#define P_HDR       (P_JLBA + 0x400)                // a journal header being put right
#define P_PATH      (P_JLBA + 0x600)                // the .sav's path, as fs_find takes it
#define P_FOLDER    (P_JLBA + 0x700)                // the ROM's folder
#define P_NAME      (P_JLBA + 0x800)                // the .sav's name, UTF-16 (FS_LNAME of them)
#define P_TLBA      (P_JLBA + 0xA00)                // the .state's sectors
#define P_TPATH     (P_JLBA + 0xB00)                // its path
#define P_TNAME     (P_JLBA + 0xC00)                // its name
#define P_RNAME     (P_JLBA + 0xE00)                // the ROM's name
#define P_LAUNCH    (P_JLBA + 0x1000)               // the ROM's path, as the menu gave it
#define P_SFILE     (NSV_STATE_AT - SEC)            // the .state as it goes to the card: a header, the state
#define P_FS        (NSV_PSRAM_AT + 0x18000)        // the file system, kept for the .state to be made later
#define PS(type, at) ((type *)(void *)(CVPSRAM_CACHED + (at)))
_Static_assert(P_RNAME + 2 * FS_LNAME <= P_LAUNCH && P_LAUNCH + 256 <= P_SFILE && P_SFILE + JNL_DATA * SEC <= P_FS,
               "the PSRAM's part");
_Static_assert(P_FS + sizeof(fs_t) <= NSV_PSRAM_AT + NSV_PSRAM_SIZE, "the PSRAM's part");

#ifndef NES_STATE_TAG
#define NES_STATE_TAG "dev"                         // (the Mac's builds)
#endif

// ---- the journal's header ------------------------------------------------------------
#define J_MAGIC     "NESJNL1"
#define J_PENDING   0x444E4550u         // "PEND": its sectors are going into the file
#define J_DONE      0x454E4F44u         // "DONE"
enum { K_SAV = 1, K_STATE = 2 };
typedef struct {
    char magic[8];
    uint32_t seq, status, kind, n;      // n: the data sectors after the header
    uint32_t clus, size;                // the file they go into: its first cluster, its size
    uint32_t data_sum;                  // the n sectors' sum
    uint8_t idx[JNL_DATA];              // data sector i goes into the file's sector idx[i]
    uint32_t old_sum[SAV_SECS], new_sum[SAV_SECS];   // a .sav's: each of those sectors before and after
    char path[256];                     // the file, as fs_find() takes it
    uint8_t spare[24];
    uint32_t sum;                       // the 508 bytes before it
} jhdr_t;
_Static_assert(sizeof(jhdr_t) == SEC, "a journal header is a sector");

// ---- the .state's first sector -----------------------------------------------------
#define S_MAGIC     "NESSTATE"
#define S_FORMAT    1                   // what follows: QuickNES's Nes_State as it lies in memory
static const char tag[16] = NES_STATE_TAG;
typedef struct {
    char magic[8];
    char tag[16];                       // which layout (CMakeLists.txt's NES_STATE_TAG; another's doesn't load)
    uint32_t format, size;              // the state's layout and bytes
    uint32_t rom_sum;                   // the ROM file's sum: which game
    uint32_t data_sum;                  // the sectors after this one
    int16_t crop, quantum;              // the window
    uint8_t spare[SEC - 48];
    uint32_t sum;                       // the 508 bytes before it
} shdr_t;
_Static_assert(sizeof(shdr_t) == SEC, "a .state's header is a sector");

// ---- what it keeps -------------------------------------------------------------------
// a file it writes: where it is, its sectors on the card, its path
typedef struct {
    uint32_t clus, size, lba_at, path_at;
} file_t;

static nsv_stats_t st;
static const char *why = "";
static uint8_t *ram;                    // QuickNES's battery RAM, at the .sav's place in it
static uint32_t nsec;                   // the .sav's sectors
static file_t sav = {0, 0, P_SLBA, P_PATH};
static file_t state = {0, 0, P_TLBA, P_TPATH};
static uint32_t rom_sum;
static uint32_t rom_clus;               // the ROM file's first cluster
static int name_stem;                   // the ROM's name before its extension (0: no name)
static bool named, looked;              // rom_name() done; the journal and the .state looked for
static bool ro_folder;                  // the ROM's folder is read-only: nothing made there
static uint32_t card_sum[SAV_SECS];     // each sector as the card has it
static uint32_t seen_sum[SAV_SECS];     // and as it was last looked at
static uint32_t changed_at[SAV_SECS];   // the frame it was last seen to change
static uint32_t frame, next_check, dirty_since, backoff, seq;
static uint32_t w_est = W_FIRST;
static bool cool;                       // the last write ran into the next frame: none this frame
static uint8_t secbuf[SEC] __attribute__((aligned(4)));
static void (*pump)(void);

// a write: its sectors (staged), and where each goes
typedef struct {
    const file_t *f;
    int kind, n, step, steps;
    bool journal;
    uint32_t stage_at;                  // the sectors: at P_STAGE (0) or here, in order (cached)
    uint32_t data_sum, waited;
    uint8_t idx[JNL_DATA];
    uint32_t old_sum[SAV_SECS], new_sum[SAV_SECS];
} txn_t;
static txn_t tx;

const nsv_stats_t *nsv_stats(void) { return &st; }

// ---- sums ---------------------------------------------------------------------------
// A 32-bit sum of n bytes (n a multiple of 4), cheap enough to run over a
// sector every frame: a changed byte changes it (but for one time in 2^32).
static uint32_t nsum(const uint8_t *p, uint32_t n, uint32_t h) {
    for (uint32_t i = 0; i < n; i += 4) {
        uint32_t w;
        memcpy(&w, p + i, 4);
        h = (h ^ w) * 0x9E3779B1u;
        h ^= h >> 15;
    }
    return h;
}
#define SEED_SECTOR 0x5341564Eu
#define SEED_DATA   0x4A4E4C44u
#define SEED_HDR    0x4A4E4C48u
#define SEED_SHDR   0x53544148u
#define SEED_STATE  0x53544144u

uint32_t nsv_sum(const void *p, uint32_t n, uint32_t h) { return nsum((const uint8_t *)p, n, h); }

static uint32_t bytes_of(uint32_t size, uint32_t i) {   // the file's bytes in its sector i
    uint32_t left = size - i * SEC;
    return left < SEC ? left : SEC;
}
static uint32_t sector_sum(uint32_t i) { return nsum(ram + i * SEC, bytes_of(st.size, i), SEED_SECTOR); }

// ---- the PSRAM's staged sectors -------------------------------------------------------
static void stage_put(int k, const uint8_t *src) {
    volatile uint32_t *d = CVPSRAM_UNCACHED + (P_STAGE + k * SEC) / 4;
    for (int i = 0; i < SEC / 4; i++) {
        uint32_t w;
        memcpy(&w, src + 4 * i, 4);
        d[i] = w;
    }
}
static void stage_get(int k, uint8_t *dst) {
    if (tx.stage_at) {
        memcpy(dst, PS(uint8_t, tx.stage_at + k * SEC), SEC);
        return;
    }
    volatile uint32_t *s = CVPSRAM_UNCACHED + (P_STAGE + k * SEC) / 4;
    for (int i = 0; i < SEC / 4; i++) {
        uint32_t w = s[i];
        memcpy(dst + 4 * i, &w, 4);
    }
}
static uint32_t jlba(int i) { return PS(uint32_t, P_JLBA)[i]; }

// ---- the card ---------------------------------------------------------------------------
static bool wr(uint32_t lba, const uint8_t *buf) {
#if defined(NSV_TRACE) && NSV_TRACE
    static unsigned writes;
    const char *cut = getenv("NSV_CUT");
    ++writes;
    if (getenv("NSV_WTRACE")) printf("nsv %u: card write %u, step %d of %d\n", (unsigned)frame, writes, tx.step, tx.steps);
    if (cut && writes == (unsigned)atoi(cut)) {
        printf("nsv: the power is cut %s write %u (LBA %u)\n", getenv("NSV_TORN") ? "halfway through" : "before",
               writes, (unsigned)lba);
        if (getenv("NSV_TORN")) {       // half of it written, the rest the card's garbage
            uint8_t t[SEC];
            memcpy(t, buf, SEC / 2);
            memset(t + SEC / 2, 0xA5, SEC / 2);
            cvsd_write(lba, t);
        }
        fflush(stdout);
        _exit(0);
    }
#endif
    uint32_t t0 = time_us_32();
    bool ok = cvsd_write(lba, buf);
    uint32_t us = time_us_32() - t0;
    st.write_us_last = us;
    if (us > st.write_us_max) st.write_us_max = us;
    if (us > w_est) w_est = us;
    if (ok) st.sectors++;
    else st.errors++;
    return ok;
}

static bool put_hdr(uint32_t status) {
    jhdr_t *h = (jhdr_t *)(void *)secbuf;
    memset(h, 0, sizeof *h);
    memcpy(h->magic, J_MAGIC, 8);
    h->seq = seq;
    h->status = status;
    h->kind = (uint32_t)tx.kind;
    h->n = (uint32_t)tx.n;
    if (tx.f) {
        h->clus = tx.f->clus;
        h->size = tx.f->size;
        memcpy(h->path, PS(char, tx.f->path_at), sizeof h->path);
    }
    h->data_sum = tx.data_sum;
    for (int j = 0; j < tx.n; j++) h->idx[j] = tx.idx[j];
    if (tx.kind == K_SAV) {
        memcpy(h->old_sum, tx.old_sum, sizeof h->old_sum);
        memcpy(h->new_sum, tx.new_sum, sizeof h->new_sum);
    }
    h->sum = nsum(secbuf, SEC - 4, SEED_HDR);
    return wr(jlba(0), secbuf);
}

// ---- a write, a step at a time ----------------------------------------------------------
// Through the journal: its data sectors, its header (pending), the file's
// sectors, its header (done). Without one: the file's sectors alone.
static void start_tx(const file_t *f, int kind, int n, uint32_t data, uint32_t stage_at) {
    tx.f = f;
    tx.kind = kind;
    tx.n = n;
    tx.stage_at = stage_at;
    tx.step = 0;
    tx.journal = st.journal;
    tx.steps = tx.journal ? 2 * n + 2 : n;
    tx.data_sum = data;
    tx.waited = 0;
    seq++;
}

// the .sav's sectors that differ from the card, staged: false if none do
static bool begin(void) {
    int n = 0;
    uint32_t data = SEED_DATA;
    for (uint32_t i = 0; i < nsec; i++) {
        uint32_t s = sector_sum(i);
        seen_sum[i] = s;
        if (s == card_sum[i]) continue;
        tx.idx[n] = (uint8_t)i;
        tx.old_sum[n] = card_sum[i];
        tx.new_sum[n] = s;
        memset(secbuf, 0, SEC);
        memcpy(secbuf, ram + i * SEC, bytes_of(st.size, i));
        stage_put(n, secbuf);
        data = nsum(secbuf, SEC, data);
        n++;
    }
    if (!n) return false;
    start_tx(&sav, K_SAV, n, data, 0);
    TRACE("nsv %u: write %d sectors (%s):", (unsigned)frame, n, tx.journal ? "journal" : "no journal");
    for (int j = 0; j < n; j++) TRACE(" %u", (unsigned)tx.idx[j]);
    TRACE("\n");
    return true;
}

static bool busy(void) { return tx.step < tx.steps; }

static bool step(void) {
    const int s = tx.step, n = tx.n;
    int j = -1;                                 // the file's sector this step writes
    bool ok = false;
    if (!tx.journal) {
        j = s;
    } else if (s < n) {
        stage_get(s, secbuf);
        ok = wr(jlba(1 + s), secbuf);
    } else if (s == n) {
        ok = put_hdr(J_PENDING);
    } else if (s <= 2 * n) {
        j = s - n - 1;
    } else {
        ok = put_hdr(J_DONE);
    }
    if (j >= 0) {
        stage_get(j, secbuf);
        ok = wr(PS(uint32_t, tx.f->lba_at)[tx.idx[j]], secbuf);
        if (tx.kind == K_SAV) card_sum[tx.idx[j]] = ok ? tx.new_sum[j] : ~tx.new_sum[j];   // (unknown: written again)
    }
    if (!ok) {
        if (tx.kind == K_SAV)               // what this write touched is written again next time
            for (int k = 0; k < n; k++)
                if (card_sum[tx.idx[k]] == tx.old_sum[k]) card_sum[tx.idx[k]] = ~tx.old_sum[k];
        tx.step = tx.steps = 0;
        backoff = BACKOFF;
        TRACE("nsv %u: a write failed (%u)\n", (unsigned)frame, (unsigned)st.errors);
        if (st.errors >= ERRORS_MAX) {
            st.on = false;
            why = "err";
        }
        return false;
    }
    if (++tx.step == tx.steps && tx.kind == K_SAV) {
        st.saves++;
        dirty_since = 0;
        TRACE("nsv %u: saved (%u), slowest sector %u us\n", (unsigned)frame, (unsigned)st.saves,
              (unsigned)st.write_us_max);
    }
    return true;
}

// time for a write in this frame: it may run into the next, as long as the
// next game frame still ends before the frame after
static bool time_for(uint32_t t_frame, uint32_t g_us) {
    uint32_t used = time_us_32() - t_frame;
    return !cool && used + w_est + g_us + MARGIN_US <= 2 * FRAME_US;
}

void nsv_frame(uint32_t t_frame, uint32_t g_us) {
    if (!st.on) return;
    frame++;
    w_est -= w_est >> 6;
    if (w_est < W_MIN) w_est = W_MIN;
    for (int k = 0; k < CHECKS && k < (int)nsec; k++) {
        uint32_t i = next_check;
        next_check = i + 1 < nsec ? i + 1 : 0;
        uint32_t s = sector_sum(i);
        if (s != seen_sum[i]) {
            seen_sum[i] = s;
            changed_at[i] = frame;
        }
    }
    const bool may = time_for(t_frame, g_us);
    cool = false;
    if (busy()) {
        if (!may && ++tx.waited < WAIT_MAX) {
            st.waits++;
            return;
        }
        if (!may) st.forced++;
        tx.waited = 0;
        uint32_t f0 = cvf_frames();
        step();
        cool = cvf_frames() != f0;
        return;
    }
    if (backoff) {
        backoff--;
        return;
    }
    bool differs = false, due = false;
    for (uint32_t i = 0; i < nsec; i++) {
        if (seen_sum[i] == card_sum[i]) continue;
        differs = true;
        if (frame - changed_at[i] >= SETTLE) due = true;
    }
    if (!differs) {
        dirty_since = 0;
        return;
    }
    if (!dirty_since) dirty_since = frame;
    if (frame - dirty_since >= MAX_AGE) due = true;
    if (due && may) begin();
}

void nsv_exit(void) {
    if (!st.on) return;
    TRACE("nsv %u: the way back\n", (unsigned)frame);
    const uint32_t t0 = time_us_32();
    if (busy() && tx.journal && tx.step <= tx.n) tx.step = tx.steps = 0;   // not under way yet: all of it, below
    while (busy() && time_us_32() - t0 < EXIT_US && step()) {}
    if (st.on && !busy() && begin())
        while (busy() && time_us_32() - t0 < EXIT_US && step()) {}
    TRACE("nsv: the way back took %u us\n", (unsigned)(time_us_32() - t0));
#if defined(NSV_TRACE) && NSV_TRACE
    const char *p = getenv("NSV_DUMP");
    FILE *df = p ? fopen(p, "wb") : NULL;
    if (df) {
        fwrite(ram - st.off, 1, 0x2000, df);   // (QuickNES's whole 8K)
        fclose(df);
    }
#endif
}

const char *nsv_note(void) {
    static char s[24];
    if (!st.battery) return "";
    if (!st.on && why[0]) snprintf(s, sizeof s, " sav-%s", why);
    else {
        unsigned t = st.write_us_max / 100;
        snprintf(s, sizeof s, " sav %u %u.%u", (unsigned)MIN(st.saves, 99u), MIN(t / 10, 99u), t % 10);
    }
    return s;
}

// ---- the start ---------------------------------------------------------------------------
// the header at P_HDR, marked done
static void mark_done(void) {
    jhdr_t *h = PS(jhdr_t, P_HDR);
    memcpy(secbuf, h, SEC);
    jhdr_t *b = (jhdr_t *)(void *)secbuf;
    b->status = J_DONE;
    b->sum = nsum(secbuf, SEC - 4, SEED_HDR);
    wr(jlba(0), secbuf);
}

// A write a power cut broke off: its sectors into the file again, if the
// file is still the one it names. A .sav's sectors go in the order the
// header lists them, so the cut left the first few new, then perhaps one
// half written, then the rest old: anything else (the file changed on a
// computer since) is left alone.
static void replay(fs_t *fs) {
    tx.stage_at = 0;                    // (its sectors: at P_STAGE)
    if (!cvsd_read(jlba(0), secbuf)) return;
    jhdr_t *h = PS(jhdr_t, P_HDR);
    memcpy(h, secbuf, SEC);
    if (memcmp(h->magic, J_MAGIC, 8) || h->sum != nsum(secbuf, SEC - 4, SEED_HDR) || h->status != J_PENDING) return;
    seq = h->seq;
    const uint32_t n = h->n;
    if (!n || n > JNL_DATA || (h->kind != K_SAV && h->kind != K_STATE) || (h->kind == K_SAV && n > SAV_SECS) ||
        h->path[sizeof h->path - 1]) {
        mark_done();
        return;
    }
    TRACE("nsv: the journal has a write for %s (%u sectors)\n", h->path, (unsigned)n);
    uint32_t data = SEED_DATA;
    for (uint32_t i = 0; i < n; i++) {
        if (!cvsd_read(jlba(1 + (int)i), secbuf)) return;
        data = nsum(secbuf, SEC, data);
        stage_put((int)i, secbuf);
        pump();
    }
    fs_file_t e;
    if (data != h->data_sum || fs_find(fs, h->path, &e) != FS_OK || e.is_dir || e.first_clus != h->clus ||
        e.size != h->size || fs_open(fs, &e) != FS_OK) {
        TRACE("nsv: not put right (the journal's sectors, or the file, aren't the ones it names)\n");
        mark_done();
        return;
    }
    if (h->kind == K_SAV) {
        int phase = 0;                  // 0: new so far, 1: past the one the cut met (old from here)
        for (uint32_t j = 0; j < n; j++) {
            const uint32_t lba = fs_lba(fs, h->idx[j]);
            if (!lba || !cvsd_read(lba, secbuf)) return;
            const uint32_t s = nsum(secbuf, bytes_of(h->size, h->idx[j]), SEED_SECTOR);
            const bool is_new = s == h->new_sum[j], is_old = s == h->old_sum[j];
            if (phase == 0 && is_new) continue;
            if (phase == 1 && !is_old) {
                TRACE("nsv: not put right (sector %u has changed since)\n", (unsigned)h->idx[j]);
                mark_done();
                return;
            }
            phase = 1;
        }
    }
    for (uint32_t j = 0; j < n; j++) {
        const uint32_t lba = fs_lba(fs, h->kind == K_SAV ? h->idx[j] : j);
        stage_get((int)j, secbuf);
        if (!lba || !wr(lba, secbuf)) return;
        pump();
    }
    mark_done();
    st.replayed = true;
    TRACE("nsv: put right\n");
}

// Room for a file of `bytes` that isn't there yet: on FAT32, the free count
// FSInfo keeps, if it does (fs_create would look through the whole FAT for
// it first, seconds on a big card that's nearly full). Elsewhere: yes.
static bool room_for(const fs_t *fs, uint32_t bytes) {
    if (fs->type != FS_FAT32 || !fs->fsinfo_lba || !cvsd_read(fs->fsinfo_lba, secbuf)) return true;
    uint32_t sig1, sig2, free_c;
    memcpy(&sig1, secbuf, 4);
    memcpy(&sig2, secbuf + 484, 4);
    memcpy(&free_c, secbuf + 488, 4);
    if (sig1 != 0x41615252u || sig2 != 0x61417272u || free_c == 0xFFFFFFFFu) return true;
    const uint32_t clus_bytes = SEC << fs->spc_shift;
    return free_c >= (bytes + clus_bytes - 1) / clus_bytes + 1;   // (and one for a folder that grows)
}

static int utf16(const char *s, uint16_t *out) {
    int n = 0;
    for (; s[n]; n++) out[n] = (uint8_t)s[n];
    return n;
}

// /NES/Saves.jnl found (and any write it holds put right), or made (and
// /NES with it) when `make`
static void journal_open(fs_t *fs, bool make) {
    uint16_t nm[12];
    fs_file_t d, f;
    bool made;
    int n = utf16("NES", nm);
    if (make ? fs_mkdir(fs, "/", nm, n, &d, &made) != FS_OK : fs_find(fs, "/NES", &d) != FS_OK) return;
    if (!d.is_dir || (d.attr & FS_A_RDONLY)) return;
    pump();
    n = utf16("Saves.jnl", nm);
    int r = fs_create(fs, "/NES", nm, n, 0, &f, &made);     // (size 0: only if it's there)
    pump();
    if (r == FS_ENOFILE && make && room_for(fs, JNL_SECS * SEC)) {
        r = fs_create(fs, "/NES", nm, n, JNL_SECS * SEC, &f, &made);
        pump();
    }
    if (r != FS_OK) return;
    if (f.is_dir || f.size != JNL_SECS * SEC || (f.attr & FS_A_RDONLY) || fs_open(fs, &f) != FS_OK) return;
    uint32_t *t = PS(uint32_t, P_JLBA);
    for (int i = 0; i < JNL_SECS; i++)
        if (!(t[i] = fs_lba(fs, (uint32_t)i))) return;
    if (made) {                         // (what the card had there: a header that says nothing)
        memset(&tx, 0, sizeof tx);
        if (!put_hdr(J_DONE)) return;
    } else {
        replay(fs);
    }
    st.journal = true;
}

// The ROM's folder (P_FOLDER) and full name (P_RNAME, UTF-16), and where its
// extension starts (name_stem; 0 if there's no name). And whether the folder
// is read-only (fsro would make files there all the same).
static void rom_name(fs_t *fs) {
    const char *path = PS(char, P_LAUNCH);
    const char *slash = strrchr(path, '/');
    const size_t d = slash ? (size_t)(slash - path) : 0;
    char *folder = PS(char, P_FOLDER);
    memcpy(folder, path, d);
    folder[d] = 0;
    uint16_t *nm = PS(uint16_t, P_RNAME);
    const char *rom = slash ? slash + 1 : path;
    int n = rom_clus ? fs_name16(fs, d ? folder : "/", rom_clus, nm, FS_LNAME - 1) : -1;
    if (n <= 0)
        for (n = 0; rom[n] && n < FS_LNAME - 1; n++) nm[n] = (uint8_t)rom[n];
    int stem = n;
    for (int i = n - 1; i > 0; i--)
        if (nm[i] == '.') {
            stem = i;
            break;
        }
    name_stem = d + 1 + (size_t)stem + 6 <= 255 && stem + 6 < FS_LNAME ? stem : 0;
    fs_file_t f;
    ro_folder = d && fs_find(fs, folder, &f) == FS_OK && (f.attr & FS_A_RDONLY);
    named = true;
}

// The ROM's name with another extension: the name at name_at (UTF-16), the
// path the journal names it by at path_at. Its length.
static int file_name(const char *ext, uint32_t name_at, uint32_t path_at) {
    uint16_t *nm = PS(uint16_t, name_at);
    memcpy(nm, PS(uint16_t, P_RNAME), 2 * (size_t)name_stem);
    int len = name_stem;
    nm[len++] = '.';
    for (; *ext; ext++) nm[len++] = (uint8_t)*ext;
    const char *folder = PS(char, P_FOLDER);
    const size_t d = strlen(folder);
    char *path = PS(char, path_at);
    memset(path, 0, 256);
    memcpy(path, folder, d);
    path[d] = '/';
    for (int i = 0; i < len; i++) path[d + 1 + i] = nm[i] < 128 ? (char)nm[i] : '?';   // as fs_find reads a name
    return len;
}

static const char *dir_of(void) {
    const char *folder = PS(char, P_FOLDER);
    return folder[0] ? folder : "/";
}

// a file found or made: its sectors' LBAs (n of them) at f->lba_at
static bool map_file(fs_t *fs, fs_file_t *e, file_t *f, uint32_t n) {
    if (fs_open(fs, e) != FS_OK) return false;
    uint32_t *t = PS(uint32_t, f->lba_at);
    for (uint32_t i = 0; i < n; i++)
        if (!(t[i] = fs_lba(fs, i))) return false;
    f->clus = e->first_clus;
    f->size = (uint32_t)e->size;
    return true;
}

static void sav_open(fs_t *fs) {
    if (!name_stem) {
        why = "name";
        return;
    }
    const int n = file_name("sav", P_NAME, P_PATH);
    const uint16_t *nm = PS(uint16_t, P_NAME);
    fs_file_t f;
    bool made = false;
    int r = fs_create(fs, dir_of(), nm, n, 0, &f, &made);    // (size 0: only if it's there)
    pump();
    if (r == FS_ENOFILE) {
        if (ro_folder) {
            why = "ro";
            return;
        }
        r = room_for(fs, st.size) ? fs_create(fs, dir_of(), nm, n, st.size, &f, &made) : FS_EFULL;
        pump();
    }
    if (r != FS_OK) {
        why = r == FS_EFULL ? "full" : r == FS_EIO ? "card" : "make";
        return;
    }
    if (f.is_dir) {
        why = "dir";
        return;
    }
    if (!made && f.size == 0x2000 && st.size < 0x2000) {   // QuickNES's whole 8K (its own .sav): that
        ram -= st.off;
        st.size = 0x2000;
        st.off = 0;
        nsec = SAV_SECS;
    }
    if (!made && f.size != st.size) {   // another size: not loaded, and left as it is
        why = "size";
        return;
    }
    if (!map_file(fs, &f, &sav, nsec)) {
        why = "open";
        return;
    }
    const uint32_t *t = PS(uint32_t, P_SLBA);
    for (uint32_t i = 0; i < nsec; i++) {
        const uint32_t k = bytes_of(st.size, i);
        if (made) {                     // a new .sav: the RAM as QuickNES starts it
            memset(secbuf, 0, SEC);
            memcpy(secbuf, ram + i * SEC, k);
            if (!wr(t[i], secbuf)) {
                why = "write";
                return;
            }
        } else {
            if (!cvsd_read(t[i], secbuf)) {
                memset(ram, 0xFF, st.size);     // as reset() left it: a fresh start
                why = "read";
                return;
            }
            memcpy(ram + i * SEC, secbuf, k);
        }
        card_sum[i] = seen_sum[i] = sector_sum(i);
        pump();
    }
    st.made = made;
    st.loaded = !made;
    if (f.attr & FS_A_RDONLY) {         // loaded, never written
        why = "ro";
        return;
    }
    st.on = true;
}

// The .state, found (st.state_file), or made when `make` is its size
static void state_open(fs_t *fs, uint32_t make) {
    if (!name_stem) return;
    const int n = file_name("state", P_TNAME, P_TPATH);
    fs_file_t f;
    bool made;
    int r = fs_create(fs, dir_of(), PS(uint16_t, P_TNAME), n, 0, &f, &made);
    pump();
    if (r == FS_ENOFILE && make && !ro_folder && room_for(fs, make)) {
        r = fs_create(fs, dir_of(), PS(uint16_t, P_TNAME), n, make, &f, &made);
        pump();
    }
    if (r != FS_OK || f.is_dir) return;
    state.size = (uint32_t)f.size;      // (another size: neither loaded nor written)
    st.state_file = true;
    st.state_ro = (f.attr & FS_A_RDONLY) != 0;
    if (f.size <= JNL_DATA * SEC && !map_file(fs, &f, &state, (uint32_t)(f.size + SEC - 1) / SEC)) state.size = 0;
}

// the file system kept in the PSRAM (uncached) for the .state to be made
// later, when its own place is the picture's
static void fs_keep(const fs_t *fs) {
    volatile uint32_t *d = CVPSRAM_UNCACHED + P_FS / 4;
    const uint32_t *s = (const uint32_t *)(const void *)fs;
    for (uint32_t i = 0; i < sizeof *fs / 4; i++) d[i] = s[i];
}
static void fs_back(fs_t *fs) {
    volatile uint32_t *s = CVPSRAM_UNCACHED + P_FS / 4;
    uint32_t *d = (uint32_t *)(void *)fs;
    for (uint32_t i = 0; i < sizeof *fs / 4; i++) d[i] = s[i];
    fs->cache_lba = 0xFFFFFFFFu;        // (its sector cache: read again)
}

void nsv_start(fs_t *fs, const cvl_t *b, const uint8_t *h, bool battery, uint8_t *sram, uint32_t rsum,
               void (*pump_fn)(void)) {
    memset(&st, 0, sizeof st);
    st.battery = battery;
    pump = pump_fn;
    rom_sum = rsum;
    memset(PS(char, P_PATH), 0, 256);
    memset(PS(char, P_TPATH), 0, 256);
    if (!b || !b->path[0]) return;
    memcpy(PS(char, P_LAUNCH), b->path, 256);
    rom_clus = b->file_clus;
    // The battery's size: 8K, or a NES 2.0 header's battery-backed PRG RAM
    // (64 << n, 8K at most: QuickNES's). The MMC6 (mapper 4.1: StarTropics)
    // has its 1K at $7000, which is QuickNES's 8K from $1000.
    uint32_t size = 0x2000, off = 0;
    if ((h[7] & 0x0C) == 0x08) {
        const int nv = h[10] >> 4;
        if (nv) size = 64u << nv;
        if (size > 0x2000) size = 0x2000;
        const unsigned mapper = (h[6] >> 4) | (h[7] & 0xF0) | ((h[8] & 0x0Fu) << 8), sub = h[8] >> 4;
        if (mapper == 4 && sub == 1 && size <= 0x1000) off = 0x1000;
    }
    st.size = (uint16_t)size;
    st.off = (uint16_t)off;
    ram = sram + off;
    nsec = (size + SEC - 1) / SEC;
    fs_set_writer(fs, cvsd_write);
    if (battery) {                      // (without one: nothing on the card till the first state)
        journal_open(fs, true);
        rom_name(fs);
        sav_open(fs);
        st.off_why = why;
        if (!st.journal) TRACE("nsv: no journal\n");
        TRACE("nsv: %u bytes at %04X, %s%s%s\n", (unsigned)size, (unsigned)off,
              st.loaded ? "loaded" : st.made ? "made" : "-", st.on ? ", saving" : ", not saving: ", why);
    }
    fs_keep(fs);
    frame = next_check = dirty_since = backoff = 0;
    w_est = W_FIRST;
    memset(changed_at, 0, sizeof changed_at);
#if defined(NSV_TRACE) && NSV_TRACE
    if (getenv("NSV_STARTONLY")) {
        fflush(stdout);
        _exit(0);
    }
#endif
}

// ---- save states -----------------------------------------------------------------------
static uint32_t state_sectors(uint32_t size) { return 1 + (size + SEC - 1) / SEC; }

// The file system back (into fs_room); the first time, the journal put
// right (a cut in a state's write) and the .state looked for
static fs_t *states_find(void *fs_room) {
    fs_t *fs = (fs_t *)fs_room;
    fs_back(fs);
    if (!looked) {
        if (!named) rom_name(fs);
        if (!st.journal) journal_open(fs, false);
        state_open(fs, 0);
        looked = true;
        TRACE("nsv: %s\n", st.state_file ? "a .state is there" : "no .state");
    }
    return fs;
}

bool nsv_state_save(uint32_t size, const nsv_view_t *v, void *fs_room) {
    const uint32_t t0 = time_us_32(), n = state_sectors(size);
    (void)t0;
    while (busy() && step()) pump();    // (a .sav's write under way: the journal takes one at a time)
    fs_t *fs = states_find(fs_room);
    if (!name_stem || n > JNL_DATA || (st.state_file && (state.size != n * SEC || st.state_ro))) return false;
    // its first sector: what the state is
    uint8_t *img = PS(uint8_t, P_SFILE);
    memset(img + SEC + size, 0, n * SEC - SEC - size);
    shdr_t *h = (shdr_t *)(void *)img;
    memset(h, 0, SEC);
    memcpy(h->magic, S_MAGIC, 8);
    memcpy(h->tag, tag, sizeof h->tag);
    h->format = S_FORMAT;
    h->size = size;
    h->rom_sum = rom_sum;
    h->data_sum = nsum(img + SEC, (n - 1) * SEC, SEED_STATE);
    h->crop = v->crop;
    h->quantum = v->quantum;
    h->sum = nsum(img, SEC - 4, SEED_SHDR);
    if (!st.state_file || !st.journal) {  // the file, or the journal, made now
        if (!st.journal) journal_open(fs, true);
        if (!st.state_file) state_open(fs, n * SEC);
        fs_keep(fs);
        if (!st.state_file || state.size != n * SEC || st.state_ro) return false;
    }
    uint32_t data = SEED_DATA;
    for (uint32_t j = 0; j < n; j++) {
        tx.idx[j] = (uint8_t)j;
        data = nsum(img + j * SEC, SEC, data);
    }
    start_tx(&state, K_STATE, (int)n, data, P_SFILE);
    TRACE("nsv %u: a state, %u sectors (%s)\n", (unsigned)frame, (unsigned)n, tx.journal ? "journal" : "no journal");
    while (busy()) {
        if (!step()) return false;
        pump();
    }
    TRACE("nsv: the state took %u us\n", (unsigned)(time_us_32() - t0));
    return true;
}

int nsv_state_load(uint32_t size, nsv_view_t *v, void *fs_room) {
    const uint32_t t0 = time_us_32(), n = state_sectors(size);
    (void)t0;
    states_find(fs_room);
    if (!st.state_file) return 0;
    if (state.size != n * SEC) return -1;
    uint8_t *img = PS(uint8_t, P_SFILE);
    const uint32_t *t = PS(uint32_t, P_TLBA);
    for (uint32_t i = 0; i < n; i++) {
        if (!cvsd_read(t[i], secbuf)) return -1;
        memcpy(img + i * SEC, secbuf, SEC);
        pump();
    }
    const shdr_t *h = (const shdr_t *)(const void *)img;
    if (memcmp(h->magic, S_MAGIC, 8) || h->sum != nsum(img, SEC - 4, SEED_SHDR) ||
        memcmp(h->tag, tag, sizeof h->tag) || h->format != S_FORMAT || h->size != size ||
        h->rom_sum != rom_sum || h->data_sum != nsum(img + SEC, (n - 1) * SEC, SEED_STATE)) {
        TRACE("nsv: the .state isn't this build's, or this game's, or whole\n");
        return -1;
    }
    v->crop = h->crop;
    v->quantum = h->quantum;
    TRACE("nsv: the state took %u us to read\n", (unsigned)(time_us_32() - t0));
    return 1;
}
