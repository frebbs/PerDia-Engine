/* =============================================================================
 * game/lab_chunk_store.c: the CHUNK STORE lab (systems/chunkstore.h: chunks
 * saved and read on a disk thread while the frame runs)
 *
 * What it shows: a square of 64 x 64 chunks (positions -32 to 31 each way:
 * four region files) written as made-up block columns
 * (systems/chunk_sample.h), a few each tick, then read back a few ticks
 * later and checked against what was written. When all 4096 are written the
 * lab starts again from the first with other edits, so chunks are rewritten
 * (larger, smaller) and old space is reused; every 2048 puts it asks for a
 * compaction. FIRE makes the edits bigger. The map shows each chunk: not yet
 * written (dark), handed to the store (blue), read back and right (green),
 * read back WRONG (red, never expected). The readout: the queue (operations
 * and megabytes waiting), what is on the disk and how much the packing
 * saved, the commits, and the WORST time a frame spent in the store's calls
 * (a put copies the blob; nothing waits for the disk).
 *
 * The files are written beside the program, in a folder of this run's own
 * ("lab_chunk_store/<a number>": two programs in the lab at once, a test and
 * a person, say, never touch each other's files), removed when the lab is
 * left; never in the player's save folder.
 *
 * The state holds only what is the same on every run (the edits chosen, the
 * ticks): the labs test plays the lab twice and compares the states byte
 * for byte. The store, its counts and the timings are the machinery, in
 * file-scope statics (as lab_jobs.c keeps its queue), and they differ from
 * run to run on purpose: the disk is as fast as it is. The store is closed
 * (flushed: the one wait for the disk) when the lab is left (lab_on_leave).
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_WIDTH */
#include "core/math.h"
#include "render/font.h"
#include "systems/binfile.h"   /* bin_crc32 */
#include "systems/chunk_sample.h"
#include "systems/chunkstore.h"
#include "game/lab.h"
#include "game/labs_run.h"

typedef struct LabChunkStore {
    int    edit_level;   /* which of EDIT_LEVELS FIRE has picked */
    int    presses;
    Uint64 ticks;
} LabChunkStore;

static void lab_chunk_store_start(LabChunkStore *s, Uint64 seed);
static void lab_chunk_store_update(LabChunkStore *s, const LabTick *t);
static void lab_chunk_store_draw(const LabChunkStore *s, Renderer *r, float alpha, float time);
static void lab_chunk_store_bot(const LabChunkStore *s, Input *in, Uint64 tick);

/* The lab's numbers: chunks, ticks, bytes and screen units. */
enum {
    SIDE = 64, CHUNKS = SIDE * SIDE,      /* the square of chunks */
    PUTS_PER_TICK = 4,                    /* 240 a second: thousands in the labs test's ten seconds */
    READS_PER_TICK = 4,
    READ_BEHIND = 200,                    /* a chunk is read back this many puts after it was put */
    READ_SLOTS = 16,                      /* reads out at once (each with a buffer) */
    READ_BYTES = 160 * 1024,              /* a read buffer: bigger than any made-up column */
    COMPACT_EVERY = 2048,                 /* puts between compactions */
    BOT_PERIOD = 180,
};
static const Uint64 SEED = 7;
static const int   EDIT_LEVELS[] = { 0, 40, 160 };
enum { LEVEL_COUNT = sizeof EDIT_LEVELS / sizeof EDIT_LEVELS[0] };
static const float CELL = 11.0f;
static const float MAP_X = 120.0f, MAP_Y = 140.0f;   /* the map's top left */
static const float TEXT_X = 900.0f, TEXT_Y = 190.0f, TEXT_STEP = 44.0f, TEXT_SIZE = 26.0f;

static const Color DARK  = { 0.08f, 0.1f, 0.16f, 1.0f };
static const Color PUT   = { 0.2f, 0.45f, 1.0f, 1.0f };
static const Color RIGHT = { 0.3f, 1.0f, 0.5f, 1.0f };
static const Color WRONG = { 1.0f, 0.2f, 0.2f, 1.0f };
static const Color HELP  = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The machinery (not the state: see the top) ---------------------------------- */
typedef enum CellState { CELL_NONE, CELL_PUT, CELL_RIGHT, CELL_WRONG } CellState;
static ChunkStore g_store;                      /* zeroed = not open */
static bool       g_tried;                      /* open was tried since the lab started */
static char       g_folder[SAVE_PATH_MAX];      /* this run's folder */
static char       g_problem[SAVE_WHY_MAX];      /* why the store could not open, or "" */
static Uint8      g_blob[CHUNK_SAMPLE_MAX];     /* the column being made */
static Uint8      g_reads[READ_SLOTS][READ_BYTES];
static bool       g_read_busy[READ_SLOTS];
static Uint8      g_cell[CHUNKS];               /* a CellState each */
static Uint32     g_crc[CHUNKS];                /* each chunk's last put's checksum */
static int        g_next, g_round, g_put, g_verified, g_wrong, g_asked, g_answered;
static Uint64     g_worst_ns, g_second_worst_ns, g_second_start;

static int cx_of(int k) { return k % SIDE - SIDE / 2; }
static int cz_of(int k) { return k / SIDE - SIDE / 2; }

/* Removes one file of the store's folder (SDL_EnumerateDirectory calls it a name). */
static SDL_EnumerationResult SDLCALL remove_file(void *data, const char *dir, const char *name)
{
    (void)data;
    char path[SAVE_PATH_MAX];
    if (SDL_snprintf(path, sizeof path, "%s%s", dir, name) < (int)sizeof path) (void)SDL_RemovePath(path);
    return SDL_ENUM_CONTINUE;
}

/* The leave function (lab_on_leave): flushes and closes the store, then
 * removes its files and its folder. */
static void close_store(void)
{
    chunkstore_close(&g_store);
    (void)SDL_EnumerateDirectory(g_folder, remove_file, NULL);
    (void)SDL_RemovePath(g_folder);
}

/* Opens the store in a new folder beside the program (once a start), named
 * by the high-resolution clock: unique to this run. */
static void ensure_store(void)
{
    if (g_tried) return;
    g_tried = true;
    SDL_memset(g_cell, 0, sizeof g_cell);
    SDL_memset(g_read_busy, 0, sizeof g_read_busy);
    g_next = g_round = g_put = g_verified = g_wrong = g_asked = g_answered = 0;
    g_worst_ns = g_second_worst_ns = g_second_start = 0;
    g_problem[0] = '\0';
    const char *base = SDL_GetBasePath();   /* SDL's: not freed */
    SDL_snprintf(g_folder, sizeof g_folder, "%slab_chunk_store/%llu", base != NULL ? base : "",
                 (unsigned long long)SDL_GetPerformanceCounter());
    SaveWhy why = { { 0 } };
    if (!chunkstore_open(&g_store, g_folder, "perdia-labs", 1, true, &why)) {
        SDL_strlcpy(g_problem, why.text, sizeof g_problem);
        return;
    }
    lab_on_leave(close_store);
}

/* Collects the answers that are ready and checks each against the
 * checksum its tag carries (the one of the put it should see). */
static void take_answers(void)
{
    ChunkAnswer a;
    while (chunkstore_answer(&g_store, &a)) {
        const int slot = (int)(a.tag & 0xFFu), k = (int)((a.tag >> 8) & 0xFFFFu);
        const Uint32 crc = (Uint32)(a.tag >> 32);
        const bool right = a.status == REGION_READ_OK && bin_crc32(0, a.dst, a.len) == crc;
        g_cell[k] = right ? CELL_RIGHT : CELL_WRONG;
        g_verified += right;
        g_wrong += !right;
        g_read_busy[slot] = false;
        g_answered++;
    }
}

/* Asks for a few chunks put READ_BEHIND puts ago. */
static void ask_some(void)
{
    for (int n = 0, slot = 0; n < READS_PER_TICK && slot < READ_SLOTS; slot++) {
        if (g_read_busy[slot]) continue;
        const int k = (g_next - READ_BEHIND - n * 7 + 2 * CHUNKS) % CHUNKS;
        n++;
        if (g_cell[k] == CELL_NONE) continue;
        const Uint64 tag = ((Uint64)g_crc[k] << 32) | ((Uint64)k << 8) | (Uint64)slot;
        const ChunkStoreResult r = chunkstore_ask(&g_store, cx_of(k), cz_of(k), g_reads[slot], READ_BYTES, tag);
        if (r == CHUNKSTORE_QUEUED || r == CHUNKSTORE_ANSWERED) {
            g_read_busy[slot] = true;
            g_asked++;
        }
    }
}

/* Puts the next few chunks; a busy queue leaves the rest for next tick. */
static Uint64 put_some(int edits)
{
    Uint64 in_store = 0;
    for (int n = 0; n < PUTS_PER_TICK; n++) {
        const int k = g_next;
        const size_t len = chunk_sample_blob(SEED, cx_of(k), cz_of(k), edits + g_round % 3 * 20, g_blob, sizeof g_blob);
        const Uint64 t0 = SDL_GetTicksNS();
        const ChunkStoreResult r = chunkstore_put(&g_store, cx_of(k), cz_of(k), g_blob, len);
        in_store += SDL_GetTicksNS() - t0;
        if (r != CHUNKSTORE_QUEUED) break;
        g_crc[k] = bin_crc32(0, g_blob, len);
        g_cell[k] = CELL_PUT;
        g_put++;
        g_next = (g_next + 1) % CHUNKS;
        if (g_next == 0) g_round++;
        if (g_put % COMPACT_EVERY == 0) (void)chunkstore_compact(&g_store, 0.2f);
    }
    return in_store;
}

static void lab_chunk_store_start(LabChunkStore *s, Uint64 seed)
{
    (void)seed;   /* the chunks come from the lab's own SEED */
    s->edit_level = 0;
    g_tried = false;   /* the store is opened again (fresh) by the first update */
}

static void lab_chunk_store_update(LabChunkStore *s, const LabTick *t)
{
    s->ticks++;
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->edit_level = (s->edit_level + 1) % LEVEL_COUNT;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->edit_level, (float)GAME_WIDTH * 0.5f);
    }
    ensure_store();
    if (!g_store.made) return;
    /* The time this frame spends in the store's own calls (not in making
     * the columns, which a game does anyway). */
    const Uint64 t0 = SDL_GetTicksNS();
    take_answers();
    ask_some();
    const Uint64 asked = SDL_GetTicksNS() - t0;
    const Uint64 spent = asked + put_some(EDIT_LEVELS[s->edit_level]);
    const Uint64 now = SDL_GetTicksNS();
    if (now - g_second_start > 1000000000u) {   /* the worst of the last second, kept apart */
        g_second_start = now;
        g_second_worst_ns = 0;
    }
    g_worst_ns = SDL_max(g_worst_ns, spent);
    g_second_worst_ns = SDL_max(g_second_worst_ns, spent);
}

static void draw_map(Renderer *r)
{
    for (int k = 0; k < CHUNKS; k++) {
        const Color c = g_cell[k] == CELL_RIGHT ? RIGHT : g_cell[k] == CELL_WRONG ? WRONG : g_cell[k] == CELL_PUT ? PUT : DARK;
        const Vec2 at = vec2(MAP_X + ((float)(k % SIDE) + 0.5f) * CELL, MAP_Y + ((float)(k / SIDE) + 0.5f) * CELL);
        renderer_rect(r, at, CELL - 2.0f, CELL - 2.0f, c);
    }
}

static void line(Renderer *r, int row, const char *text)
{
    font_draw_text(r, text, vec2(TEXT_X, TEXT_Y + (float)row * TEXT_STEP), TEXT_SIZE, FONT_ALIGN_LEFT, HELP);
}

static void lab_chunk_store_draw(const LabChunkStore *s, Renderer *r, float alpha, float time)
{
    (void)alpha;
    (void)time;
    draw_map(r);
    char text[SAVE_WHY_MAX + 32];   /* snprintf never writes past 'sizeof text' bytes */
    if (!g_store.made) {
        snprintf(text, sizeof text, "NO STORE: %s", g_problem);
        line(r, 0, text);
        return;
    }
    const ChunkStoreStats st = chunkstore_stats(&g_store);
    const double mb = 1.0 / (1024.0 * 1024.0);
    const double ratio = st.regions.stored_written > 0 ? (double)st.regions.raw_written / (double)st.regions.stored_written : 0.0;
    snprintf(text, sizeof text, "CHUNKS PUT %d   READ BACK %d   WRONG %d   ROUND %d", g_put, g_verified, g_wrong, g_round + 1);
    line(r, 0, text);
    snprintf(text, sizeof text, "QUEUE %d OPS  %.1f MB   BUSY %llu   SKIPPED FOR NEWER %llu", st.ops_waiting,
             (double)st.bytes_waiting * mb, (unsigned long long)st.busy, (unsigned long long)st.superseded);
    line(r, 1, text);
    snprintf(text, sizeof text, "ON DISK %.1f MB   PACKED %.1f TIMES SMALLER", (double)st.regions.bytes_on_disk * mb, ratio);
    line(r, 2, text);
    snprintf(text, sizeof text, "WRITTEN %llu   READ %llu   COMMITS %llu   COMPACTIONS %llu", (unsigned long long)st.regions.written,
             (unsigned long long)st.regions.read, (unsigned long long)st.regions.commits, (unsigned long long)st.regions.compactions);
    line(r, 3, text);
    snprintf(text, sizeof text, "WORST FRAME IN THE STORE %.3f MS   THIS SECOND %.3f MS", (double)g_worst_ns / 1e6,
             (double)g_second_worst_ns / 1e6);
    line(r, 4, text);
    snprintf(text, sizeof text, "EDITS A CHUNK %d   DISK ERRORS %llu", EDIT_LEVELS[s->edit_level], (unsigned long long)st.errors);
    line(r, 5, text);
    line(r, 7, "FIRE: BIGGER EDITS");
    line(r, 8, "BLUE: HANDED TO THE STORE  GREEN: READ BACK RIGHT  RED: WRONG");
}

static void lab_chunk_store_bot(const LabChunkStore *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick % (Uint64)BOT_PERIOD) < 3;
}

/* The lab's own check, after the labs test has played it twice. What the
 * store promises at any speed of the disk: every read asked is answered,
 * every answer is right, no operation failed; and once flushed, a sample of
 * the chunks put (up to 64, spread over all of them) reads back right from
 * the disk. How MANY were put depends on the disk (the queue answers BUSY
 * while it is full), so only "some" is asked for. */
static void lab_chunk_store_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("chunk_store"), 1, LAB_TEST_TICKS);
    CHECK(g_store.made);
    if (!g_store.made) return;
    SaveWhy why = { { 0 } };
    CHECK(chunkstore_flush(&g_store, &why));
    for (int tries = 0; tries < 10000 && g_answered < g_asked; tries++) {
        take_answers();
        SDL_Delay(1);
    }
    CHECK(g_answered == g_asked && g_wrong == 0 && g_put > 0);
    const int stored = SDL_min(g_put, (int)CHUNKS);
    const int step = SDL_max(1, stored / 64);
    int sample = 0;
    for (int k = 0; k < stored; k += step) {
        const Uint64 tag = ((Uint64)g_crc[k] << 32) | ((Uint64)k << 8);   /* slot 0: every read waits for its answer */
        CHECK(chunkstore_ask(&g_store, cx_of(k), cz_of(k), g_reads[0], READ_BYTES, tag) == CHUNKSTORE_QUEUED);
        g_read_busy[0] = true;
        g_asked++;
        for (int tries = 0; tries < 10000 && g_answered < g_asked; tries++) {
            take_answers();
            if (g_answered < g_asked) SDL_Delay(1);
        }
        sample++;
    }
    CHECK(sample > 0 && g_answered == g_asked && g_wrong == 0 && chunkstore_stats(&g_store).errors == 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(chunk_store, LabChunkStore, "CHUNK STORE", "CHUNKS SAVED AND READ ON A DISK THREAD WHILE THE FRAME RUNS", "save",
           lab_chunk_store_check);
