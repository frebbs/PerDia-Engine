/* =============================================================================
 * physics/blocklight3d.c: the block light's block, its storage and its reads
 *
 * Making a light (the block laid out from offsets, the kinds' numbers packed),
 * the hash, one cell's light written (a section's page taken when it stops
 * being one value, given back by bl3_collapse_some when it is one value
 * again), the stamps a mesher reads, the links between neighbouring columns,
 * and every read a game or a mesher makes. The work that spreads light is in
 * blocklight3d_flow.c (the queues) and blocklight3d_column.c (a column's own
 * light, on a job or not).
 *
 * Ownership: the light's block is the caller's; nothing here allocates. Two
 * small tables of hash weights are made once, on the main thread, by
 * blocklight3_init (static, read only after that).
 * ============================================================================= */

#include "physics/blocklight3d_internal.h"

#include <SDL3/SDL.h>

/* No padding anywhere: the same calls give the same bytes. */
_Static_assert(sizeof(BlockLight3Config) == 40, "BlockLight3Config has padding");
_Static_assert(sizeof(BlockLight3Section) == 24, "BlockLight3Section has padding");
_Static_assert(sizeof(BlockLight3Column) == 584, "BlockLight3Column has padding");
_Static_assert(sizeof(BlockLight3) == 232, "BlockLight3 has padding");
_Static_assert(BLOCK3_MAX_SECTIONS * BLOCK3_SECTION_CELLS <= (1 << 18), "a cell inside its column needs more than 18 bits");

/* ---- The hash -------------------------------------------------------------------------- */

static Uint64 g_cell_weight[BLOCK3_SECTION_CELLS];   /* b3_weight(i): made once by blocklight3_init */
static Uint64 g_byte_value[256];                     /* bl3_value's numbers */
static Uint64 g_weight_sum;                          /* the sum of the cell weights */
static bool   g_tables_made;

static void make_tables(void)
{
    if (g_tables_made) return;
    Uint64 sum = 0;
    for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS; i++) {
        g_cell_weight[i] = b3_weight(i);
        sum += g_cell_weight[i];
    }
    g_weight_sum = sum;
    g_byte_value[0] = 0;
    for (Uint32 b = 1; b < 256; b++) g_byte_value[b] = b3_mix((Uint64)b * 0xD1B54A32D192ED03ull + 0x8CB92BA72F3D8DD7ull);
    g_tables_made = true;
}

Uint64 bl3_section_weight(Sint32 cx, Sint32 cz, Uint32 sy)
{
    const Uint64 at = ((Uint64)(Uint32)cx << 32) | (Uint64)(Uint32)cz;
    return b3_mix(at ^ ((Uint64)(sy + 1u) * 0x9E3779B97F4A7C15ull) ^ 0x4C49474854334421ull) | 1u;
}

Uint64 bl3_value(Uint8 b) { return g_byte_value[b]; }
Uint64 bl3_cell_weight(Uint32 i) { return g_cell_weight[i & 4095u]; }

Uint64 bl3_page_hash(const Uint8 *bytes, Uint64 weight)
{
    Uint64 sum = 0;
    for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS; i++) sum += g_byte_value[bytes[i]] * g_cell_weight[i];
    return sum * weight;
}

Uint64 bl3_uniform_hash(Uint8 u, Uint64 weight) { return g_byte_value[u] * g_weight_sum * weight; }

/* ---- Making a light ------------------------------------------------------------------ */

BlockLight3Config blocklight3_config(const Block3Grid *g, Uint32 kinds, Uint32 pages, Uint32 queue)
{
    BlockLight3Config c;
    SDL_zero(c);
    c.columns = g->cfg.columns;
    c.sections = g->cfg.sections;
    c.y_min = g->cfg.y_min;
    c.kinds = kinds;
    c.pages = pages;
    c.reserve = SDL_max(1u, pages / 16u);
    c.queue = queue;
    c.budget = BLOCKLIGHT3_DEFAULT_BUDGET;
    c.delay = 1;
    return c;
}

size_t blocklight3_bytes(const BlockLight3Config *cfg)
{
    return BLOCKLIGHT3_BYTES(cfg->columns, cfg->sections, cfg->kinds, cfg->pages, cfg->queue);
}

/* A kind's numbers, packed (see blocklight3d_internal.h). */
static Uint16 pack_kind(const Block3Kind *k)
{
    const bool blocked = k->sight == BLOCK3_SIGHT_OPAQUE || k->dims >= 15u;
    const Uint32 cost = blocked ? BL3_BLOCKED : 1u + k->dims;
    const Uint32 beam = (!blocked && k->dims == 0) ? BL3_BEAM : 0u;
    return (Uint16)(cost | beam | (SDL_min(k->light, 15u) << BL3_EMIT_SHIFT));
}

static bool config_ok(const BlockLight3Config *cfg)
{
    return cfg->columns >= 1 && cfg->columns <= BLOCKLIGHT3_MAX_COLUMNS && cfg->sections >= 1 &&
           cfg->sections <= BLOCK3_MAX_SECTIONS && cfg->kinds >= 1 && cfg->kinds <= BLOCK3_MAX_KINDS &&
           cfg->queue >= BLOCKLIGHT3_MIN_QUEUE && cfg->reserve <= cfg->pages && cfg->budget >= 1;
}

bool blocklight3_init(BlockLight3 *L, size_t bytes, const BlockLight3Config *cfg, const Block3Kind *kinds)
{
    if (!config_ok(cfg) || !block3_kinds_check(kinds, cfg->kinds)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "blocklight3_init: a config out of range (%u columns, %u sections, %u queue)",
                     (unsigned)cfg->columns, (unsigned)cfg->sections, (unsigned)cfg->queue);
        return false;
    }
    const size_t total = blocklight3_bytes(cfg);
    if (bytes < total || ((size_t)L & 7u) != 0) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "blocklight3_init: the block is too small or not aligned (%zu of %zu bytes)", bytes, total);
        return false;
    }
    make_tables();
    SDL_memset(L, 0, total);   /* every byte known: two lights made alike are alike byte for byte */
    L->magic = BLOCKLIGHT3_MAGIC;
    L->bytes = total;
    L->cfg = *cfg;
    L->at_info = BLOCKLIGHT3_ROUND8_(sizeof(BlockLight3));
    L->at_columns = L->at_info + BLOCKLIGHT3_ROUND8_(sizeof(Uint16) * cfg->kinds);
    L->at_sections = L->at_columns + BLOCKLIGHT3_ROUND8_(sizeof(BlockLight3Column) * cfg->columns);
    L->at_free = L->at_sections + BLOCKLIGHT3_ROUND8_(sizeof(BlockLight3Section) * (size_t)cfg->columns * cfg->sections);
    L->at_pages = L->at_free + BLOCKLIGHT3_ROUND8_(sizeof(Uint32) * cfg->pages);
    L->at_raise = L->at_pages + (size_t)BLOCKLIGHT3_PAGE_BYTES * cfg->pages;
    L->at_drop = L->at_raise + BLOCKLIGHT3_ROUND8_(sizeof(Uint32) * cfg->queue);
    L->at_drop_value = L->at_drop + BLOCKLIGHT3_ROUND8_(sizeof(Uint32) * cfg->queue);
    for (Uint32 k = 0; k < cfg->kinds; k++) bl3_info(L)[k] = pack_kind(&kinds[k]);
    BlockLight3Column *cols = bl3_columns(L);
    for (Uint32 s = 0; s < cfg->columns; s++) {
        for (int n = 0; n < 9; n++) cols[s].near[n] = -1;
        for (Uint32 sy = 0; sy < cfg->sections; sy++) bl3_section(L, s, sy)->page = BLOCKLIGHT3_UNIFORM;
    }
    L->pages_free = cfg->pages;
    for (Uint32 k = 0; k < cfg->pages; k++) bl3_free(L)[k] = cfg->pages - 1u - k;   /* page 0 on top: handed out first */
    return true;
}

/* ---- Storage ------------------------------------------------------------------------ */

/* Stamps 'near_version' on the sections just across the border of the cell
 * at idx (up to 7: across a face, an edge and a corner). */
static void stamp_border(BlockLight3 *L, Uint32 epoch, const BlockLight3Column *col, Uint32 idx)
{
    const Uint32 x = idx & 15u, z = (idx >> 4) & 15u, ly = (idx >> 8) & 15u, sy = idx >> 12;
    const int ox = x == 0 ? -1 : x == 15 ? 1 : 0, oz = z == 0 ? -1 : z == 15 ? 1 : 0, oy = ly == 0 ? -1 : ly == 15 ? 1 : 0;
    for (int a = 0; a <= (ox != 0); a++) {
        for (int b = 0; b <= (oy != 0); b++) {
            for (int c = 0; c <= (oz != 0); c++) {
                if (a == 0 && b == 0 && c == 0) continue;
                const int dx = a ? ox : 0, dy = b ? oy : 0, dz = c ? oz : 0;
                const Sint32 nslot = col->near[(dz + 1) * 3 + (dx + 1)];
                const Sint64 nsy = (Sint64)sy + dy;
                if (nslot < 0 || nsy < 0 || nsy >= (Sint64)L->cfg.sections) continue;
                bl3_section(L, (Uint32)nslot, (Uint32)nsy)->near_version = epoch;
                bl3_columns(L)[nslot].version = epoch;
            }
        }
    }
}

bool bl3_write(BlockLight3 *L, const Block3Grid *g, Uint32 slot, Uint32 idx, Uint8 b)
{
    const Uint32 sy = idx >> 12, i = idx & 4095u;
    BlockLight3Section *s = bl3_section(L, slot, sy);
    Uint8 old;
    if (s->page == BLOCKLIGHT3_UNIFORM) {
        old = s->uniform;
        if (old == b) return true;
        if (L->pages_free == 0) {   /* the light here stays as it was: the column is lit again (blocklight3d_flow.c) */
            L->starved++;
            L->starving = 1;
            bl3_columns(L)[slot].flags |= BLOCKLIGHT3_STARVED;
            return false;
        }
        const Uint32 n = bl3_free(L)[--L->pages_free];
        SDL_memset(bl3_page(L, n), old, BLOCKLIGHT3_PAGE_BYTES);
        s->page = n;
    } else {
        old = bl3_page(L, s->page)[i];
        if (old == b) return true;
    }
    bl3_page(L, s->page)[i] = b;
    BlockLight3Column *col = &bl3_columns(L)[slot];
    const Uint64 d = (g_byte_value[b] - g_byte_value[old]) * g_cell_weight[i] * bl3_section_weight(col->cx, col->cz, sy);
    s->hash += d;
    L->hash += d;
    s->version = g->epoch;
    col->version = g->epoch;
    const Uint32 x = idx & 15u, z = (idx >> 4) & 15u, ly = (idx >> 8) & 15u;
    if (x == 0 || x == 15 || z == 0 || z == 15 || ly == 0 || ly == 15) stamp_border(L, g->epoch, col, idx);
    return true;
}

void bl3_column_clear(BlockLight3 *L, Uint32 slot)
{
    for (Uint32 sy = 0; sy < L->cfg.sections; sy++) {
        BlockLight3Section *s = bl3_section(L, slot, sy);
        L->hash -= s->hash;
        if (s->page != BLOCKLIGHT3_UNIFORM) bl3_free(L)[L->pages_free++] = s->page;
        s->page = BLOCKLIGHT3_UNIFORM;
        s->uniform = 0;
        s->hash = 0;
    }
}

void bl3_stamp_column(BlockLight3 *L, const Block3Grid *g, Uint32 slot)
{
    BlockLight3Column *cols = bl3_columns(L);
    for (int n = 0; n < 9; n++) {
        const Sint32 other = cols[slot].near[n];
        if (other < 0) continue;
        for (Uint32 sy = 0; sy < L->cfg.sections; sy++) {
            BlockLight3Section *s = bl3_section(L, (Uint32)other, sy);
            if (n == 4) s->version = g->epoch;
            else s->near_version = g->epoch;
        }
        cols[other].version = g->epoch;
    }
}

void bl3_link(BlockLight3 *L, const Block3Grid *g, Uint32 slot, bool unlink)
{
    BlockLight3Column *cols = bl3_columns(L);
    BlockLight3Column *c = &cols[slot];
    for (int dz = -1; dz <= 1; dz++) {
        for (int dx = -1; dx <= 1; dx++) {
            const int n = (dz + 1) * 3 + (dx + 1);
            if (n == 4) continue;
            const Sint32 other = block3_find(g, c->cx + dx, c->cz + dz);
            const bool known = other >= 0 && (Uint32)other != slot && cols[other].state != BLOCKLIGHT3_ABSENT &&
                               cols[other].cx == c->cx + dx && cols[other].cz == c->cz + dz;
            c->near[n] = (known && !unlink) ? other : -1;
            if (known) cols[other].near[8 - n] = unlink ? -1 : (Sint32)slot;   /* 8 - n: the same offset turned round */
        }
    }
    c->near[4] = unlink ? -1 : (Sint32)slot;
}

/* Whether a page's 4096 bytes are all one value. */
static bool page_uniform(const Uint8 *p)
{
    for (Uint32 i = 1; i < BLOCKLIGHT3_PAGE_BYTES; i++) {
        if (p[i] != p[0]) return false;
    }
    return true;
}

Uint32 bl3_collapse_some(BlockLight3 *L, Uint32 count)
{
    const Uint32 total = L->cfg.columns * L->cfg.sections;
    Uint32 steps = 0;
    for (Uint32 k = 0; k < count && L->pages_free < L->cfg.pages; k++) {
        const Uint32 at = L->collapse_at++ % total;
        if (L->collapse_at >= total) L->collapse_at = 0;
        BlockLight3Section *s = &bl3_sections(L)[at];
        steps++;
        if (s->page == BLOCKLIGHT3_UNIFORM) continue;
        steps += 64;   /* a page read through: about as much as 64 cell steps */
        const Uint8 *p = bl3_page(L, s->page);
        if (!page_uniform(p)) continue;
        s->uniform = p[0];
        bl3_free(L)[L->pages_free++] = s->page;
        s->page = BLOCKLIGHT3_UNIFORM;   /* the hash is the same: a sum over the same bytes */
    }
    return steps;
}

/* ---- Reading it ---------------------------------------------------------------------- */

/* The lit column holding cell (x, z), or -1. */
static Sint32 lit_slot(const BlockLight3 *L, const Block3Grid *g, Sint32 cx, Sint32 cz)
{
    const Sint32 slot = block3_find(g, cx, cz);
    if (slot < 0 || (Uint32)slot >= L->cfg.columns) return -1;
    const BlockLight3Column *c = &bl3_ccolumns(L)[slot];
    return (c->state == BLOCKLIGHT3_LIT && c->cx == cx && c->cz == cz) ? slot : -1;
}

/* The byte at (x, y, z), with the world's outside. */
static Uint8 byte_at(const BlockLight3 *L, const Block3Grid *g, Sint32 x, Sint32 y, Sint32 z)
{
    const Sint64 Y = (Sint64)y - L->cfg.y_min;
    if (Y < 0) return 0;
    if (Y >= (Sint64)bl3_height(L)) return BLOCKLIGHT3_BYTE(15, 0);
    const Sint32 slot = lit_slot(L, g, block3_floor16(x), block3_floor16(z));
    if (slot < 0) return 0;
    return bl3_get(L, (Uint32)slot, ((Uint32)Y << 8) | (block3_mod16(z) << 4) | block3_mod16(x));
}

BlockLight3Value blocklight3_get(const BlockLight3 *L, const Block3Grid *g, Sint32 x, Sint32 y, Sint32 z)
{
    const Uint8 b = byte_at(L, g, x, y, z);
    return (BlockLight3Value){ (Uint8)blocklight3_sky_of(b), (Uint8)blocklight3_block_of(b) };
}

BlockLight3Level blocklight3_level(const BlockLight3 *L, const Block3Grid *g, Sint32 x, Sint32 y, Sint32 z)
{
    const Uint8 b = byte_at(L, g, x, y, z);
    return (BlockLight3Level){ (float)blocklight3_sky_of(b) / 15.0f, (float)blocklight3_block_of(b) / 15.0f };
}

BlockLight3Level blocklight3_level_at(const BlockLight3 *L, const Block3Grid *g, Vec3 p)
{
    /* The cell a point is in: floor of each coordinate, kept inside Sint32. */
    const float lo = -2147483520.0f, hi = 2147483520.0f;
    const Sint32 x = (Sint32)SDL_floorf(SDL_clamp(p.x, lo, hi)), y = (Sint32)SDL_floorf(SDL_clamp(p.y, lo, hi));
    const Sint32 z = (Sint32)SDL_floorf(SDL_clamp(p.z, lo, hi));
    return blocklight3_level(L, g, x, y, z);
}

float blocklight3_seen(BlockLight3Level level, float daylight)
{
    return SDL_max(level.block, level.sky * SDL_clamp(daylight, 0.0f, 1.0f));
}

bool blocklight3_ready(const BlockLight3 *L, const Block3Grid *g, Sint32 cx, Sint32 cz)
{
    for (int dz = -1; dz <= 1; dz++) {
        for (int dx = -1; dx <= 1; dx++) {
            const Sint32 slot = lit_slot(L, g, cx + dx, cz + dz);
            if (slot < 0) return false;
            const BlockLight3Column *c = &bl3_ccolumns(L)[slot];
            if (c->join != BLOCKLIGHT3_JOINED || c->pending != 0 || (c->flags & BLOCKLIGHT3_STARVED) != 0) return false;
        }
    }
    return true;
}

void blocklight3_near_padded(const BlockLight3 *L, const Block3Near *near, Uint32 sy, Uint8 out[BLOCK3_PADDED_CELLS])
{
    const Sint64 H = bl3_height(L);
    for (int dz = -1; dz <= 1; dz++) {
        for (int dx = -1; dx <= 1; dx++) {
            const Sint32 gs = near->slot[(dz + 1) * 3 + (dx + 1)];
            const BlockLight3Column *c = gs >= 0 && (Uint32)gs < L->cfg.columns ? &bl3_ccolumns(L)[gs] : NULL;
            const bool lit = c != NULL && c->state == BLOCKLIGHT3_LIT && c->cx == near->cx + dx && c->cz == near->cz + dz;
            /* The cells of this part of the padded block: x and z ranges in it. */
            const int x0 = dx < 0 ? -1 : dx == 0 ? 0 : 16, x1 = dx < 0 ? -1 : dx == 0 ? 15 : 16;
            const int z0 = dz < 0 ? -1 : dz == 0 ? 0 : 16, z1 = dz < 0 ? -1 : dz == 0 ? 15 : 16;
            for (int y = -1; y <= 16; y++) {
                const Sint64 Y = (Sint64)sy * 16 + y;
                for (int z = z0; z <= z1; z++) {
                    for (int x = x0; x <= x1; x++) {
                        Uint8 b = 0;
                        if (Y >= H) b = BLOCKLIGHT3_BYTE(15, 0);
                        else if (Y >= 0 && lit) b = bl3_get(L, (Uint32)gs, ((Uint32)Y << 8) | ((Uint32)(z & 15) << 4) | (Uint32)(x & 15));
                        out[((y + 1) * 18 + (z + 1)) * 18 + (x + 1)] = b;
                    }
                }
            }
        }
    }
}

bool blocklight3_next_change(const BlockLight3 *L, Uint32 since, Uint32 *cursor, Block3Change *out)
{
    const Uint32 per = L->cfg.sections;
    for (Uint32 at = *cursor; at < L->cfg.columns * per;) {
        const Uint32 slot = at / per, sy = at % per;
        const BlockLight3Column *c = &bl3_ccolumns(L)[slot];
        if (c->state == BLOCKLIGHT3_ABSENT || c->version <= since) {
            at = (slot + 1u) * per;
            continue;
        }
        const BlockLight3Section *s = bl3_csection(L, slot, sy);
        at++;
        if (s->version <= since && s->near_version <= since) continue;
        out->slot = slot;
        out->cx = c->cx;
        out->cz = c->cz;
        out->sy = sy;
        out->cells = s->version > since;
        out->near = s->near_version > since;
        *cursor = at;
        return true;
    }
    *cursor = L->cfg.columns * per;
    return false;
}

Uint64 blocklight3_hash(const BlockLight3 *L) { return L->hash; }

BlockLight3Usage blocklight3_usage(const BlockLight3 *L)
{
    BlockLight3Usage u;
    SDL_zero(u);
    for (Uint32 slot = 0; slot < L->cfg.columns; slot++) {
        if (bl3_ccolumns(L)[slot].state != BLOCKLIGHT3_LIT) continue;
        u.columns_lit++;
        for (Uint32 sy = 0; sy < L->cfg.sections; sy++) {
            u.sections++;
            u.uniform += bl3_csection(L, slot, sy)->page == BLOCKLIGHT3_UNIFORM;
        }
    }
    u.pages = L->cfg.pages - L->pages_free;
    u.bytes = L->bytes;
    u.queued = L->raise_count + L->drop_count;
    return u;
}
