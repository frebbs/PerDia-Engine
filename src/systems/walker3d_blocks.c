/* =============================================================================
 * systems/walker3d_blocks.c: a walker's way through a block grid
 *                            (systems/blockpath3d.h; see systems/walker3d.h)
 *
 * With Walker3World.paths and .blocks set, a CHASE and a WANDER walk by the
 * block paths instead of a walking map. Walker i owns path slot i
 * (BLOCKPATH3_SLOTS == WALKERS3_MAX). Each tick, for the walker that wants
 * to go somewhere:
 *   1. the cell it stands in and the goal's (blockpath3_find_stand: the
 *      floor under the target's feet; a goal in the air is the cell itself,
 *      and the search then gives a PARTIAL path to as near as it can);
 *   2. where it is on its path: the furthest of the next few cells it is in
 *      (or beside: pushed off by another body, it walks back onto it);
 *   3. it walks to the next cell's floor, or further along a straight level
 *      run of the path (up to RUN_MOST cells), so it does not slow at each
 *      cell's middle; at the end of a FOUND path it walks to the goal itself;
 *   4. it ASKS for a path again (the search runs in blockpath3_step, at the
 *      start of the next walkers3_tick) at once when it has none, when an
 *      edit cut it, when it is off it, or when it stands at the end of a way
 *      to where the goal no longer is; and every cfg.repath seconds at most
 *      when the goal moved to another cell, when a "no way" answer's box
 *      changed, or at the end of a PARTIAL one (from there the box reaches
 *      further; after a "no way" only every SHUT_WAIT repaths). While the
 *      answer is searched it walks the path it has; a new answer is looked
 *      along whole once, as the walker may have gone on while it waited.
 * A walker that stands nowhere a body can stand (in shallow water, on an
 * avoided floor) cannot be searched from: it walks straight at the goal
 * until it stands again. A wander to a spot with no floor near is not
 * searched at all: the walker stands, and its wander ends.
 * Its body by the rules: as tall as its kind's body (whole cells, rounded
 * up), climbing the whole cells its tuning's step_height walks up (0 with
 * the engine's 0.55 m: a game lets walkers climb blocks by raising
 * step_height past 1 m, as it does for its player) and no more than the
 * pool's rules allow; drops and avoided kinds as the pool's rules say.
 * A body wider than one cell is not planned for: its paths go through gaps
 * one cell wide, where it stops at the wall (the limit is written in
 * systems/walker3d.h).
 * ============================================================================= */
#include "systems/walker3d_internal.h"

#include <SDL3/SDL.h>

_Static_assert((int)BLOCKPATH3_SLOTS == (int)WALKERS3_MAX, "walker i owns block path slot i");

enum {
    WINDOW = 8,       /* cells ahead of its last place on the path it looks for itself in */
    RUN_MOST = 4,     /* cells of a straight level run it aims along at once */
    SHUT_WAIT = 4,    /* repaths between asks after a "no way" answer */
    STAND_BELOW = 2,  /* its own floor at most this many cells under its feet (falling off a ledge: the landing) */
};

bool walker3_blocks_on(const Walker3World *w)
{
    return w != NULL && w->paths != NULL && w->blocks != NULL && w->blocks->grid != NULL;
}

/* The rules a walker of its kind walks by (see the file's comment). */
static BlockPath3Rules walker_rules(const Walkers3 *ws, const Walker3 *m, const Walker3World *w, float *half_width)
{
    PmoveTuning fallback;
    const PmoveTuning body = walker3_body_tuning(walker3_kind_config(ws, m), walker3_world_tuning(w, &fallback));
    BlockPath3Rules r = w->paths->cfg.rules;
    r.height = (Uint8)SDL_clamp((int)SDL_ceilf(body.height - 0.01f), 1, BLOCKPATH3_MAX_CLIMB);
    r.climb = (Uint8)SDL_clamp((int)SDL_floorf(body.step_height + 0.01f), 0, (int)r.climb);
    *half_width = body.half_width;
    return r;
}

static bool same_cell(Block3Pos a, Block3Pos b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

/* The cell the goal's feet are over: its floor, looked for from 'up' cells
 * above them down to 3 below (true); else the cell the point is in (false). */
static bool goal_cell(const Block3Frame *f, const BlockPath3Rules *r, Vec3 goal, int up, Block3Pos *out)
{
    if (blockpath3_find_stand(f, r, vec3(goal.x, goal.y + (float)up, goal.z), 0.0f, 3 + up, out)) return true;
    *out = blockpath3_cell_at(f, goal);
    return false;
}

/* Where 'here' is on the path, looking at cells[0 .. n - 1] (cells first ..
 * of it): the last one it stands in, else the last one beside it on the
 * same floor or a step off ('*beside' set). A walker in the AIR (off a
 * ledge) matches the column alone, within 'most_dy' cells up or down: the
 * landing is below it. Standing, it matches only its own cell, so a path
 * that passes under itself is not taken for the walker's place. -1: off it. */
static int locate(const Block3Pos *cells, int n, Block3Pos here, bool airborne, int most_dy, bool *beside)
{
    int in = -1, near = -1;
    for (int i = 0; i < n; i++) {
        const Sint32 dx = SDL_abs(cells[i].x - here.x), dz = SDL_abs(cells[i].z - here.z), dy = SDL_abs(cells[i].y - here.y);
        if (dx == 0 && dz == 0 && dy <= (airborne ? most_dy : 0)) in = i;
        else if (dx <= 1 && dz <= 1 && dy <= 1) near = i;
    }
    *beside = in < 0 && near >= 0;
    return in >= 0 ? in : near;
}

/* Whether to ask for a new path now (see the file's comment, step 4). */
static bool should_ask(const Walker3 *m, const BlockPath3 *p, Block3Pos there, int at)
{
    const bool changed = p->state == BLOCKPATH3_STALE && p->why == BLOCKPATH3_WHY_CHANGED;   /* a "no way" whose box changed */
    if (p->state == BLOCKPATH3_NONE || (p->state == BLOCKPATH3_STALE && !changed) || at < 0) return true;
    if (at >= p->count - 1 && !same_cell(p->to, there)) return true;   /* at the end of a way to where the goal was */
    if (m->path_clock > 0.0f) return false;
    if (!same_cell(p->to, there) || changed) return true;
    return p->state != BLOCKPATH3_FOUND && at >= p->count - 1;
}

/* Where to walk on path 'p' from cell 'found' of cells[] (cell first + found
 * of the path; n cells decoded): the next cell, or the end of the straight
 * level run it begins; at the path's end the goal itself (a FOUND path to
 * where the goal is) or its own place. */
static Vec3 follow(const Block3Frame *f, const BlockPath3 *p, const Block3Pos *cells, int n, int first, int found, Block3Pos there,
                   Vec3 goal, Vec3 pos)
{
    if (first + found >= p->count - 1) return p->state == BLOCKPATH3_FOUND && same_cell(p->to, there) ? goal : pos;
    int j = found + 1;
    const Sint32 sx = cells[j].x - cells[found].x, sy = cells[j].y - cells[found].y, sz = cells[j].z - cells[found].z;
    while (sy == 0 && j + 1 < n && j - found < RUN_MOST && cells[j + 1].x - cells[j].x == sx && cells[j + 1].y == cells[j].y &&
           cells[j + 1].z - cells[j].z == sz)
        j++;
    return blockpath3_feet(f, cells[j]);
}

Vec3 walker3_block_way(Walkers3 *ws, Walker3 *m, const Walker3World *w, Vec3 goal, int goal_up, float dt, bool *unfinished)
{
    *unfinished = false;
    BlockPaths3 *paths = w->paths;
    const Block3Frame *f = w->blocks;
    const int slot = (int)(m - ws->items);   /* a difference of two pointers counts walkers, not bytes */
    float half = 0.0f;
    const BlockPath3Rules r = walker_rules(ws, m, w, &half);
    const Vec3 pos = m->body.pos;
    Block3Pos here, there;
    const bool stands = blockpath3_find_stand(f, &r, pos, half, STAND_BELOW, &here);
    if (!stands) here = blockpath3_cell_at(f, vec3(pos.x, pos.y + 0.1f, pos.z));
    const bool floored = goal_cell(f, &r, goal, goal_up, &there);
    if (!floored && goal_up > 0) return pos;   /* a wander's spot with no floor near: not searched (it idles again) */
    if (!m->path_owned) {   /* a new walker in this slot: the path a walker before it left is not its own */
        blockpath3_forget(paths, slot);
        m->path_owned = true;
        m->path_clock = 0.0f;
    }
    const BlockPath3 *p = blockpath3_get(paths, slot);
    const bool fresh = p->serial != m->path_serial;   /* a new answer: looked for along all of it once */
    if (fresh) {
        m->path_serial = p->serial;
        m->path_at = 0;
    }
    m->path_clock -= dt;
    if (stands && same_cell(here, there)) return goal;
    Block3Pos cells[BLOCKPATH3_CELLS];   /* 1.5 KB: the path from its last place on, decoded once */
    const int first = SDL_clamp(m->path_at, 0, SDL_max(0, p->count - 1));
    const int n = blockpath3_cells(p, first, cells, BLOCKPATH3_CELLS);
    bool beside = false;
    const int found = locate(cells, fresh ? n : SDL_min(n, WINDOW + 1), here, !stands, (int)SDL_max(r.climb, r.drop) + 1, &beside);
    const int at = found < 0 ? -1 : first + found;
    if (stands && !blockpath3_waiting(paths, slot) && should_ask(m, p, there, at)) {
        blockpath3_request(paths, slot, here, there, &r);
        const bool shut = p->state == BLOCKPATH3_PARTIAL && p->why == BLOCKPATH3_WHY_SHUT && same_cell(p->to, there);
        m->path_clock = walker3_kind_config(ws, m)->repath * (shut ? (float)SHUT_WAIT : 1.0f);
    }
    if (at < 0) {
        /* Off its path, or none. Standing: it waits for the one asked for.
         * Not standing anywhere (in shallow water, on an avoided floor): no
         * search can start there, so it walks straight at the goal, as a
         * walker with no map does, until it stands somewhere. */
        if (!stands) return goal;
        *unfinished = blockpath3_waiting(paths, slot);
        return pos;
    }
    m->path_at = at;
    if (beside) return blockpath3_feet(f, cells[found]);   /* back onto the path first */
    const Vec3 aim = follow(f, p, cells, n, first, found, there, goal, pos);
    if (aim.x == pos.x && aim.z == pos.z) *unfinished = blockpath3_waiting(paths, slot);
    return aim;
}
