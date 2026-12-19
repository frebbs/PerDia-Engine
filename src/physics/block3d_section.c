/* =============================================================================
 * physics/block3d_section.c: one section's cells packed through its palette
 *
 * A section holds 4096 cells as INDICES into its palette, 'bits' bits each,
 * in pages of 512 bytes (4096 bits). Index i starts at bit i * bits of the
 * section's cells, so it lies in page (i * bits) / 4096, word
 * ((i * bits) / 32) % 128 of it, from bit (i * bits) % 32 of that word up. As
 * bits divides 32, an index never runs over into the next word.
 *
 * Two speeds of change:
 *   FAST, in place: the new value is in the palette already, or there is a
 *     free entry (its count 0), or the old value's last cell is the one
 *     changing (its entry simply takes the new value): one index written,
 *     two counts moved, the hash moved by one cell's difference.
 *   SLOW, a RE-PACK: the cells are unpacked, changed, and encoded again
 *     canonically (b3_encode: the palette in order of first use, at the
 *     fewest bits) into new pages (b3_adopt), the old pages given back. Used
 *     when the palette is full (one step up the ladder), and when enough
 *     entries have died out to drop at least two steps (block3d.h).
 *
 * Ownership: works on the caller's grid block; the large scratch (a
 * section's cells, an encoding: about 17 KB) is on the stack of one call.
 * ============================================================================= */

#include "physics/block3d_internal.h"

#include <SDL3/SDL_stdinc.h>

/* The palette's size at each width (16: none, the values themselves). */
static Uint32 cap_of(Uint32 bits) { return bits >= 16 ? 0 : 1u << bits; }

/* The fewest bits of the ladder whose palette holds 'n' values (16 past 256). */
static Uint32 bits_for(Uint32 n)
{
    if (n <= 1) return 0;
    if (n <= 2) return 1;
    if (n <= 4) return 2;
    if (n <= 16) return 4;
    if (n <= 256) return 8;
    return 16;
}

Uint32 block3_section_pages(Uint32 bits)
{
    return bits == 8 ? 10u : bits;   /* 8 bits: 8 of cells, the palette's and the counts' */
}

/* The palette and the counts, wherever they are at this width. */
static Block3Cell *palette_of(Block3Grid *g, Block3Section *s)
{
    return s->bits == 8 ? (Block3Cell *)(void *)b3_page(g, s->page[8]) : s->palette;
}
static Uint16 *counts_of(Block3Grid *g, Block3Section *s)
{
    return s->bits == 8 ? (Uint16 *)(void *)b3_page(g, s->page[9]) : s->count;
}

/* Index 'i' of a section at 1 to 16 bits. A page number outside the pool
 * (only a half-written header could hold one) reads as 0. */
static Uint32 index_at(const Block3Grid *g, const Block3Section *s, Uint32 i)
{
    const Uint32 b = s->bits;
    const Uint32 bit = i * b;
    const Uint32 pn = s->page[(bit >> 12) & 15u];
    if (pn >= g->cfg.pages) return 0;
    const Uint32 w = b3_cpage(g, pn)[(bit >> 5) & 127u];
    return (w >> (bit & 31u)) & ((1u << b) - 1u);
}

/* Writes index 'v' at 'i'. */
static void put_index(Block3Grid *g, const Block3Section *s, Uint32 i, Uint32 v)
{
    const Uint32 b = s->bits;
    const Uint32 bit = i * b;
    Uint32 *w = &b3_page(g, s->page[bit >> 12])[(bit >> 5) & 127u];
    const Uint32 mask = ((1u << b) - 1u) << (bit & 31u);
    *w = (*w & ~mask) | (v << (bit & 31u));
}

Block3Cell b3_get(const Block3Grid *g, const Block3Section *s, Uint32 i)
{
    switch (s->bits) {
    case 0: return s->palette[0];
    case 1: case 2: case 4: return s->palette[index_at(g, s, i) & 15u];
    case 8: {
        const Uint32 pn = s->page[8];
        if (pn >= g->cfg.pages) return 0;
        return ((const Block3Cell *)(const void *)b3_cpage(g, pn))[index_at(g, s, i) & 255u];
    }
    case 16: return (Block3Cell)index_at(g, s, i);
    default: return 0;
    }
}

void b3_read(const Block3Grid *g, const Block3Section *s, Block3Cell out[BLOCK3_SECTION_CELLS])
{
    if (s->bits == 0) {
        for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS; i++) out[i] = s->palette[0];
        return;
    }
    for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS; i++) out[i] = b3_get(g, s, i);
}

/* ---- Pages ------------------------------------------------------------------------ */

/* Takes one page from the free stack (the caller has checked there is one). */
static Uint32 take_page(Block3Grid *g)
{
    return b3_free(g)[--g->pages_free];
}

void b3_release(Block3Grid *g, Block3Section *s)
{
    const Uint32 n = block3_section_pages(s->bits);
    for (Uint32 k = n; k-- > 0;) b3_free(g)[g->pages_free++] = s->page[k];   /* last first: the stack hands them out again in order */
    SDL_memset(s->page, 0, sizeof s->page);
    SDL_memset(s->palette, 0, sizeof s->palette);
    SDL_memset(s->count, 0, sizeof s->count);
    s->bits = 0;
    s->used = 1;
    s->count[0] = BLOCK3_SECTION_CELLS;
    s->filled = 0;
    s->scan = 0;
    s->hash = 0;
}

void b3_uniform(Block3Grid *g, Block3Section *s, Block3Cell v)
{
    b3_release(g, s);
    s->palette[0] = v;
    s->filled = v == 0 ? 0 : BLOCK3_SECTION_CELLS;
    s->hash = b3_value(v) * B3_UNIFORM_SUM;
}

/* ---- The canonical encoding ---------------------------------------------------------- */

/* A small open-addressing set of the values seen so far: value -> palette
 * entry. 512 places for at most 257 values, so a probe is short. */
enum { SEEN_SLOTS = 512 };
typedef struct Seen {
    Uint32 key[SEEN_SLOTS];     /* value + 1; 0: an empty place */
    Uint16 entry[SEEN_SLOTS];
} Seen;

/* The entry of 'v', adding it as entry 'n' if it is new ('*added' says). */
static Uint32 seen_find(Seen *seen, Block3Cell v, Uint32 n, bool *added)
{
    Uint32 h = ((Uint32)v * 0x9E3779B1u) >> 23;   /* the top 9 bits: 0..511 */
    while (seen->key[h] != 0) {
        if (seen->key[h] == (Uint32)v + 1u) { *added = false; return seen->entry[h]; }
        h = (h + 1u) & (SEEN_SLOTS - 1u);
    }
    seen->key[h] = (Uint32)v + 1u;
    seen->entry[h] = (Uint16)n;
    *added = true;
    return n;
}

/* Packs 'index[i]' at 'bits' into e->words (bits 1..16). */
static void pack_words(B3Encoded *e, const Uint16 index[BLOCK3_SECTION_CELLS])
{
    const Uint32 b = e->bits;
    SDL_memset(e->words, 0, sizeof(Uint32) * b3_words(b));
    for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS; i++) {
        const Uint32 bit = i * b;
        e->words[bit >> 5] |= (Uint32)index[i] << (bit & 31u);
    }
}

Uint64 b3_encoded_hash(const B3Encoded *e)
{
    if (e->bits == 0) return b3_value(e->palette[0]) * B3_UNIFORM_SUM;
    Uint64 number[256];   /* each entry's number (entries past the palette: 0) */
    for (Uint32 k = 0; k < 256; k++) number[k] = (e->bits != 16 && k < e->count) ? b3_value(e->palette[k]) : 0;
    const Uint32 b = e->bits, mask = (1u << b) - 1u;
    Uint64 h = 0;
    for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS; i++) {
        const Uint32 bit = i * b;
        const Uint32 v = (e->words[bit >> 5] >> (bit & 31u)) & mask;
        const Uint64 n = b == 16 ? b3_value((Block3Cell)v) : number[v & 255u];
        if (n != 0) h += b3_weight(i) * n;
    }
    return h;
}

void b3_encode(const Block3Cell in[BLOCK3_SECTION_CELLS], B3Encoded *e)
{
    Seen seen;
    SDL_memset(seen.key, 0, sizeof seen.key);
    Uint16 index[BLOCK3_SECTION_CELLS];   /* 8 KB on the stack: each cell's entry */
    Uint32 n = 0, filled = 0;
    bool direct = false;
    SDL_memset(e->uses, 0, sizeof e->uses);
    for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS; i++) {
        const Block3Cell v = in[i];
        filled += v != 0;
        if (direct) continue;
        bool added;
        const Uint32 k = seen_find(&seen, v, n, &added);
        if (added) {
            if (n == 256) { direct = true; continue; }   /* a 257th value: no palette */
            e->palette[n++] = v;
        }
        index[i] = (Uint16)k;
        e->uses[k]++;
    }
    e->filled = filled;
    e->reserved = 0;
    if (direct) {
        e->bits = 16;
        e->count = 0;
        SDL_memset(e->palette, 0, sizeof e->palette);
        SDL_memset(e->uses, 0, sizeof e->uses);
        for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS; i++) index[i] = in[i];
    } else {
        e->bits = bits_for(n);
        e->count = n;
        for (Uint32 k = n; k < 256; k++) e->palette[k] = 0;
    }
    if (e->bits != 0) pack_words(e, index);
    e->hash = b3_encoded_hash(e);
}

bool b3_adopt(Block3Grid *g, Block3Section *s, const B3Encoded *e)
{
    const Uint32 need = block3_section_pages(e->bits);
    if (need > g->pages_free + block3_section_pages(s->bits)) return false;
    b3_release(g, s);
    s->bits = (Uint16)e->bits;
    for (Uint32 k = 0; k < need; k++) s->page[k] = take_page(g);
    for (Uint32 k = 0; k < e->bits; k++) SDL_memcpy(b3_page(g, s->page[k]), &e->words[k * BLOCK3_PAGE_WORDS], BLOCK3_PAGE_BYTES);
    if (e->bits == 8) {
        SDL_memcpy(b3_page(g, s->page[8]), e->palette, sizeof e->palette);
        SDL_memcpy(b3_page(g, s->page[9]), e->uses, sizeof e->uses);
        SDL_memset(s->palette, 0, sizeof s->palette);
        SDL_memset(s->count, 0, sizeof s->count);
    } else if (e->bits < 8) {
        SDL_memcpy(s->palette, e->palette, sizeof s->palette);
        SDL_memcpy(s->count, e->uses, sizeof s->count);
    } else {
        SDL_memset(s->palette, 0, sizeof s->palette);
        SDL_memset(s->count, 0, sizeof s->count);
    }
    s->used = (Uint16)e->count;
    s->filled = (Uint16)e->filled;
    s->scan = 0;
    s->hash = e->hash;
    return true;
}

/* Packs 'in' into 's' canonically whether or not anything changed (a
 * re-pack). False, and 's' unchanged, when the pool has too few pages. */
static bool store(Block3Grid *g, Block3Section *s, const Block3Cell in[BLOCK3_SECTION_CELLS])
{
    B3Encoded e;
    b3_encode(in, &e);
    const Uint32 was = s->bits;
    if (e.bits == 0) {
        b3_uniform(g, s, e.palette[0]);
    } else if (!b3_adopt(g, s, &e)) {
        return false;
    }
    if (s->bits != was) g->repacks++;   /* counted here: a load's first packing is not a re-pack */
    return true;
}

int b3_write(Block3Grid *g, Block3Section *s, const Block3Cell in[BLOCK3_SECTION_CELLS])
{
    Block3Cell now[BLOCK3_SECTION_CELLS];
    b3_read(g, s, now);
    int changed = 0;
    for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS; i++) changed += now[i] != in[i];
    if (changed == 0) return 0;
    return store(g, s, in) ? changed : -changed;
}

/* ---- One cell ---------------------------------------------------------------------- */

/* The slow way: unpack, change, encode again. */
static int set_by_repack(Block3Grid *g, Block3Section *s, Uint32 i, Block3Cell v)
{
    Block3Cell cells[BLOCK3_SECTION_CELLS];
    b3_read(g, s, cells);
    cells[i] = v;
    return b3_write(g, s, cells) < 0 ? -1 : 1;
}

/* After an entry died out: re-pack down when the live entries fit a width at
 * most a quarter of this one's palette, or one value is left. A re-pack that
 * finds too few pages is simply not done (going down never needs more). */
static void maybe_shrink(Block3Grid *g, Block3Section *s)
{
    const Uint32 to = bits_for(s->used);
    if (to >= s->bits) return;
    if (s->used != 1 && cap_of(to) * 4u > cap_of(s->bits)) return;
    Block3Cell cells[BLOCK3_SECTION_CELLS];
    b3_read(g, s, cells);
    (void)store(g, s, cells);
}

/* At 16 bits: every 512 changes, count the values; 64 or fewer: re-pack. */
static void direct_check(Block3Grid *g, Block3Section *s)
{
    if (s->filled == 0) { b3_uniform(g, s, 0); return; }
    if (++s->scan < 512) return;
    s->scan = 0;
    Block3Cell cells[BLOCK3_SECTION_CELLS];
    b3_read(g, s, cells);
    Seen seen;
    SDL_memset(seen.key, 0, sizeof seen.key);
    Uint32 n = 0;
    for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS && n <= 64; i++) {
        bool added;
        (void)seen_find(&seen, cells[i], n, &added);
        n += added;
    }
    if (n <= 64) (void)store(g, s, cells);
}

int b3_set(Block3Grid *g, Block3Section *s, Uint32 i, Block3Cell v, Block3Cell *old)
{
    const Block3Cell was = b3_get(g, s, i);
    *old = was;
    if (was == v) return 0;
    if (s->bits == 0) return set_by_repack(g, s, i, v);
    const Sint32 filled_delta = (v != 0) - (was != 0);
    const Uint64 hash_delta = b3_weight(i) * (b3_value(v) - b3_value(was));
    if (s->bits == 16) {
        put_index(g, s, i, v);
        s->filled = (Uint16)(s->filled + filled_delta);
        s->hash += hash_delta;
        direct_check(g, s);
        return 1;
    }
    Block3Cell *pal = palette_of(g, s);
    Uint16 *cnt = counts_of(g, s);
    const Uint32 cap = cap_of(s->bits);
    const Uint32 oi = index_at(g, s, i);
    Uint32 ni = cap, free_entry = cap;
    for (Uint32 k = 0; k < cap; k++) {
        if (cnt[k] > 0 && pal[k] == v) { ni = k; break; }
        if (cnt[k] == 0 && free_entry == cap) free_entry = k;
    }
    if (ni == cap && cnt[oi] == 1) {
        pal[oi] = v;   /* the old value's last cell: its entry becomes the new value's */
    } else {
        if (ni == cap) {
            if (free_entry == cap) return set_by_repack(g, s, i, v);   /* full: one step up */
            ni = free_entry;
            pal[ni] = v;
            s->used++;
        }
        put_index(g, s, i, ni);
        cnt[oi]--;
        cnt[ni]++;
    }
    s->filled = (Uint16)(s->filled + filled_delta);
    s->hash += hash_delta;
    if (cnt[oi] == 0 && ni != oi) {
        s->used--;
        maybe_shrink(g, s);
    }
    return 1;
}
