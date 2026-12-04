/* =============================================================================
 * systems/worldchanges.h: what the player changed in a world made from a seed
 *
 * A world made chunk by chunk from a seed (physics/landgen.h, mapgen.h, a
 * height map) is a PURE FUNCTION of the seed and the chunk's number: what
 * stands in a chunk is simply made again whenever it comes into view. What
 * the player DID to it is not: a crate broken, a wall dug out, a block
 * built, a door left open. This is the record of those changes, so that a
 * chunk made again can be put back the way the player left it.
 *
 * Each change is three numbers: the CHUNK (the game's own number for a
 * piece of its world: a strip of land, a room, a grid cell of chunks), the
 * LOCAL INDEX of the thing inside that chunk (the game numbers its things
 * the same way every time it makes the chunk: 0 for the chunk's crate, a
 * cell index for a dug cell, ...), and its NEW STATE (the game's own
 * number: 1 "broken", a block kind, a door's opening). A thing with no
 * record is as the seed made it. The engine reads none of the numbers.
 *
 * Pattern: a fixed pool, no allocation. The record is a plain struct the
 * game owns (in its World: about 96 KB at WORLDCHANGES_MAX, so a World
 * lives in static memory or the heap, never in a function's stack frame).
 * The changes are kept SORTED by chunk, then index, so a question is a
 * binary search (about 12 looks for 4096 changes) and a chunk's changes
 * sit side by side (worldchanges_of_chunk gives them as one run). No
 * events: each call returns what it did.
 *
 * FORGETTING is explicit, because the room is fixed. When the record is
 * full and a NEW change comes (changing a thing already recorded never
 * needs room), the policy chosen at worldchanges_init says what happens:
 *   WORLDCHANGES_FORGET_FARTHEST  the change whose chunk is farthest from
 *       the new change's chunk is forgotten (the oldest of those, if
 *       several are as far): the player is where he changes things, so
 *       what he left far behind goes first. Used by arena/.
 *   WORLDCHANGES_FORGET_OLDEST    the change written longest ago goes.
 *   WORLDCHANGES_FORGET_NOTHING   the new change is refused (set returns
 *       false): for a world that must never lose a change, and that
 *       checks the answer (or sizes its world so it cannot fill).
 * A forgotten thing comes back as the seed made it. 'forgotten' counts
 * them, so a test (or a Debug HUD) can see that it happens.
 *
 * Example (from arena/game/world.c and world_objects.c):
 *     worldchanges_init(&w->changes, WORLDCHANGES_FORGET_FARTHEST);
 *     worldchanges_set(&w->changes, chunk, CHUNK_CRATE, CRATE_BROKEN);
 *     int state = 0;
 *     return worldchanges_get(&w->changes, chunk, CHUNK_CRATE, &state) && state == CRATE_BROKEN;
 * ============================================================================= */
#pragma once

#include <stdbool.h>

/* The most changes a record holds: the size of its array. Every one is
 * 24 bytes (sizeof (WorldChange) on a 64-bit machine), so 96 KB in all. */
enum { WORLDCHANGES_MAX = 4096 };

/* What happens when the record is full and a new change comes (above). */
typedef enum WorldForget {
    WORLDCHANGES_FORGET_FARTHEST,   /* forget the change farthest from the new one's chunk */
    WORLDCHANGES_FORGET_OLDEST,     /* forget the change written longest ago */
    WORLDCHANGES_FORGET_NOTHING,    /* keep every change, refuse the new one */
} WorldForget;

/* One change: the thing 'index' of chunk 'chunk' is now in 'state'. */
typedef struct WorldChange {
    long         chunk;   /* the game's number for the piece of world */
    int          index;   /* which thing in it (the game's own numbering) */
    int          state;   /* what it is now (the game's own number) */
    unsigned int stamp;   /* when it was written (a count of writes): the "oldest" is the lowest */
} WorldChange;

/* The record. Read the fields freely; change them only through the calls,
 * which keep 'items' sorted. */
typedef struct WorldChanges {
    WorldChange  items[WORLDCHANGES_MAX];   /* items[0 .. count-1], sorted by chunk, then index */
    int          count;                     /* changes in use */
    WorldForget  policy;                    /* what to do when full */
    unsigned int next_stamp;                /* the stamp of the next write (wraps after 4 billion writes: harmless, see the .c) */
    long         forgotten;                 /* changes forgotten (or refused) for want of room, since init */
} WorldChanges;

/* Empties the record and sets its forgetting policy. Every field is
 * written, so 'c' may hold anything before (a World just memset to 0 is
 * fine too: that is an empty record that forgets the farthest). */
void worldchanges_init(WorldChanges *c, WorldForget policy);

/* Forgets every change (the policy is kept). */
void worldchanges_clear(WorldChanges *c);

/* Records that thing 'index' of chunk 'chunk' is now in 'state', or
 * changes its record if it has one. When the record is full and this is a
 * new thing, one change is forgotten by the policy first. False only when
 * nothing was written: FORGET_NOTHING and full. */
bool worldchanges_set(WorldChanges *c, long chunk, int index, int state);

/* True if thing 'index' of chunk 'chunk' has a change recorded; its state
 * is written to '*state' (an out-pointer: may be NULL when only the yes
 * or no is wanted). False (and '*state' untouched) for a thing as the seed
 * made it. */
bool worldchanges_get(const WorldChanges *c, long chunk, int index, int *state);

/* Forgets the change of one thing, so it is as the seed made it again (a
 * crate that grows back, a hole filled in). True if it had one. */
bool worldchanges_unset(WorldChanges *c, long chunk, int index);

/* The changes of chunk 'chunk', sorted by index: returns a pointer to the
 * first and writes how many to '*count' (0, and NULL returned, if none).
 * The pointer is BORROWED: it points into the record and is good only
 * until the next call that changes it. For putting a chunk back as it
 * was left, every change at once. */
const WorldChange *worldchanges_of_chunk(const WorldChanges *c, long chunk, int *count);
