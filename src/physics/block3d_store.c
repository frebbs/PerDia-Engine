/* =============================================================================
 * physics/block3d_store.c: the store in memory behind the Block3Store table
 *
 * The blobs sit one after another in 'bytes', each found through a table of
 * entries by position (open addressing: a position's hash picks a place, and
 * the next places are tried until the position or an empty place is met).
 * Nothing is ever removed from the table (a column once kept stays kept), so
 * no place is left empty by a removal and a search never stops too early.
 * A put of a column already kept writes its new blob at the end and leaves
 * the old bytes as waste; when the end is reached the live blobs are moved
 * down over the waste (compaction) in the order they lie in.
 *
 * Asks wait in a small ring; answer() gives them in the order asked, each
 * once 'delay' answer() calls that found nothing to give have passed since it
 * was asked (0: at once): a store that answers a few frames late.
 *
 * Ownership: 'entries' and 'bytes' are the store's (SDL_malloc in init,
 * SDL_free in free). An ask's 'dst' is the asker's.
 * ============================================================================= */

#include "physics/block3d_store.h"

#include <SDL3/SDL.h>

/* The place to start looking for (cx, cz). */
static Uint32 place_of(const Block3MemStore *m, Sint32 cx, Sint32 cz)
{
    Uint64 h = ((Uint64)(Uint32)cx << 32) ^ (Uint64)(Uint32)cz;
    h = (h ^ (h >> 31)) * 0x9E3779B97F4A7C15ull;
    return (Uint32)(h >> 32) & (m->capacity - 1u);
}

/* The entry of (cx, cz), or the empty place where it would go (NULL: full). */
static Block3MemEntry *entry_of(const Block3MemStore *m, Sint32 cx, Sint32 cz)
{
    Uint32 at = place_of(m, cx, cz);
    for (Uint32 tried = 0; tried < m->capacity; tried++, at = (at + 1u) & (m->capacity - 1u)) {
        Block3MemEntry *e = &m->entries[at];
        if (!e->live || (e->cx == cx && e->cz == cz)) return e;
    }
    return NULL;
}

bool block3_memstore_init(Block3MemStore *m, Uint32 blobs, size_t bytes)
{
    SDL_zerop(m);
    Uint32 cap = 16;
    while (cap < 2u * blobs && cap < (1u << 30)) cap *= 2u;
    m->entries = SDL_calloc(cap, sizeof *m->entries);
    m->bytes = SDL_malloc(bytes > 0 ? bytes : 1);
    if (m->entries == NULL || m->bytes == NULL) {
        SDL_Log("block3_memstore_init: no memory for %u blobs and %zu bytes", (unsigned)blobs, bytes);
        block3_memstore_free(m);
        return false;
    }
    m->capacity = cap;
    m->byte_cap = bytes;
    return true;
}

void block3_memstore_free(Block3MemStore *m)
{
    SDL_free(m->entries);
    SDL_free(m->bytes);
    SDL_zerop(m);
}

/* Moves the live blobs down over the waste, lowest first, leaving out
 * 'skip' (a blob about to be replaced: its bytes are waste too). A blob only
 * ever moves down, onto bytes already passed, so none is overwritten before
 * it is moved (SDL_memmove copes with a blob overlapping its own new place). */
static void compact(Block3MemStore *m, const Block3MemEntry *skip)
{
    size_t to = 0;
    const Block3MemEntry *last = NULL;   /* the blob moved last: the next lies above it */
    for (;;) {
        Block3MemEntry *next = NULL;     /* the live blob lying lowest above 'last' */
        for (Uint32 i = 0; i < m->capacity; i++) {
            Block3MemEntry *e = &m->entries[i];
            if (!e->live || e == skip) continue;
            const bool above = last == NULL || e->at > last->at || (e->at == last->at && e > last);
            if (above && (next == NULL || e->at < next->at || (e->at == next->at && e < next))) next = e;
        }
        if (next == NULL) break;
        SDL_memmove(m->bytes + to, m->bytes + next->at, next->len);
        next->at = to;
        to += next->len;
        last = next;
    }
    m->byte_used = to;
    m->compactions++;
}

static Block3StoreResult mem_put(void *self, Sint32 cx, Sint32 cz, const void *blob, size_t len)
{
    Block3MemStore *m = self;
    if (len > m->byte_cap || len > 0xFFFFFFFFu) return BLOCK3_STORE_REFUSED;
    Block3MemEntry *e = entry_of(m, cx, cz);
    const bool fresh = e != NULL && !e->live;
    if (m->busy || e == NULL || (fresh && m->count + 1u > m->capacity / 2u)) {
        m->busy_puts++;
        return BLOCK3_STORE_BUSY;
    }
    if (m->byte_used + len > m->byte_cap) {   /* compact, if that makes room: else change nothing */
        size_t others = 0;
        for (Uint32 i = 0; i < m->capacity; i++) {
            if (m->entries[i].live && &m->entries[i] != e) others += m->entries[i].len;
        }
        if (others + len > m->byte_cap) {
            m->busy_puts++;
            return BLOCK3_STORE_BUSY;
        }
        compact(m, e);
    }
    SDL_memcpy(m->bytes + m->byte_used, blob, len);
    if (fresh) m->count++;
    *e = (Block3MemEntry){ .cx = cx, .cz = cz, .live = 1, .len = (Uint32)len, .at = m->byte_used };
    m->byte_used += len;
    m->puts++;
    return BLOCK3_STORE_QUEUED;
}

static Block3StoreResult mem_ask(void *self, Sint32 cx, Sint32 cz, void *dst, size_t cap, Uint64 tag)
{
    Block3MemStore *m = self;
    if (m->ask_count >= BLOCK3_MEMSTORE_ASKS) return BLOCK3_STORE_BUSY;
    Block3MemAsk *a = &m->asks[(m->ask_first + m->ask_count) % BLOCK3_MEMSTORE_ASKS];
    *a = (Block3MemAsk){ .cx = cx, .cz = cz, .dst = dst, .cap = cap, .tag = tag, .wait = m->delay };
    m->ask_count++;
    m->reads++;
    return m->delay == 0 ? BLOCK3_STORE_ANSWERED : BLOCK3_STORE_QUEUED;
}

static bool mem_answer(void *self, Block3StoreAnswer *out)
{
    Block3MemStore *m = self;
    if (m->ask_count == 0) return false;
    Block3MemAsk *a = &m->asks[m->ask_first];
    if (a->wait > 0) {   /* not yet: every waiting ask comes one call nearer */
        for (Uint32 k = 0; k < m->ask_count; k++) {
            Block3MemAsk *b = &m->asks[(m->ask_first + k) % BLOCK3_MEMSTORE_ASKS];
            if (b->wait > 0) b->wait--;
        }
        return false;
    }
    m->ask_first = (m->ask_first + 1u) % BLOCK3_MEMSTORE_ASKS;
    m->ask_count--;
    *out = (Block3StoreAnswer){ .cx = a->cx, .cz = a->cz, .tag = a->tag, .dst = a->dst, .found = BLOCK3_STORE_MISSING };
    const Block3MemEntry *e = entry_of(m, a->cx, a->cz);
    if (e == NULL || !e->live) return true;
    out->len = e->len;
    if (e->len > a->cap) {
        out->found = BLOCK3_STORE_TOO_SMALL;
        return true;
    }
    SDL_memcpy(a->dst, m->bytes + e->at, e->len);
    out->found = BLOCK3_STORE_FOUND;
    m->found++;
    return true;
}

static bool mem_flush(void *self)
{
    Block3MemStore *m = self;
    for (Uint32 k = 0; k < m->ask_count; k++) m->asks[(m->ask_first + k) % BLOCK3_MEMSTORE_ASKS].wait = 0;
    return true;
}

Block3Store block3_memstore(Block3MemStore *m)
{
    return (Block3Store){ .self = m, .ask = mem_ask, .answer = mem_answer, .put = mem_put, .flush = mem_flush };
}

const Uint8 *block3_memstore_peek(const Block3MemStore *m, Sint32 cx, Sint32 cz, size_t *len)
{
    const Block3MemEntry *e = m->capacity > 0 ? entry_of(m, cx, cz) : NULL;
    if (e == NULL || !e->live) return NULL;
    if (len != NULL) *len = e->len;
    return m->bytes + e->at;
}
