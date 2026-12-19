/* =============================================================================
 * game/lab_block_paths.c: the BLOCK PATHS lab: walkers that find their way
 *                         through a block grid as it is dug and built
 *                         (systems/blockpath3d.h, systems/walker3d.h)
 *
 * What it shows: a patch of block world, 3 x 3 columns (48 x 48 m), with a
 * levelled yard on it, cut in two by a wall three blocks high. The wall has
 * a GATE two blocks wide that shuts and opens by itself every few seconds,
 * and a STILE far to the east: stairs of single blocks up and over it. North
 * of the wall a trench two deep runs out from the west (a walker drops in
 * but cannot climb out: it goes round), and a platform three high stands in
 * the north-east with stairs up its west side.
 *
 * A BEACON (a glowing post) moves between four spots in turn, and six
 * walkers (systems/walker3d.h, the engine's walking bodies) chase it, each by
 * its own path searched through the grid (systems/blockpath3d.h): through the
 * gate while it is open; when it shuts on their paths the paths are cut
 * (MENDING) and searched again, over the stile; up the stairs onto the
 * platform; round the trench. Each walker's path is drawn as a trail of small
 * tiles on the floor, in its colour, from where it is to where it ends.
 *
 * The player walks the yard in first person (as in the BLOCK RAYS lab: the
 * engine's walking body through the grid's trace): FIRE digs the cell looked
 * at, ALT (on release) places a block on its face. A block put across a path
 * cuts it, a wall dug through opens a way: the walkers go the new way.
 *
 * The readout: the beacon's spot and the gate; the searches done, the paths
 * cut, the cells the searches took out this tick (its budget is 2048) and the
 * requests waiting; each walker's path state and length.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/snap.h"   /* snap_view_is: named cameras for pictures */
#include "physics/block3d.h"
#include "physics/block3d_gen.h"
#include "physics/block3d_kinds.h"
#include "physics/block3d_ray.h"
#include "physics/block3d_sweep.h"
#include "physics/block3d_trace.h"
#include "physics/pmove3d.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/orient3d.h"
#include "systems/blockpath3d.h"
#include "systems/walker3d.h"
#include "game/labs_gpu.h"

/* The grid's shape and pools (as the BLOCK RAYS lab's). */
enum {
    LAB_SIDE = 3,
    LAB_COLUMNS = LAB_SIDE * LAB_SIDE,
    LAB_SECTIONS = 4,     /* 64 cells tall: y -32 .. 31 */
    LAB_PAGES = 240,
    LAB_Y_MIN = -32,
    LAB_WALKERS = 6,
    LAB_SPOTS = 4,
};
#define LAB_GRID_BYTES BLOCK3_BYTES(LAB_COLUMNS, LAB_SECTIONS, LAB_PAGES)

enum { KIND_AIR, KIND_STONE, KIND_DIRT, KIND_GRASS, KIND_WATER, KIND_BRICK, KIND_GATE, KIND_PLACED, LAB_KIND_COUNT };

typedef struct LabBlockPaths {
    Uint64      store[(LAB_GRID_BYTES + 7) / 8];   /* the grid's block (Uint64s: aligned to 8 bytes) */
    BlockPaths3 paths;         /* the walkers' paths (systems/blockpath3d.h) */
    Walkers3    walkers;
    PmoveBody   body;          /* the player */
    Block3Ray   look;          /* the ray from the eye, after this tick's edits */
    bool        alt_used, alt_was;
    bool        gate_shut;
    int         spot;          /* the beacon's spot, 0 .. LAB_SPOTS - 1 */
    Uint32      arrived;       /* bit i: walker i came to the beacon at its present spot */
    int         arrivals;      /* walkers come to the beacon, all spots together */
    int         gate_moves;    /* the gate shut or opened */
    int         stuck;         /* walker-ticks spent inside a solid cell (never, if all is well) */
    int         dug, placed, refused;
} LabBlockPaths;

static void lab_block_paths_start(LabBlockPaths *s, Uint64 seed);
static void lab_block_paths_update(LabBlockPaths *s, const LabTick *t);
static void lab_block_paths_draw(const LabBlockPaths *s, Renderer *r, float alpha, float time);
static void lab_block_paths_bot(const LabBlockPaths *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds, radians, cells. */
static const float REACH       = 6.0f;     /* how far the eye's ray reaches */
static const float STEP_UP     = 1.05f;    /* bodies (the player's and the walkers') walk up a whole block */
static const float TURN_RATE   = 2.4f;
static const float MOUSE_TURN  = 0.003f;
static const float PITCH_MOST  = 1.45f;
static const float GATE_TIME   = 6.0f;     /* seconds the gate stays open, then shut */
static const float SPOT_TIME   = 9.0f;     /* seconds the beacon stays at a spot */
static const float ARRIVE      = 2.0f;     /* a walker this near the beacon (flat) has come to it */
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 840.0f;
static const float HUD_SIZE    = 17.0f;
static const float HUD_STEP    = 30.0f;
static const Vec3  SPAWN       = { 24.5f, 5.0f, 6.5f };
enum { WALL_Z = 24, GATE_X = 12, STILE_X = 34, TRENCH_Z = 30, PLATE_TOP = 4 };

/* The beacon's spots, in turn: north of the gate, on the platform, beyond the trench, south-east. */
static const Vec3 SPOTS[LAB_SPOTS] = { { 18.5f, 5.0f, 27.5f }, { 33.5f, 8.0f, 35.5f }, { 8.5f, 5.0f, 38.5f }, { 38.5f, 5.0f, 9.5f } };

static const Block3Kind KINDS[LAB_KIND_COUNT] = {
    [KIND_AIR] = { .name = "air", .flags = BLOCK3_REPLACEABLE },
    [KIND_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.42f, 0.42f, 0.45f, 1.0f } } },
    [KIND_DIRT] = { .name = "dirt", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                    .look = { .colour = { 0.45f, 0.30f, 0.18f, 1.0f } } },
    [KIND_GRASS] = { .name = "grass", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.30f, 0.62f, 0.22f, 1.0f } } },
    [KIND_WATER] = { .name = "water", .flags = BLOCK3_LIQUID | BLOCK3_REPLACEABLE, .sight = BLOCK3_SIGHT_CLEAR, .dims = 2,
                     .state_use = BLOCK3_STATE_LEVEL, .look = { .colour = { 0.15f, 0.35f, 0.75f, 1.0f } } },
    [KIND_BRICK] = { .name = "brick", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.62f, 0.28f, 0.22f, 1.0f } } },
    [KIND_GATE] = { .name = "gate", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                    .look = { .colour = { 0.9f, 0.55f, 0.15f, 1.0f }, .glow = 0.3f } },
    [KIND_PLACED] = { .name = "placed", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                      .look = { .colour = { 0.85f, 0.80f, 0.55f, 1.0f }, .glow = 0.15f } },
};

static const Block3Layers LAYERS = {
    .top = KIND_GRASS, .under = KIND_DIRT, .deep = KIND_STONE, .water = KIND_WATER,
    .ground_y = 4, .water_y = 2, .under_depth = 3, .hills = 3.0f, .hill_size = 22.0f,
};

static const Color WALKER_COLOURS[LAB_WALKERS] = {
    { 1.0f, 0.35f, 0.35f, 1.0f }, { 0.35f, 1.0f, 0.45f, 1.0f }, { 0.4f, 0.6f, 1.0f, 1.0f },
    { 1.0f, 0.9f, 0.3f, 1.0f },   { 0.9f, 0.4f, 1.0f, 1.0f },   { 0.3f, 0.95f, 0.95f, 1.0f },
};
static const Color LOOK_FACE = { 1.0f, 0.95f, 0.4f, 1.0f };
static const Color BEACON    = { 1.0f, 0.95f, 0.6f, 1.0f };
static const Color HUD_TEXT  = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM   = { 0.55f, 0.7f, 0.85f, 1.0f };

static Block3Draft g_draft;   /* 512 KB of scratch for generating, used only inside start */

static Block3Grid *grid(LabBlockPaths *s) { return (Block3Grid *)(void *)s->store; }
static const Block3Grid *cgrid(const LabBlockPaths *s) { return (const Block3Grid *)(const void *)s->store; }

/* The grid as rays, bodies and paths see it: the floats measured from cell (0, 0, 0). */
static Block3Frame lab_frame(const LabBlockPaths *s)
{
    return (Block3Frame){ cgrid(s), KINDS, LAB_KIND_COUNT, { 0, 0, 0 } };
}

static PmoveTuning lab_tuning(void)
{
    PmoveTuning t = pmove3_default_tuning();
    t.step_height = STEP_UP;
    t.move_speed = 7.0f;
    return t;
}

static Block3Pos cell(Sint32 x, Sint32 y, Sint32 z) { return (Block3Pos){ x, y, z }; }

/* The yard: a levelled plate (top cells at y = 4) with the wall, its gate
 * and stile, the trench and the platform. */
static void build_yard(Block3Grid *g)
{
    block3_fill(g, cell(2, 0, 2), cell(45, 3, 45), BLOCK3_CELL(KIND_DIRT, 0));
    block3_fill(g, cell(2, PLATE_TOP, 2), cell(45, PLATE_TOP, 45), BLOCK3_CELL(KIND_GRASS, 0));
    block3_fill(g, cell(2, 5, 2), cell(45, 31, 45), 0);
    for (Sint32 x = 2; x <= 45; x++)   /* the wall: bricks and stone in turn */
        for (Sint32 y = 5; y <= 7; y++) block3_set(g, x, y, WALL_Z, BLOCK3_CELL(((x + y) & 1) ? KIND_BRICK : KIND_STONE, 0));
    block3_fill(g, cell(GATE_X, 5, WALL_Z), cell(GATE_X + 1, 6, WALL_Z), 0);   /* the gate's opening, open at the start */
    for (Sint32 i = 0; i < 2; i++) {   /* the stile: two steps up each side, over the wall's top (y = 7) */
        block3_fill(g, cell(STILE_X, 5, WALL_Z - 2 + i), cell(STILE_X + 2, 5 + i, WALL_Z - 2 + i), BLOCK3_CELL(KIND_STONE, 0));
        block3_fill(g, cell(STILE_X, 5, WALL_Z + 2 - i), cell(STILE_X + 2, 5 + i, WALL_Z + 2 - i), BLOCK3_CELL(KIND_STONE, 0));
    }
    block3_fill(g, cell(2, 3, TRENCH_Z), cell(24, 4, TRENCH_Z + 1), 0);   /* the trench: 2 deep, 2 wide */
    block3_fill(g, cell(30, 5, 32), cell(36, 7, 38), BLOCK3_CELL(KIND_STONE, 0));   /* the platform, its top y = 7 */
    for (Sint32 i = 0; i < 3; i++) block3_fill(g, cell(27 + i, 5, 34), cell(27 + i, 5 + i, 36), BLOCK3_CELL(KIND_BRICK, 0));
}

static void lab_block_paths_start(LabBlockPaths *s, Uint64 seed)
{
    if (!block3_kinds_check(KINDS, LAB_KIND_COUNT)) return;
    Block3Config cfg = block3_config(LAB_Y_MIN, LAB_SECTIONS, LAB_COLUMNS, LAB_PAGES);
    cfg.below = BLOCK3_CELL(KIND_STONE, 0);
    if (!block3_init(grid(s), sizeof s->store, &cfg)) return;
    for (Sint32 i = 0; i < LAB_COLUMNS; i++) {
        block3_draft_begin(&g_draft, &cfg, i % LAB_SIDE, i / LAB_SIDE);
        block3_generate_layers(&LAYERS, seed, &g_draft);
        block3_column_load_draft(grid(s), &g_draft, false);
    }
    build_yard(grid(s));
    const PmoveTuning tuning = lab_tuning();
    pmove3_spawn(&s->body, &tuning, SPAWN, 0.0f);   /* facing north, at the wall */
    blockpath3_init(&s->paths, NULL);
    Walker3Config kind = walker3_config_default();
    kind.speed = 3.0f;
    kind.sight_range = 500.0f;   /* the beacon is always in sight: they chase it, never wander */
    kind.lose_time = 1.0e9f;
    kind.reach = 1.0f;
    kind.damage = 0;
    walkers3_init(&s->walkers, &kind);
    for (int i = 0; i < LAB_WALKERS; i++) {
        const Vec3 feet = vec3(6.5f + 5.0f * (float)i, 5.0f, 8.5f + (float)(i % 2) * 3.0f);
        const int w = walkers3_spawn(&s->walkers, 0, feet, 0.0f, seed + (Uint64)i, &tuning);
        walkers3_wake(&s->walkers, w);
    }
}

/* The way the eye looks: yaw 0 north (+z), pitch down from level. */
static Vec3 look_dir(float yaw, float pitch)
{
    return vec3(SDL_sinf(yaw) * SDL_cosf(pitch), -SDL_sinf(pitch), SDL_cosf(yaw) * SDL_cosf(pitch));
}

/* The player's body, one tick (as the BLOCK RAYS lab's). */
static void walk(LabBlockPaths *s, const LabTick *t)
{
    const Input *in = t->in;
    PmoveBody *b = &s->body;
    b->prev_pos = b->pos;
    b->prev_yaw = b->yaw;
    b->prev_pitch = b->pitch;
    b->prev_eye = b->eye;
    b->yaw += in->axis[AXIS_LOOK_X] * TURN_RATE * t->dt + in->mouse_dx * MOUSE_TURN;
    b->pitch = SDL_clamp(b->pitch + in->axis[AXIS_LOOK_Y] * TURN_RATE * t->dt + in->mouse_dy * MOUSE_TURN, -PITCH_MOST, PITCH_MOST);
    const PmoveTuning tuning = lab_tuning();
    const Block3Frame frame = lab_frame(s);
    const PmoveCmd cmd = { .forward = -in->move_y, .side = in->move_x };
    const PmoveWorld pw = { block3_pmove_trace, (void *)&frame };
    pmove3_tick(b, &tuning, &pw, &cmd, t->dt);
}

/* Whether a cell is clear of every body (the player's and the walkers'): a block may go there. */
static bool clear_of_bodies(const LabBlockPaths *s, Block3Pos c)
{
    const PmoveTuning tuning = lab_tuning();
    for (int i = -1; i < WALKERS3_MAX; i++) {
        if (i >= 0 && !s->walkers.items[i].active) continue;
        const PmoveBody *b = i < 0 ? &s->body : &s->walkers.items[i].body;
        const Vec3 mid = pmove3_centre(&tuning, b->pos, b->crouched), half = pmove3_half(&tuning, b->crouched);
        const bool apart = (float)c.x >= mid.x + half.x || (float)(c.x + 1) <= mid.x - half.x || (float)c.y >= mid.y + half.y ||
                           (float)(c.y + 1) <= mid.y - half.y || (float)c.z >= mid.z + half.z || (float)(c.z + 1) <= mid.z - half.z;
        if (!apart) return false;
    }
    return true;
}

/* FIRE digs the cell looked at; ALT's release places a block in front of its face. */
static void edit(LabBlockPaths *s, const Input *in)
{
    Block3Grid *g = grid(s);
    const bool fire = input_pressed(in, ACTION_FIRE), alt = input_down(in, ACTION_ALT);
    if (fire && !alt && s->look.hit && !s->look.inside && s->look.cell.y > LAB_Y_MIN) {
        if (block3_set(g, s->look.cell.x, s->look.cell.y, s->look.cell.z, 0)) s->dug++;
        else s->refused++;
    }
    if (alt && !s->alt_was) s->alt_used = false;
    if (alt && fire) s->alt_used = true;
    if (!alt && s->alt_was && !s->alt_used && s->look.hit && !s->look.inside) {
        const Block3Pos at = s->look.before;
        const bool empty = (block3_kind(KINDS, LAB_KIND_COUNT, block3_get(g, at.x, at.y, at.z))->flags & BLOCK3_REPLACEABLE) != 0;
        if (empty && clear_of_bodies(s, at) && block3_set(g, at.x, at.y, at.z, BLOCK3_CELL(KIND_PLACED, 0))) s->placed++;
        else s->refused++;
    }
    s->alt_was = alt;
}

/* The gate shuts for GATE_TIME, opens for GATE_TIME; a body in its opening keeps it open. */
static void move_gate(LabBlockPaths *s, float time)
{
    const bool shut = SDL_fmodf(time, 2.0f * GATE_TIME) >= GATE_TIME;
    if (shut == s->gate_shut) return;
    if (shut && (!clear_of_bodies(s, cell(GATE_X, 5, WALL_Z)) || !clear_of_bodies(s, cell(GATE_X + 1, 5, WALL_Z)) ||
                 !clear_of_bodies(s, cell(GATE_X, 6, WALL_Z)) || !clear_of_bodies(s, cell(GATE_X + 1, 6, WALL_Z))))
        return;
    block3_fill(grid(s), cell(GATE_X, 5, WALL_Z), cell(GATE_X + 1, 6, WALL_Z), shut ? BLOCK3_CELL(KIND_GATE, 0) : 0);
    s->gate_shut = shut;
    s->gate_moves++;
}

/* The walkers chase the beacon; the arrivals and any body inside a block are counted. */
static void move_walkers(LabBlockPaths *s, const LabTick *t)
{
    const int spot = (int)(t->time / SPOT_TIME) % LAB_SPOTS;
    if (spot != s->spot) {
        s->spot = spot;
        s->arrived = 0;
    }
    const PmoveTuning tuning = lab_tuning();
    const Block3Frame frame = lab_frame(s);
    const Walker3World ww = { .move = { block3_pmove_trace, (void *)&frame }, .tuning = &tuning, .paths = &s->paths, .blocks = &frame };
    walkers3_tick(&s->walkers, &ww, SPOTS[s->spot], true, t->dt);
    walkers3_separate(&s->walkers, &ww, &s->body);
    for (int i = 0; i < LAB_WALKERS; i++) {
        const Walker3 *m = &s->walkers.items[i];
        if (block3_box_overlaps(&frame, pmove3_centre(&tuning, m->body.pos, false), pmove3_half(&tuning, false))) s->stuck++;
        const Vec3 d = vec3_sub(m->body.pos, SPOTS[s->spot]);
        if (!(s->arrived & (1u << i)) && d.x * d.x + d.z * d.z < ARRIVE * ARRIVE && SDL_fabsf(d.y) < 1.0f) {
            s->arrived |= 1u << i;
            s->arrivals++;
        }
    }
}

static void lab_block_paths_update(LabBlockPaths *s, const LabTick *t)
{
    if (cgrid(s)->magic != BLOCK3_MAGIC) return;
    if (t->mouse_look != NULL) *t->mouse_look = true;
    walk(s, t);
    const Block3Frame frame = lab_frame(s);
    const Vec3 eye = vec3_add(s->body.pos, vec3(0.0f, s->body.eye, 0.0f));
    s->look = block3_ray(&frame, eye, look_dir(s->body.yaw, s->body.pitch), REACH, NULL);
    edit(s, t->in);
    move_gate(s, t->time);
    move_walkers(s, t);
    s->look = block3_ray(&frame, eye, look_dir(s->body.yaw, s->body.pitch), REACH, NULL);   /* after the edits */
}

/* ---- The draw side ---------------------------------------------------------------- */

/* The four corners of face 'f' (-x +x -y +y -z +z) of the box lo .. hi, and its normal. */
static Vec3 box_face(int f, Vec3 lo, Vec3 hi, Vec3 p[4])
{
    const int axis = f / 2, u = (axis + 1) % 3, v = (axis + 2) % 3;
    const float l[3] = { lo.x, lo.y, lo.z }, h[3] = { hi.x, hi.y, hi.z };
    for (int k = 0; k < 4; k++) {
        float c[3];
        c[axis] = (f % 2) ? h[axis] : l[axis];
        c[u] = (k == 1 || k == 2) ? h[u] : l[u];
        c[v] = (k >= 2) ? h[v] : l[v];
        p[(f % 2) ? k : 3 - k] = vec3(c[0], c[1], c[2]);   /* the winding turned on the low faces: each faces out */
    }
    return block3_face_normal(f);
}

static void draw_box(Depth3 *d, Vec3 lo, Vec3 hi, Color c, float glow)
{
    for (int f = 0; f < 6; f++) {
        Vec3 p[4];
        const Vec3 n = box_face(f, lo, hi, p);
        depth3_polygon(d, p, 4, n, c, glow, DEPTH3_PATTERN_PLAIN);
    }
}

/* One section: every face beside a cell that is not opaque (no mesher: as the BLOCK RAYS lab). */
static void draw_section(Depth3 *d, const Block3Grid *g, const Block3Near *near, Uint32 sy)
{
    static Block3Cell pad[BLOCK3_PADDED_CELLS];   /* static: draw runs on one thread */
    static const int STEP[6][3] = { { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 } };
    block3_near_padded(g, near, sy, pad);
    const float y0 = (float)(LAB_Y_MIN + (Sint32)sy * 16);
    for (int y = 0; y < 16; y++) {
        for (int z = 0; z < 16; z++) {
            for (int x = 0; x < 16; x++) {
                const Block3Cell c = pad[((y + 1) * 18 + (z + 1)) * 18 + (x + 1)];
                if (block3_kind_of(c) == KIND_AIR) continue;
                const Block3Kind *kind = block3_kind(KINDS, LAB_KIND_COUNT, c);
                const Vec3 lo = vec3((float)(near->cx * 16 + x), y0 + (float)y, (float)(near->cz * 16 + z));
                for (int f = 0; f < 6; f++) {
                    const Block3Cell n = pad[((y + 1 + STEP[f][1]) * 18 + (z + 1 + STEP[f][2])) * 18 + (x + 1 + STEP[f][0])];
                    const bool water = block3_kind_of(c) == KIND_WATER;
                    if (water ? (f != 3 || block3_kind_of(n) != KIND_AIR) : block3_sight(KINDS, LAB_KIND_COUNT, n) == BLOCK3_SIGHT_OPAQUE) continue;
                    Vec3 p[4];
                    const Vec3 nrm = box_face(f, lo, vec3_add(lo, vec3(1.0f, water ? 0.85f : 1.0f, 1.0f)), p);
                    depth3_polygon(d, p, 4, nrm, kind->look.colour, kind->look.glow, DEPTH3_PATTERN_PLAIN);
                }
            }
        }
    }
}

/* Each walker's body (a box in its colour) and its path ahead, a small tile on each cell's floor. */
static void draw_walkers(const LabBlockPaths *s, Depth3 *d, float alpha)
{
    const Block3Frame frame = lab_frame(s);
    const PmoveTuning tuning = lab_tuning();
    for (int i = 0; i < LAB_WALKERS; i++) {
        const Walker3 *m = &s->walkers.items[i];
        const Vec3 feet = vec3_lerp(m->body.prev_pos, m->body.pos, alpha);
        const Vec3 half = pmove3_half(&tuning, false), mid = pmove3_centre(&tuning, feet, false);
        draw_box(d, vec3_sub(mid, half), vec3_add(mid, half), WALKER_COLOURS[i], 0.35f);
        const BlockPath3 *p = blockpath3_get(&s->paths, i);
        Block3Pos cells[BLOCKPATH3_CELLS];
        const int n = blockpath3_cells(p, m->path_at, cells, BLOCKPATH3_CELLS);
        for (int k = 0; k < n; k++) {
            const Vec3 at = blockpath3_feet(&frame, cells[k]);
            draw_box(d, vec3(at.x - 0.15f, at.y + 0.02f, at.z - 0.15f), vec3(at.x + 0.15f, at.y + 0.06f, at.z + 0.15f), WALKER_COLOURS[i], 0.8f);
        }
    }
}

static void draw_world(const LabBlockPaths *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    const PmoveBody *b = &s->body;
    const Vec3 feet = vec3_lerp(b->prev_pos, b->pos, alpha);
    const float yaw = b->prev_yaw + (b->yaw - b->prev_yaw) * alpha, pitch = b->prev_pitch + (b->pitch - b->prev_pitch) * alpha;
    const float eye = b->prev_eye + (b->eye - b->prev_eye) * alpha;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = vec3_add(feet, vec3(0.0f, eye, 0.0f));
    scene.view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
    scene.time = time;
    if (snap_view_is("over")) depth3_look_at(&scene, vec3(24.0f, 46.0f, -6.0f), vec3(24.0f, 4.0f, 26.0f), vec3(0, 1, 0));
    const Block3Grid *g = cgrid(s);
    for (Sint32 cz = 0; cz < LAB_SIDE; cz++) {
        for (Sint32 cx = 0; cx < LAB_SIDE; cx++) {
            const Block3Near near = block3_near(g, cx, cz);
            for (Uint32 sy = 1; sy <= 2; sy++) draw_section(d, g, &near, sy);   /* y -16 .. 15: the land and the yard */
        }
    }
    draw_walkers(s, d, alpha);
    const Vec3 spot = SPOTS[s->spot];
    draw_box(d, vec3(spot.x - 0.2f, spot.y, spot.z - 0.2f), vec3(spot.x + 0.2f, spot.y + 3.0f, spot.z + 0.2f), BEACON, 1.5f);
    if (s->look.hit && !s->look.inside) {
        const Vec3 lo = vec3((float)s->look.cell.x - 0.01f, (float)s->look.cell.y - 0.01f, (float)s->look.cell.z - 0.01f);
        Vec3 p[4];
        const Vec3 n = box_face(s->look.face, lo, vec3_add(lo, vec3(1.02f, 1.02f, 1.02f)), p);
        depth3_polygon(d, p, 4, n, LOOK_FACE, 1.2f, DEPTH3_PATTERN_PLAIN);
    }
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabBlockPaths *s, Renderer *r)
{
    static const char *const STATES[] = { "NONE", "FOUND", "PARTIAL", "NO START", "STALE" };
    static const char *const SPOT_NAMES[LAB_SPOTS] = { "NORTH OF THE GATE", "ON THE PLATFORM", "BEYOND THE TRENCH", "SOUTH-EAST" };
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 2.5f), (float)GAME_WIDTH, HUD_STEP * 6.6f, (Color){ 0, 0, 0, 0.55f });
    char line[240];
    int waiting = 0;
    for (int i = 0; i < LAB_WALKERS; i++) waiting += blockpath3_waiting(&s->paths, i);
    SDL_snprintf(line, sizeof line, "BEACON %s   GATE %s   ARRIVALS %d", SPOT_NAMES[s->spot], s->gate_shut ? "SHUT" : "OPEN", s->arrivals);
    lab_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    SDL_snprintf(line, sizeof line, "SEARCHES %u   PATHS CUT OR STALE %u   CELLS SEARCHED THIS TICK %d OF %d   WAITING %d",
                 (unsigned)s->paths.searches, (unsigned)s->paths.cut, s->paths.spent, s->paths.cfg.budget, waiting);
    lab_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    for (int row = 0; row < 2; row++) {
        int at = 0;
        line[0] = '\0';
        for (int i = row * 3; i < row * 3 + 3; i++) {
            const BlockPath3 *p = blockpath3_get(&s->paths, i);
            at += SDL_snprintf(line + at, sizeof line - (size_t)at, "WALKER %d: %s, %d CELLS, AT %d    ", i + 1, STATES[p->state], p->count,
                               s->walkers.items[i].path_at);
        }
        lab_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP * (float)(2 + row)), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    }
    SDL_snprintf(line, sizeof line, "DUG %d  PLACED %d  REFUSED %d", s->dug, s->placed, s->refused);
    lab_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP * 4.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    lab_text(r, "MOVE: WALK   LOOK OR MOUSE: TURN   FIRE: DIG   ALT (LET GO): PLACE (BLOCK THEIR WAY, OR DIG A NEW ONE)",
                   vec2(HUD_X, HUD_Y + HUD_STEP * 5.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_block_paths_draw(const LabBlockPaths *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL && cgrid(s)->magic == BLOCK3_MAGIC) draw_world(s, d, r, alpha, time);
    draw_hud(s, r);
}

/* The bot: walks to the wall, looks at it and digs a hole and fills it, now and then. */
static void lab_block_paths_bot(const LabBlockPaths *s, Input *in, Uint64 tick)
{
    float yaw = 0.0f, pitch = 0.2f;   /* north, at the wall */
    in->axis[AXIS_MOVE_Y] = tick < 120 ? -1.0f : 0.0f;
    if (tick >= 120) {
        yaw = -0.6f + (float)((tick / 180) % 3) * 0.6f;
        pitch = 0.1f;
        in->down[ACTION_FIRE] = (tick % 90) == 30;
        in->down[ACTION_ALT] = (tick % 90) >= 70 && (tick % 90) < 73;
    }
    const float turn = SDL_atan2f(SDL_sinf(yaw - s->body.yaw), SDL_cosf(yaw - s->body.yaw));
    in->axis[AXIS_LOOK_X] = SDL_clamp(turn * 4.0f, -1.0f, 1.0f);
    in->axis[AXIS_LOOK_Y] = SDL_clamp((pitch - s->body.pitch) * 4.0f, -1.0f, 1.0f);
}

/* ---- The lab's own checks (labs.world runs them) ----------------------------------------- */

static void lab_block_paths_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("block_paths"), 1, (int)(GAME_TICK_RATE * (SPOT_TIME + 2.0f * GATE_TIME)));   /* 21 s */
    const LabBlockPaths *s = LAB_CONST_AS(LabBlockPaths, &run.state);
    REQUIRE(cgrid(s)->magic == BLOCK3_MAGIC);
    CHECK(s->stuck == 0);                              /* no walker was ever inside a block */
    CHECK(s->arrivals >= 3);                           /* through the gate to the first spot, and on to the platform */
    CHECK(s->gate_moves >= 2);                         /* the gate shut and opened ... */
    CHECK(s->paths.cut > 0);                           /* ... and paths were cut or made stale, and searched again */
    CHECK(s->paths.searches > LAB_WALKERS && s->paths.refused == 0);
    CHECK(s->dug > 0 && s->placed > 0);
    CHECK(cgrid(s)->refused_cells == 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(block_paths, LabBlockPaths, "BLOCK PATHS", "WALKERS FIND THEIR WAY THROUGH A BLOCK GRID AS IT IS DUG AND BUILT", "world", lab_block_paths_check);
