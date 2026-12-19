/* =============================================================================
 * systems/blockpath3d.c: paths through a block grid: the rules, the pool,
 *                        the mending (see systems/blockpath3d.h)
 *
 * The A* search is in blockpath3d_search.c; what both files share is in
 * blockpath3d_internal.h. Here:
 *   - THE RULES: which cells a body can be in and stand in, and the one move
 *     a body walking each of the 8 ways would make. The search and the
 *     mending both ask these, so a path that was searched and a path that is
 *     checked again agree move for move;
 *   - THE POOL: requests, served round-robin from the slot after the one
 *     served last, under the budget of cells a step;
 *   - THE MENDING: each step compares each kept path's watch hash (its
 *     columns' Block3Column.hash, combined) with the grid's now. The column
 *     hashes are the grid's own, kept up to date by every edit at no cost to
 *     us, and an edit undone gives the hash back, so only a real change
 *     costs a check of the path's moves. (The dirty record's epochs were the
 *     other way: they need a reader to move the grid's clock, and every edit
 *     stamped in the current epoch would look "new" again each step.)
 * ============================================================================= */
#include "systems/blockpath3d_internal.h"

#include <SDL3/SDL.h>
#include "physics/block3d_kinds.h"

static const int DIR_X[BLOCKPATH3_DIRS] = { 1, 1, 0, -1, -1, -1, 0, 1 };
static const int DIR_Z[BLOCKPATH3_DIRS] = { 0, 1, 1, 1, 0, -1, -1, -1 };

enum { STEP_COST = 10, DIAGONAL_COST = 14 };   /* a level step, and a diagonal one (10 times the square root of 2) */

int blockpath3_dir_x(int dir) { return DIR_X[dir & 7]; }
int blockpath3_dir_z(int dir) { return DIR_Z[dir & 7]; }

BlockPaths3Config blockpath3_config_default(void)
{
    return (BlockPaths3Config){
        .rules = { .height = 2, .climb = 1, .drop = 3, .climb_cost = 10, .drop_cost = 2, .avoid_flags = BLOCK3_LIQUID },
        .reach = 32,
        .nodes = BLOCKPATH3_NODES,
        .budget = 2048,
    };
}

/* Rules with every number in its range (a height of 0 would let a body stand in a wall). */
static BlockPath3Rules clamp_rules(BlockPath3Rules r)
{
    r.height = (Uint8)SDL_clamp(r.height, 1, BLOCKPATH3_MAX_CLIMB);
    r.climb = (Uint8)SDL_min(r.climb, BLOCKPATH3_MAX_CLIMB);
    r.drop = (Uint8)SDL_min(r.drop, BLOCKPATH3_MAX_CLIMB);
    return r;
}

/* ---- The rules ------------------------------------------------------------------------ */

/* Whether kind 'k' is one the rules keep out of. */
static bool avoided(const Block3Kind *k, const BlockPath3Rules *r)
{
    return (k->flags & r->avoid_flags) != 0 || (k->tags & r->avoid_tags) != 0;
}

/* A cell a body may be in: loaded and inside the height, not solid, not avoided. */
static bool clear(const Block3Frame *f, const BlockPath3Rules *r, Sint32 x, Sint32 y, Sint32 z)
{
    if (!block3_has(f->grid, x, y, z)) return false;
    const Block3Cell c = block3_get(f->grid, x, y, z);
    if (c == 0) return true;   /* air: the common case, no table read */
    const Block3Kind *k = block3_kind(f->kinds, f->kind_count, c);
    return (k->flags & BLOCK3_SOLID) == 0 && !avoided(k, r);
}

/* A cell a body may stand ON: loaded, solid, not avoided. */
static bool floor_at(const Block3Frame *f, const BlockPath3Rules *r, Sint32 x, Sint32 y, Sint32 z)
{
    if (!block3_has(f->grid, x, y, z)) return false;
    const Block3Kind *k = block3_kind(f->kinds, f->kind_count, block3_get(f->grid, x, y, z));
    return (k->flags & BLOCK3_SOLID) != 0 && !avoided(k, r);
}

/* 'n' cells from (x, y, z) upwards, all clear. */
static bool room(const Block3Frame *f, const BlockPath3Rules *r, Sint32 x, Sint32 y, Sint32 z, int n)
{
    for (int i = 0; i < n; i++)
        if (!clear(f, r, x, y + i, z)) return false;
    return true;
}

bool blockpath3_standable(const Block3Frame *f, const BlockPath3Rules *r, Block3Pos c)
{
    return room(f, r, c.x, c.y, c.z, r->height) && floor_at(f, r, c.x, c.y - 1, c.z);
}

/* Off a ledge: the body walks into the clear cells over (x, z) at y and
 * falls to the first floor, at most r->drop cells down. */
static bool fall(const Block3Frame *f, const BlockPath3Rules *r, Sint32 x, Sint32 y, Sint32 z, Block3Pos *to, int *cost)
{
    for (int k = 1; k <= r->drop; k++) {
        if (!clear(f, r, x, y - k, z)) return false;   /* water, lava, the world's floor: no landing */
        if (floor_at(f, r, x, y - k - 1, z)) {
            *to = (Block3Pos){ x, y - k, z };
            *cost = STEP_COST + r->drop_cost * k;
            return true;
        }
    }
    return false;
}

/* Up a step: the body rises over its start (the head needs the cells above
 * it) and walks onto the block, 1 .. r->climb cells higher. */
static bool climb(const Block3Frame *f, const BlockPath3Rules *r, Block3Pos from, Sint32 x, Sint32 z, Block3Pos *to, int *cost)
{
    for (int k = 1; k <= r->climb; k++) {
        if (!clear(f, r, from.x, from.y + r->height - 1 + k, from.z)) return false;   /* a roof over the start */
        const Block3Pos up = { x, from.y + k, z };
        if (blockpath3_standable(f, r, up)) {
            *to = up;
            *cost = STEP_COST + r->climb_cost * k;
            return true;
        }
    }
    return false;
}

bool blockpath3_move(const Block3Frame *f, const BlockPath3Rules *r, Block3Pos from, int dir, Block3Pos *to, int *cost)
{
    int spare = 0;
    if (cost == NULL) cost = &spare;
    if (dir < 0 || dir >= BLOCKPATH3_DIRS) return false;
    const Sint32 x = from.x + DIR_X[dir], z = from.z + DIR_Z[dir];
    const Block3Pos level = { x, from.y, z };
    if (dir & 1) {   /* a diagonal: level only, and never past a corner (both cells beside it clear) */
        if (!room(f, r, x, from.y, from.z, r->height) || !room(f, r, from.x, from.y, z, r->height)) return false;
        if (!blockpath3_standable(f, r, level)) return false;
        *to = level;
        *cost = DIAGONAL_COST;
        return true;
    }
    if (blockpath3_standable(f, r, level)) {
        *to = level;
        *cost = STEP_COST;
        return true;
    }
    /* Room at the start's height but no floor: a ledge, off which it drops.
     * No room: a wall, up which it may climb. */
    if (room(f, r, x, from.y, z, r->height)) return fall(f, r, x, from.y, z, to, cost);
    return climb(f, r, from, x, z, to, cost);
}

/* ---- Cells and floats ------------------------------------------------------------------ */

Block3Pos blockpath3_cell_at(const Block3Frame *f, Vec3 at)
{
    return (Block3Pos){ f->origin.x + (Sint32)SDL_floorf(at.x), f->origin.y + (Sint32)SDL_floorf(at.y), f->origin.z + (Sint32)SDL_floorf(at.z) };
}

Vec3 blockpath3_feet(const Block3Frame *f, Block3Pos c)
{
    /* The difference in 64 bits: two cells far apart in Sint32 may overflow it. */
    return vec3((float)((Sint64)c.x - f->origin.x) + 0.5f, (float)((Sint64)c.y - f->origin.y), (float)((Sint64)c.z - f->origin.z) + 0.5f);
}

/* A standable cell in column (x, z), from y down to y - below, then y + 1. */
static bool stand_in_column(const Block3Frame *f, const BlockPath3Rules *r, Sint32 x, Sint32 y, Sint32 z, int below, Block3Pos *out)
{
    for (int k = 0; k <= below + 1; k++) {
        const Block3Pos c = { x, k <= below ? y - k : y + 1, z };
        if (blockpath3_standable(f, r, c)) {
            *out = c;
            return true;
        }
    }
    return false;
}

bool blockpath3_find_stand(const Block3Frame *f, const BlockPath3Rules *r, Vec3 feet, float half_width, int below, Block3Pos *out)
{
    /* A little above the soles: a body rests a hair over its floor, or a hair in it. */
    const Block3Pos own = blockpath3_cell_at(f, vec3(feet.x, feet.y + 0.1f, feet.z));
    if (stand_in_column(f, r, own.x, own.y, own.z, below, out)) return true;
    static const float CORNER[4][2] = { { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 } };
    for (int i = 0; i < 4; i++) {   /* the columns its box reaches over, in a fixed order */
        const Block3Pos c = blockpath3_cell_at(f, vec3(feet.x + CORNER[i][0] * half_width, feet.y + 0.1f, feet.z + CORNER[i][1] * half_width));
        if ((c.x != own.x || c.z != own.z) && stand_in_column(f, r, c.x, c.y, c.z, below, out)) return true;
    }
    return false;
}

/* ---- Watch boxes ---------------------------------------------------------------------------- */

Uint64 blockpath3_box_hash(const Block3Grid *g, Sint32 cx0, Sint32 cz0, int w, int d)
{
    Uint64 h = 0xCBF29CE484222325ull;   /* FNV's start; each column's word is mixed in by a multiply */
    for (int j = 0; j < d; j++) {
        for (int i = 0; i < w; i++) {
            const Sint32 slot = block3_find(g, cx0 + i, cz0 + j);
            const Block3Column *c = slot >= 0 ? block3_column(g, (Uint32)slot) : NULL;
            const Uint64 word = c != NULL ? c->hash + 1u : 0x9E3779B97F4A7C15ull;   /* +1: an all-air column is not "missing" */
            h = (h ^ word) * 0x100000001B3ull;
            h ^= h >> 29;
        }
    }
    return h;
}

void blockpath3_box_of(Block3Pos lo, Block3Pos hi, Sint32 *cx0, Sint32 *cz0, Uint8 *w, Uint8 *d)
{
    *cx0 = block3_floor16(lo.x - 1);
    *cz0 = block3_floor16(lo.z - 1);
    *w = (Uint8)SDL_clamp(block3_floor16(hi.x + 1) - *cx0 + 1, 1, 8);
    *d = (Uint8)SDL_clamp(block3_floor16(hi.z + 1) - *cz0 + 1, 1, 8);
}

int blockpath3_check_moves(const Block3Frame *f, const BlockPath3 *path)
{
    if (path->count == 0) return 0;
    Block3Pos c = path->start;
    if (!blockpath3_standable(f, &path->rules, c)) return 0;
    for (int i = 0; i + 1 < path->count; i++) {
        const Block3Pos next = blockpath3_step_apply(c, path->step[i]);
        Block3Pos to;
        if (!blockpath3_move(f, &path->rules, c, path->step[i] & 7, &to, NULL) || to.x != next.x || to.y != next.y || to.z != next.z)
            return i + 1;
        c = next;
    }
    return path->count;
}

/* ---- The pool --------------------------------------------------------------------------------- */

void blockpath3_init(BlockPaths3 *p, const BlockPaths3Config *cfg)
{
    SDL_memset(p, 0, sizeof *p);
    p->cfg = cfg != NULL ? *cfg : blockpath3_config_default();
    p->cfg.rules = clamp_rules(p->cfg.rules);
    p->cfg.reach = SDL_clamp(p->cfg.reach, 1, BLOCKPATH3_MAX_REACH);
    p->cfg.nodes = SDL_clamp(p->cfg.nodes, 16, BLOCKPATH3_NODES);
    p->cursor = BLOCKPATH3_SLOTS - 1;   /* so slot 0 is served first */
    p->search.slot = -1;
}

bool blockpath3_request(BlockPaths3 *p, int slot, Block3Pos from, Block3Pos to, const BlockPath3Rules *rules)
{
    if (slot < 0 || slot >= BLOCKPATH3_SLOTS) {
        p->refused++;
        return false;
    }
    BlockPath3 *path = &p->path[slot];
    path->ask_from = from;
    path->ask_to = to;
    path->ask_rules = clamp_rules(rules != NULL ? *rules : p->cfg.rules);
    path->wanted = 1;
    return true;
}

void blockpath3_forget(BlockPaths3 *p, int slot)
{
    if (slot < 0 || slot >= BLOCKPATH3_SLOTS) return;
    if (p->search.slot == slot) p->search.slot = -1;
    const Uint32 serial = p->path[slot].serial;
    SDL_memset(&p->path[slot], 0, sizeof p->path[slot]);
    p->path[slot].serial = serial + 1u;   /* its owner sees the path it held is gone */
}

const BlockPath3 *blockpath3_get(const BlockPaths3 *p, int slot)
{
    return slot >= 0 && slot < BLOCKPATH3_SLOTS ? &p->path[slot] : NULL;
}

bool blockpath3_waiting(const BlockPaths3 *p, int slot)
{
    return slot >= 0 && slot < BLOCKPATH3_SLOTS && (p->path[slot].wanted || p->search.slot == slot);
}

Block3Pos blockpath3_cell(const BlockPath3 *path, int i)
{
    Block3Pos c = path->start;
    const int last = path->count > 0 ? path->count - 1 : 0;
    i = SDL_clamp(i, 0, last);
    for (int k = 0; k < i; k++) c = blockpath3_step_apply(c, path->step[k]);
    return c;
}

int blockpath3_cells(const BlockPath3 *path, int first, Block3Pos *out, int cap)
{
    if (first < 0 || first >= path->count || cap <= 0) return 0;
    Block3Pos c = blockpath3_cell(path, first);
    int n = 0;
    for (int i = first; i < path->count && n < cap; i++) {
        out[n++] = c;
        if (i + 1 < path->count) c = blockpath3_step_apply(c, path->step[i]);
    }
    return n;
}

/* ---- The step ------------------------------------------------------------------------------------ */

/* The mending of one kept path: nothing when its watch box is as it was;
 * else its moves are checked again and it is cut short where one broke, and
 * a PARTIAL or NO_START answer is asked again by its owner (STALE). */
static void mend(BlockPaths3 *p, const Block3Frame *f, BlockPath3 *path)
{
    if (path->state != BLOCKPATH3_FOUND && path->state != BLOCKPATH3_PARTIAL && path->state != BLOCKPATH3_NO_START) return;
    const Uint64 now = blockpath3_box_hash(f->grid, path->box_cx, path->box_cz, path->box_w, path->box_d);
    if (now == path->watch) return;
    path->watch = now;
    const int good = blockpath3_check_moves(f, path);
    if (good < path->count) {
        path->count = (Uint16)good;
        path->end = blockpath3_cell(path, good - 1);
        path->state = BLOCKPATH3_STALE;
        path->why = BLOCKPATH3_WHY_CUT;
        p->cut++;
    } else if (path->state != BLOCKPATH3_FOUND) {
        path->state = BLOCKPATH3_STALE;
        path->why = BLOCKPATH3_WHY_CHANGED;
        p->cut++;
    }
}

/* Takes the next waiting request after the cursor (round-robin) and begins
 * it; a start no body can stand in is answered at once. False: none waits. */
static bool begin_next(BlockPaths3 *p, const Block3Frame *f)
{
    for (int k = 1; k <= BLOCKPATH3_SLOTS; k++) {
        const int slot = (p->cursor + k) % BLOCKPATH3_SLOTS;
        BlockPath3 *path = &p->path[slot];
        if (!path->wanted) continue;
        p->cursor = slot;
        path->wanted = 0;
        if (blockpath3_standable(f, &path->ask_rules, path->ask_from)) {
            blockpath3_search_begin(p, f, slot);
            return true;
        }
        path->from = path->ask_from;
        path->to = path->ask_to;
        path->rules = path->ask_rules;
        path->count = 0;
        path->start = path->end = path->from;
        path->state = BLOCKPATH3_NO_START;
        path->why = BLOCKPATH3_WHY_NONE;
        path->serial++;
        blockpath3_box_of(path->from, path->from, &path->box_cx, &path->box_cz, &path->box_w, &path->box_d);
        path->watch = blockpath3_box_hash(f->grid, path->box_cx, path->box_cz, path->box_w, path->box_d);
    }
    return false;
}

void blockpath3_step(BlockPaths3 *p, const Block3Frame *f)
{
    p->spent = 0;
    if (f == NULL || f->grid == NULL || f->grid->magic != BLOCK3_MAGIC) return;
    for (int i = 0; i < BLOCKPATH3_SLOTS; i++) mend(p, f, &p->path[i]);
    const int budget = p->cfg.budget < 0 ? SDL_MAX_SINT32 : p->cfg.budget;
    while (p->spent < budget) {
        if (p->search.slot < 0 && !begin_next(p, f)) break;
        p->spent += blockpath3_search_run(p, f, budget - p->spent);
    }
}
