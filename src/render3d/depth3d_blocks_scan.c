/* =============================================================================
 * render3d/depth3d_blocks_scan.c: what changed in a block world, which
 *                                 sections may be meshed, and in what order
 *                                 (see depth3d_blocks.h, depth3d_blocks_internal.h)
 *
 * Once a frame, on the main thread, before the meshing:
 *   - COLUMNS: each column slot compared with the position it held (a column
 *     gone, or another in its slot, gives its sections' meshes back; one come
 *     puts all its sections on the list), and each live column's GATE: on a
 *     ring (depth3_blocks_stream_attach) a column is meshed only once its
 *     eight neighbours are loaded and, with a light given, once its light is
 *     READY (blocklight3_ready: its own and its neighbours' light in and their
 *     borders joined), so it is not meshed with borders of nothing or with
 *     light not yet in and meshed again a tick or two later. Off a ring every
 *     live column may be meshed (a fixed patch, its edges included).
 *   - CELLS: the grid's change list from just before the last frame's epoch,
 *     each section it names put on the list only if its NEIGHBOURHOOD HASH
 *     (its own and its 26 neighbours' Block3Section.hash, by place) differs
 *     from the one it was meshed from; skipped while block3_hash stands still.
 *   - LIGHT: the same with the light's change list (blocklight3_next_change,
 *     stamps of the grid's epochs), each section put on the list only if a
 *     hash of its padded light bytes differs; skipped while blocklight3_hash
 *     stands still. So day turning to night re-meshes nothing (the hour is a
 *     uniform: depth3_blocks.h, LIGHT), and an edit's light mending over a
 *     few ticks re-meshes only the sections whose light changed.
 *   - REFUSED: sections whose mesh found no room in the pool are put on the
 *     list again once a mesh has given blocks back.
 * The ORDER: nearest the focus first; at equal distance by column x, then z,
 * then section: positions, not slots, so two runs that load the same columns
 * mesh them in the same order whatever slots they took.
 * ============================================================================= */
#include "render3d/depth3d_blocks.h"
#include "render3d/depth3d_blocks_internal.h"

/* splitmix64's finaliser: a 64-bit number mixed so every bit depends on every other. */
static Uint64 mix64(Uint64 x)
{
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

Uint64 depth3_blocks_neighbourhood(const Block3Grid *g, const Block3Near *near, Uint32 sy)
{
    Uint64 h = 0;
    for (int dy = -1; dy <= 1; dy++) {
        const Sint64 y = (Sint64)sy + dy;
        for (int k = 0; k < 9; k++) {
            const Sint32 slot = near->slot[k];
            Uint64 v = 0xA5A5A5A5DEADBEEFull;   /* not loaded */
            if (y < 0 || y >= (Sint64)g->cfg.sections) v = 0x0123456789ABCDEFull + (Uint64)(y < 0);
            else if (slot >= 0) v = block3_section(g, (Uint32)slot, (Uint32)y)->hash;
            h += mix64(v ^ ((Uint64)(k + 9 * (dy + 1)) << 56));
        }
    }
    return h != 0 ? h : 1u;
}

Uint64 depth3_blocks_light_hash(const Uint8 light[BLOCK3_PADDED_CELLS])
{
    Uint64 h = 1469598103934665603ull;
    for (int i = 0; i + 8 <= BLOCK3_PADDED_CELLS; i += 8) {   /* 5832 bytes: 729 words */
        Uint64 w;
        SDL_memcpy(&w, light + i, sizeof w);
        h = mix64(h ^ w);
    }
    return h != 0 ? h : 1u;
}

/* The gate of a live column (see the file's head). */
static bool gate(const struct Depth3BlockPass *p, const Block3Grid *g, Sint32 cx, Sint32 cz)
{
    if (!p->ring) return true;
    const Block3Near near = block3_near(g, cx, cz);
    for (int k = 0; k < 9; k++) {
        if (near.slot[k] < 0) return false;
    }
    return p->light == NULL || blocklight3_ready(p->light, g, cx, cz);
}

/* Column slots compared with what they held, and each live column's gate. */
static void scan_columns(struct Depth3BlockPass *p, const Block3Grid *g)
{
    const Uint32 per = p->cfg.sections;
    for (Uint32 slot = 0; slot < p->cfg.columns; slot++) {
        const Block3Column *c = block3_column(g, slot);
        const bool live = c != NULL;
        if (live != (p->col_live[slot] != 0) || (live && (c->cx != p->col_cx[slot] || c->cz != p->col_cz[slot]))) {
            for (Uint32 sy = 0; sy < per; sy++) depth3_blocks_forget(p, slot * per + sy);
            p->col_live[slot] = live;
            if (live) {
                p->col_cx[slot] = c->cx;
                p->col_cz[slot] = c->cz;
                for (Uint32 sy = 0; sy < per; sy++) depth3_blocks_pend(p, slot * per + sy);
            }
        }
        p->col_gate[slot] = live && gate(p, g, c->cx, c->cz);
    }
}

/* The grid's changes (see the file's head). */
static void scan_cells(struct Depth3BlockPass *p, const Block3Grid *g)
{
    if (p->epoch_seen > 0 && block3_hash(g) == p->world_hash) return;
    p->world_hash = block3_hash(g);
    const Uint32 since = p->epoch_seen > 0 ? p->epoch_seen - 1u : 0u;
    Uint32 cursor = 0;
    Block3Change c;
    while (block3_next_change(g, since, &cursor, &c)) {
        const Uint32 gsec = c.slot * p->cfg.sections + c.sy;
        if (p->sections[gsec].pending || !p->col_live[c.slot]) continue;
        const Block3Near near = block3_near(g, c.cx, c.cz);
        if (depth3_blocks_neighbourhood(g, &near, c.sy) != p->sections[gsec].hash) depth3_blocks_pend(p, gsec);
    }
}

/* The light's changes (see the file's head). */
static void scan_light(struct Depth3BlockPass *p, const Block3Grid *g)
{
    if (p->light == NULL || (p->epoch_seen > 0 && blocklight3_hash(p->light) == p->light_world)) return;
    p->light_world = blocklight3_hash(p->light);
    const Uint32 since = p->epoch_seen > 0 ? p->epoch_seen - 1u : 0u;
    static Uint8 bytes[BLOCK3_PADDED_CELLS];   /* main thread only */
    Uint32 cursor = 0;
    Block3Change c;
    while (blocklight3_next_change(p->light, since, &cursor, &c)) {
        if (c.slot >= p->cfg.columns || c.sy >= p->cfg.sections) continue;
        const Uint32 gsec = c.slot * p->cfg.sections + c.sy;
        if (p->sections[gsec].pending || !p->col_live[c.slot]) continue;
        const Block3Near near = block3_near(g, c.cx, c.cz);
        blocklight3_near_padded(p->light, &near, c.sy, bytes);
        if (depth3_blocks_light_hash(bytes) != p->sections[gsec].light_hash) depth3_blocks_pend(p, gsec);
    }
}

void depth3_blocks_scan(struct Depth3BlockPass *p, const Block3Grid *g)
{
    scan_columns(p, g);
    scan_cells(p, g);
    scan_light(p, g);
    p->epoch_seen = g->epoch;
    if (p->room_freed) {   /* blocks were given back: the refused try again */
        const Uint32 total = p->cfg.columns * p->cfg.sections;
        for (Uint32 i = 0; i < total; i++) {
            if (p->sections[i].refused) depth3_blocks_pend(p, i);
        }
        p->room_freed = false;
    }
}

/* ---- Faceless sections, and the order -------------------------------------------------------------- */

/* Whether every cell of a section is opaque, as far as its header tells (every palette entry in use an opaque
 * kind, no air); a section at 8 or 16 bits: not known (false). */
static bool section_solid(const struct Depth3BlockPass *p, const Block3Section *s)
{
    if (s->filled != BLOCK3_SECTION_CELLS || s->bits > 4) return false;
    const Uint32 n = s->bits == 0 ? 1u : s->used;
    for (Uint32 i = 0; i < n && i < 16u; i++) {
        if (s->bits != 0 && s->count[i] == 0) continue;
        if (block3_sight(p->kinds, p->kind_count, s->palette[i]) != BLOCK3_SIGHT_OPAQUE) return false;
    }
    return true;
}

/* Whether the cells just past one side of a section are opaque: the neighbouring section (slot 'slot', 'y'),
 * or past the world's top or bottom the grid's 'above' or 'below', or in a column not loaded its 'unloaded'. */
static bool side_solid(const struct Depth3BlockPass *p, const Block3Grid *g, Sint32 slot, Sint64 y)
{
    const Block3Kind *k = p->kinds;
    if (y < 0) return block3_sight(k, p->kind_count, g->cfg.below) == BLOCK3_SIGHT_OPAQUE;
    if (y >= (Sint64)g->cfg.sections) return block3_sight(k, p->kind_count, g->cfg.above) == BLOCK3_SIGHT_OPAQUE;
    if (slot < 0) return block3_sight(k, p->kind_count, g->cfg.unloaded) == BLOCK3_SIGHT_OPAQUE;
    return section_solid(p, block3_section(g, (Uint32)slot, (Uint32)y));
}

/* True when section 'gsec' can have no face, told from the grid's headers alone: all air, or all opaque with
 * all opaque round its six sides (deep rock). Such a section is settled here, with no job: no mesh, its
 * neighbourhood noted (so a change near it puts it on the list again). Its light does not matter: no face. */
static bool settle_faceless(struct Depth3BlockPass *p, const Block3Grid *g, Uint32 gsec)
{
    const Uint32 slot = gsec / p->cfg.sections, sy = gsec % p->cfg.sections;
    const Block3Section *s = block3_section(g, slot, sy);
    if (s == NULL) return false;
    bool none = s->filled == 0;
    const Block3Near near = block3_near(g, p->col_cx[slot], p->col_cz[slot]);
    if (!none && section_solid(p, s)) {
        none = side_solid(p, g, near.slot[4], (Sint64)sy - 1) && side_solid(p, g, near.slot[4], (Sint64)sy + 1) &&
               side_solid(p, g, near.slot[3], sy) && side_solid(p, g, near.slot[5], sy) &&
               side_solid(p, g, near.slot[1], sy) && side_solid(p, g, near.slot[7], sy);
    }
    if (!none) return false;
    depth3_blocks_drop_mesh(p, gsec);
    p->sections[gsec].hash = depth3_blocks_neighbourhood(g, &near, sy);
    p->sections[gsec].light_hash = 0;
    p->sections[gsec].pending = false;
    p->sections[gsec].refused = false;
    return true;
}

/* Nearest first; at equal distance by x, then z, then the section (positions, never slots). */
static int compare_order(const void *pa, const void *pb)
{
    const Depth3BlockOrder *a = pa, *b = pb;
    if (a->d2 != b->d2) return a->d2 < b->d2 ? -1 : 1;
    if (a->cx != b->cx) return a->cx < b->cx ? -1 : 1;
    if (a->cz != b->cz) return a->cz < b->cz ? -1 : 1;
    return a->sy < b->sy ? -1 : a->sy > b->sy ? 1 : 0;
}

void depth3_blocks_sort(struct Depth3BlockPass *p, const Block3Grid *g, Vec3 focus)
{
    Uint32 n = 0, held = 0;
    Uint32 *later = p->pending;   /* sections whose column waits are packed at the end of 'pending', after the sorted */
    const Uint32 count = p->pending_count;
    for (Uint32 i = 0; i < count; i++) {
        const Uint32 gsec = p->pending[i], slot = gsec / p->cfg.sections, sy = gsec % p->cfg.sections;
        if (!p->sections[gsec].pending || !p->col_live[slot]) {
            p->sections[gsec].pending = false;
            continue;
        }
        if (!p->col_gate[slot]) {   /* kept, in the order it came, written back below */
            later[held++] = gsec;
            continue;
        }
        if (settle_faceless(p, g, gsec)) continue;
        const Depth3BlockMesh at = { .cx = p->col_cx[slot], .cz = p->col_cz[slot], .sy = (Sint32)sy };
        const Vec3 d = vec3_sub(vec3_add(depth3_blocks_place(p, &at), vec3(8.0f, 8.0f, 8.0f)), focus);
        p->order[n++] = (Depth3BlockOrder){ .d2 = vec3_dot(d, d), .cx = at.cx, .cz = at.cz, .sy = at.sy, .gsec = gsec };
    }
    SDL_qsort(p->order, n, sizeof *p->order, compare_order);
    SDL_memmove(p->pending + n, later, held * sizeof *p->pending);   /* 'later' is the front of the same array */
    for (Uint32 i = 0; i < n; i++) p->pending[i] = p->order[i].gsec;
    p->pending_count = n + held;
    p->pending_ready = n;
}
