/* =============================================================================
 * physics/block3d_store.h: where a block world's edited columns are kept
 *                          (a STORE), as a table of functions, and a store
 *                          in memory for tests and labs
 *
 * A column of a block grid that was never edited is not kept anywhere: its
 * generator makes it again from the seed (physics/block3d_gen.h). A column
 * that was edited is kept as its blob (physics/block3d_blob.h) in a STORE,
 * keyed by its position (cx, cz), and read back from there when it is
 * wanted again. The streamer (physics/block3d_stream.h) asks the store first
 * for every column it loads, and puts every edited column into it before
 * the column is unloaded, and at a save.
 *
 * A store is a TABLE OF FUNCTIONS (Block3Store) and a pointer to the store's
 * own data ('self'), so the engine's save code (region files on a disk
 * thread), a game's own, or the one in memory below can stand behind it.
 * Each call may answer LATER (a disk is slow and the frame must not wait):
 *
 *     ask(cx, cz, dst, cap, tag)    start reading column (cx, cz) into 'dst'
 *                                   ('cap' bytes; BORROWED until its answer
 *                                   is collected). QUEUED: an answer comes
 *                                   later; ANSWERED: an answer is waiting
 *                                   now; BUSY: nothing taken, ask again.
 *     answer(&a)                    collects one answer (false: none yet):
 *                                   FOUND (a.len bytes in a.dst), MISSING
 *                                   (never kept: generate it), DAMAGED
 *                                   (unreadable: generate it, the edits are
 *                                   lost), TOO_SMALL (a.len is what it needs)
 *     put(cx, cz, blob, len)        keep this blob for (cx, cz), COPIED at
 *                                   once (the caller's bytes are free on
 *                                   return). QUEUED, or BUSY: nothing taken
 *     flush()                       WAITS until every put is kept and every
 *                                   ask answered (a save point, quitting);
 *                                   false if anything failed since the last
 *
 * There is no "is it there?" question on its own: asking for a blob that is
 * not there answers MISSING, which is the same question and its answer in
 * one trip to the disk. A store answers an ask with what the puts made
 * BEFORE it left (a column put on unloading and asked for again before the
 * disk caught up comes back as it was left).
 *
 * THREADS: every function of the table is called on the game's main thread
 * only (one owner), as the streamer does; what the store does behind them
 * (a disk thread) is its own business.
 *
 * THE STORE IN MEMORY (Block3MemStore): blobs in one block of bytes the store
 * allocates once (block3_memstore_init), found by position through a small
 * table; a put replaces the column's blob; when the bytes run out the live
 * blobs are moved down together (compacted) and, if there is still no room,
 * the put is BUSY. It can be made to answer late, 'delay' answer() calls
 * after an ask (a test of the late path), and to refuse puts (BUSY) while
 * 'busy' is set. Not saved anywhere: it lives as long as the program.
 *
 * Ownership: a Block3Store holds only borrowed pointers ('self' and the
 * functions). A Block3MemStore OWNS its two blocks (block3_memstore_free).
 *
 * Example (from tests/test_block3d_stream.c):
 *     c.store = store;
 *     ...
 *     REQUIRE(block3_memstore_init(&m, 256, 8u << 20));
 *     const Block3Store store = block3_memstore(&m);
 *     ...
 *     Block3StreamConfig cfg = config_for(&store, NULL);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>

/* What an ask or a put did. */
typedef enum Block3StoreResult {
    BLOCK3_STORE_QUEUED = 0,   /* taken: an answer (or the write) comes later */
    BLOCK3_STORE_ANSWERED,     /* an ask answered at once: collect it with answer() */
    BLOCK3_STORE_BUSY,         /* full for now: nothing taken, try again later */
    BLOCK3_STORE_REFUSED,      /* never: a blob too big, a store not open or read-only */
} Block3StoreResult;

/* What an answer says. */
typedef enum Block3StoreFound {
    BLOCK3_STORE_FOUND = 0,    /* 'len' bytes of the blob are in 'dst' */
    BLOCK3_STORE_MISSING,      /* never kept: make it from the seed */
    BLOCK3_STORE_DAMAGED,      /* kept but unreadable: make it from the seed (its edits are lost) */
    BLOCK3_STORE_TOO_SMALL,    /* 'dst' was too small: 'len' is the size it needs */
} Block3StoreFound;

/* One answer to an ask. */
typedef struct Block3StoreAnswer {
    Sint32           cx, cz;   /* the column asked for */
    Uint64           tag;      /* the asker's own number, from ask() */
    void            *dst;      /* the asker's buffer (its own again now) */
    size_t           len;      /* FOUND: the bytes in dst; TOO_SMALL: the bytes needed */
    Block3StoreFound found;
} Block3StoreAnswer;

/* A store: its data and its four functions (see above). */
typedef struct Block3Store {
    void *self;   /* BORROWED: the store's own data, handed to each function */
    Block3StoreResult (*ask)(void *self, Sint32 cx, Sint32 cz, void *dst, size_t cap, Uint64 tag);
    bool (*answer)(void *self, Block3StoreAnswer *out);
    Block3StoreResult (*put)(void *self, Sint32 cx, Sint32 cz, const void *blob, size_t len);
    bool (*flush)(void *self);
} Block3Store;

/* ---- The store in memory ------------------------------------------------------------ */

enum { BLOCK3_MEMSTORE_ASKS = 256 };   /* asks not yet collected, at most */

/* One kept blob (the store's own). */
typedef struct Block3MemEntry {
    Sint32 cx, cz;
    Uint32 live;      /* 1: holds a blob */
    Uint32 len;
    size_t at;        /* its bytes' offset in 'bytes' */
} Block3MemEntry;

/* One ask waiting for its answer (the store's own). */
typedef struct Block3MemAsk {
    Sint32 cx, cz;
    void  *dst;       /* BORROWED from the asker */
    size_t cap;
    Uint64 tag;
    Uint32 wait;      /* empty answer() calls still to pass before it is given */
    Uint32 reserved;
} Block3MemAsk;

/* The store in memory. Read the counts; change it through the calls. */
typedef struct Block3MemStore {
    Block3MemEntry *entries;     /* OWNED: 'capacity' places, open addressing by position */
    Uint8          *bytes;       /* OWNED: 'byte_cap' bytes of blobs */
    Uint32          capacity;    /* a power of two */
    Uint32          count;       /* blobs kept */
    size_t          byte_cap, byte_used;
    Block3MemAsk    asks[BLOCK3_MEMSTORE_ASKS];
    Uint32          ask_first, ask_count;
    Uint32          delay;       /* answer() calls an ask waits before it is answered (tests: 0) */
    bool            busy;        /* tests: while set, every put is BUSY */
    Uint64          puts, reads, found, busy_puts, compactions;
} Block3MemStore;

/* Makes an empty store for up to 'blobs' columns (rounded up to a power of
 * two, twice over for the table) and 'bytes' bytes of blobs, allocated once.
 * False when the memory could not be had (logged). */
bool block3_memstore_init(Block3MemStore *m, Uint32 blobs, size_t bytes);

/* Frees the store's memory; '*m' is zeroed. Safe on a zeroed store. */
void block3_memstore_free(Block3MemStore *m);

/* The table of functions for 'm' (it borrows 'm': keep 'm' where it is). */
Block3Store block3_memstore(Block3MemStore *m);

/* The blob kept for (cx, cz) and its length, or NULL (a test's look). */
const Uint8 *block3_memstore_peek(const Block3MemStore *m, Sint32 cx, Sint32 cz, size_t *len);
