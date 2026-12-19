/* =============================================================================
 * physics/block3d_chunkstore.c: the streamer's store table over a ChunkStore
 * (the job and the rules are in block3d_chunkstore.h)
 *
 * Four small functions that translate between two sets of names. Each is
 * called on the game's main thread only, as the chunk store requires; the
 * 'self' pointer every one gets is the ChunkStore the table was made from.
 * ============================================================================= */

#include "physics/block3d_chunkstore.h"

/* A chunk store's result as the streamer's. */
static Block3StoreResult result_of(ChunkStoreResult r)
{
    switch (r) {
    case CHUNKSTORE_QUEUED:   return BLOCK3_STORE_QUEUED;
    case CHUNKSTORE_ANSWERED: return BLOCK3_STORE_ANSWERED;
    case CHUNKSTORE_BUSY:     return BLOCK3_STORE_BUSY;
    default:                  return BLOCK3_STORE_REFUSED;
    }
}

static Block3StoreResult cs_ask(void *self, Sint32 cx, Sint32 cz, void *dst, size_t cap, Uint64 tag)
{
    return result_of(chunkstore_ask((ChunkStore *)self, cx, cz, dst, cap, tag));
}

static bool cs_answer(void *self, Block3StoreAnswer *out)
{
    ChunkAnswer a;
    if (!chunkstore_answer((ChunkStore *)self, &a)) return false;
    Block3StoreFound found = BLOCK3_STORE_DAMAGED;   /* every other failure: unreadable, make it again */
    if (a.status == REGION_READ_OK) found = BLOCK3_STORE_FOUND;
    else if (a.status == REGION_READ_MISSING) found = BLOCK3_STORE_MISSING;
    else if (a.status == REGION_READ_TOO_SMALL) found = BLOCK3_STORE_TOO_SMALL;
    *out = (Block3StoreAnswer){ .cx = a.cx, .cz = a.cz, .tag = a.tag, .dst = a.dst, .len = a.len, .found = found };
    return true;
}

static Block3StoreResult cs_put(void *self, Sint32 cx, Sint32 cz, const void *blob, size_t len)
{
    return result_of(chunkstore_put((ChunkStore *)self, cx, cz, blob, len));
}

static bool cs_flush(void *self)
{
    SaveWhy why;
    return chunkstore_flush((ChunkStore *)self, &why);
}

Block3Store block3_chunkstore(ChunkStore *cs)
{
    return (Block3Store){ .self = cs, .ask = cs_ask, .answer = cs_answer, .put = cs_put, .flush = cs_flush };
}
