/* =============================================================================
 * game/lab_mesh_refill.c: the MESH REFILL lab, a pool of refilled meshes
 * drawn through shared indices, in the lit 3D pass
 *
 * What it shows: render3d/depth3d_mesh.h's REFILLABLE meshes
 * (depth3_mesh_init_room, depth3_mesh_refill) and SHARED INDICES
 * (Depth3Indices, depth3_mesh_init_room_indexed), the two pieces a planet
 * refined round the eye is streamed with. Nine square patches of ground, a
 * grid of 48 x 48 cells each, ripple; every patch is REFILLED into its own
 * room a few times a second (its new heights and normals replace all its
 * vertices: no allocation), in turn, so the pool is always being rewritten
 * somewhere. The patches are lit by the sun, cast shadows on a floor below,
 * and are seen through the labs' shared lit pass (game/labs_gpu.h).
 *
 * FIRE switches the pool between its two kinds:
 *   SHARED INDICES: each room holds the grid's 49 x 49 vertices once, and
 *     the 48 x 48 x 6 vertex numbers of its triangles are ONE Depth3Indices
 *     made once and shared by all nine;
 *   PLAIN: each room holds all three corners of every triangle (6 vertices
 *     a cell), so a refill sends nearly six times the bytes.
 * The picture is the same; the HUD says what each costs. ALT stops and
 * starts the refills (the ripple freezes: the meshes keep what they hold).
 * The LOOK axes (the arrows) and MOVE X turn the camera round the pool,
 * MOVE Y (W / S) and the wheel move it nearer and farther.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The meshes are the
 * draw side's (lab_mesh_refill.c), never the state's: the state says only
 * WHICH refill each patch is on, and the draw refills a mesh whose number
 * differs from the one it holds.
 *
 * Three parts:
 *   the RULES (start, update): the camera's numbers, the kind of pool
 *     (FIRE), frozen or not (ALT), and for each patch a REFILL NUMBER and
 *     the clock at that refill. Pure: no GPU, no clock of their own.
 *   the GEOMETRY (lab_mesh_refill_grid, _indices, _expand): a patch's
 *     vertices worked out from the state, pure, so the tests check them.
 *   the DRAW SIDE: the pool's GPU objects (file-scope statics: drawing
 *     state, never the lab's state), made the first time a frame has the
 *     labs' lit pass (game/labs_gpu.h), and released by the labs' GPU
 *     shutdown hook through lab_gpu_on_release. Each frame it refills the
 *     rooms whose refill number is not the one they hold, then draws.
 *
 * THE POOL. Two sets of nine rooms are made once, at their full size:
 *   g_rooms[KIND_INDEXED][i]: depth3_mesh_init_room_indexed, room for the
 *     grid's 2401 vertices, its triangles ONE Depth3Indices (g_indices);
 *   g_rooms[KIND_PLAIN][i]: depth3_mesh_init_room, room for 13824
 *     vertices, three for every triangle.
 * A refill (depth3_mesh_refill) copies new vertices in and allocates
 * nothing; only the set FIRE picked is refilled and drawn, so after a
 * switch the other set catches up the frame it is next drawn.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/depth3d.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d_mesh.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"

enum {
    LAB_MESH_REFILL_COPIES = 9,      /* patches in the pool, 3 x 3 */
    LAB_MESH_REFILL_CELLS = 48,      /* grid cells along a patch's side */
    LAB_MESH_REFILL_GRID = (LAB_MESH_REFILL_CELLS + 1) * (LAB_MESH_REFILL_CELLS + 1),   /* vertices, each once: 2401 */
    LAB_MESH_REFILL_TRIANGLE_VERTICES = LAB_MESH_REFILL_CELLS * LAB_MESH_REFILL_CELLS * 6,   /* two triangles a cell: 13824 */
};

typedef struct LabMeshRefill {
    float  yaw, prev_yaw;          /* the camera's turn round the pool, radians (prev_: last tick's) */
    float  pitch, prev_pitch;      /* how far it looks down on it */
    float  dist, prev_dist;        /* its distance from the pool's middle, metres */
    Uint32 refill[LAB_MESH_REFILL_COPIES];   /* each patch's refill number: 1 at the start, +1 each refill */
    float  phase[LAB_MESH_REFILL_COPIES];    /* the lab's clock at that refill: the heights are worked out at it */
    Uint32 tick;                   /* ticks since the start: whose turn it is to be refilled */
    Uint32 refills;                /* refills asked for since the start (the tests read it) */
    bool   plain;                  /* false: shared indices; true: plain triangles (FIRE) */
    bool   frozen;                 /* true: no refills (ALT) */
    int    switches;               /* how many times FIRE switched the kind (the tests read it) */
} LabMeshRefill;

/* Starts the lab: shared indices, refilling, the camera above the pool. */
static void lab_mesh_refill_start(LabMeshRefill *s, Uint64 seed);

/* One tick: the camera moves, FIRE switches the kind, ALT freezes, and the
 * patches whose turn it is take a new refill number and phase. */
static void lab_mesh_refill_update(LabMeshRefill *s, const LabTick *t);

/* Refills the meshes whose refill number changed, draws the pool through
 * the labs' lit pass (nothing 3D without a GPU), then the HUD. */
static void lab_mesh_refill_draw(const LabMeshRefill *s, Renderer *r, float alpha, float time);

/* Turns round the pool, nods, taps FIRE now and then and ALT twice a minute. */
static void lab_mesh_refill_bot(const LabMeshRefill *s, Input *in, Uint64 tick);

/* ---- The patch's geometry: pure, so the tests can check it ----------------- */

/* Writes patch 'copy' as the state's refill left it, in the patch's own
 * space (round the origin): LAB_MESH_REFILL_GRID vertices into 'out', row
 * by row, each with its height, its normal (length 1) and its colour.
 * Returns the count. */
static Uint32 lab_mesh_refill_grid(const LabMeshRefill *s, int copy, Depth3Vertex *out);

/* Writes the grid's triangles as vertex numbers into 'out' (room for
 * LAB_MESH_REFILL_TRIANGLE_VERTICES), two a cell, counter-clockwise seen
 * from above. Returns the count. */
static Uint32 lab_mesh_refill_indices(Uint16 *out);

/* Writes the triangles of 'grid' that 'indices' name ('count' numbers),
 * each corner in full, into 'out' (room for 'count'): the PLAIN kind's
 * vertices. Returns the count. */
static Uint32 lab_mesh_refill_expand(const Depth3Vertex *grid, const Uint16 *indices, Uint32 count, Depth3Vertex *out);

/* The lab's numbers: metres, seconds and radians. */
static const float PATCH_SIZE   = 8.0f;     /* a patch's side */
static const float SPACING      = 9.0f;     /* between the patches' middles */
static const Uint32 REFILL_TICKS = 4;       /* each patch is refilled every this many ticks (15 a second) */
static const float WAVE_HEIGHT  = 0.55f;    /* the ring ripple's height */
static const float WAVE_NUMBER  = 1.6f;     /* its radians a metre */
static const float WAVE_SPEED   = 3.0f;     /* its radians a second */
static const float SWELL_HEIGHT = 0.25f;    /* a long swell across every patch */
static const float SWELL_NUMBER = 0.5f;
static const float SWELL_SPEED  = 1.1f;
static const float SLOPE_STEP   = 0.05f;    /* metres either side, to work out a normal from the heights */
static const float FLOOR_Y      = -2.0f;    /* the floor the shadows fall on */
static const float FLOOR_HALF   = 22.0f;
static const float SKY_HALF     = 1500.0f;  /* the sky box round the eye */
static const float TURN_RATE    = 1.2f;     /* the camera's turn at a full push, radians a second */
static const float PITCH_MIN    = 0.12f;
static const float PITCH_MAX    = 1.4f;
static const float DIST_MIN     = 8.0f;
static const float DIST_MAX     = 70.0f;
static const float DIST_START   = 34.0f;
static const float ZOOM_RATE    = 0.12f;    /* a wheel notch changes the distance by this share */
static const float KEY_ZOOM     = 1.2f;     /* W / S: the share a second */
static const float HUD_X        = 40.0f;
static const float HUD_Y        = 900.0f;   /* the first HUD line's top */
static const float HUD_SIZE     = 20.0f;
static const float HUD_STEP     = 34.0f;    /* between HUD lines */

/* Colours: art direction, so they stay in code. Patch i takes PATCH_COLORS[i % 3]. */
static const Color PATCH_COLORS[3] = { { 0.85f, 0.45f, 0.25f, 1 }, { 0.30f, 0.65f, 0.85f, 1 }, { 0.55f, 0.80f, 0.35f, 1 } };
static const Color FLOOR_COLOR = { 0.35f, 0.36f, 0.40f, 1.0f };
static const Color HUD_TEXT    = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM     = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color HUD_HOT     = { 1.0f, 0.85f, 0.3f, 1.0f };

enum { KIND_INDEXED, KIND_PLAIN, KIND_COUNT };

/* ---- The rules ------------------------------------------------------------- */

static void wrap_turn(float *now, float *prev)
{
    const float turn = 2.0f * SDL_PI_F;
    if (*now > turn)  { *now -= turn; *prev -= turn; }
    if (*now < -turn) { *now += turn; *prev += turn; }
}

static float blend(float prev, float now, float alpha)
{
    return prev + (now - prev) * alpha;
}

static void lab_mesh_refill_start(LabMeshRefill *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->yaw = s->prev_yaw = 0.6f;
    s->pitch = s->prev_pitch = 0.55f;
    s->dist = s->prev_dist = DIST_START;
    for (int i = 0; i < LAB_MESH_REFILL_COPIES; i++) s->refill[i] = 1;   /* every patch has its first filling to be given */
}

static void lab_mesh_refill_update(LabMeshRefill *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    s->prev_pitch = s->pitch;
    s->prev_dist = s->dist;

    s->yaw += (in->axis[AXIS_LOOK_X] + in->move_x) * TURN_RATE * t->dt;
    s->pitch = SDL_clamp(s->pitch + in->axis[AXIS_LOOK_Y] * TURN_RATE * t->dt, PITCH_MIN, PITCH_MAX);
    const float zoom = in->wheel * ZOOM_RATE - in->move_y * KEY_ZOOM * t->dt;   /* move_y is -1 for W: nearer */
    s->dist = SDL_clamp(s->dist * SDL_expf(-zoom), DIST_MIN, DIST_MAX);
    wrap_turn(&s->yaw, &s->prev_yaw);

    if (input_pressed(in, ACTION_FIRE)) {
        s->plain = !s->plain;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->plain ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->frozen = !s->frozen;
        lab_emit(t, EVT_LAB_PING, s->frozen ? 3 : 2, (float)GAME_WIDTH * 0.5f);
    }
    s->tick++;
    if (s->frozen) return;
    /* The patches take turns: patch i on the ticks where (tick + i) is a
     * multiple of REFILL_TICKS, so a few are refilled every tick. */
    for (int i = 0; i < LAB_MESH_REFILL_COPIES; i++) {
        if ((s->tick + (Uint32)i) % REFILL_TICKS != 0) continue;
        s->refill[i]++;
        s->phase[i] = t->time + t->dt;   /* the clock at the end of this tick */
        s->refills++;
    }
}

/* ---- The geometry ------------------------------------------------------------ */

/* Patch 'copy's height at (x, z) of its own space at clock 'when': a ring
 * ripple spreading from a centre of its own, on a long swell. */
static float patch_height(int copy, float x, float z, float when)
{
    const float a = (float)copy * 2.1f;
    const float cx = 2.2f * SDL_cosf(a), cz = 2.2f * SDL_sinf(a);
    const float r = SDL_sqrtf((x - cx) * (x - cx) + (z - cz) * (z - cz));
    const float ring = WAVE_HEIGHT * SDL_sinf(WAVE_NUMBER * r - WAVE_SPEED * when + (float)copy * 0.7f) / (1.0f + 0.25f * r);
    const float swell = SWELL_HEIGHT * SDL_sinf(SWELL_NUMBER * (0.8f * x + 0.6f * z) - SWELL_SPEED * when);
    return ring + swell;
}

static Uint32 lab_mesh_refill_grid(const LabMeshRefill *s, int copy, Depth3Vertex *out)
{
    const int n = LAB_MESH_REFILL_CELLS;
    const float when = s->phase[copy], cell = PATCH_SIZE / (float)n, half = PATCH_SIZE * 0.5f;
    const Color c = PATCH_COLORS[copy % 3];
    const float plain = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f);
    Uint32 k = 0;
    for (int row = 0; row <= n; row++) {
        for (int col = 0; col <= n; col++) {
            const float x = (float)col * cell - half, z = (float)row * cell - half;
            const float y = patch_height(copy, x, z, when);
            /* The slope from the heights a little either side ("central
             * differences"); the normal leans against it. */
            const float dx = (patch_height(copy, x + SLOPE_STEP, z, when) - patch_height(copy, x - SLOPE_STEP, z, when)) / (2.0f * SLOPE_STEP);
            const float dz = (patch_height(copy, x, z + SLOPE_STEP, when) - patch_height(copy, x, z - SLOPE_STEP, when)) / (2.0f * SLOPE_STEP);
            const Vec3 nrm = vec3_normalise(vec3(-dx, 1.0f, -dz), vec3(0.0f, 1.0f, 0.0f));
            const float shade = SDL_clamp(0.8f + 0.5f * y, 0.3f, 1.0f);   /* crests lighter, troughs darker */
            out[k++] = (Depth3Vertex){ x, y, z, nrm.x, nrm.y, nrm.z, c.r * shade, c.g * shade, c.b * shade, 0.0f, plain, 0.0f };
        }
    }
    return k;
}

static Uint32 lab_mesh_refill_indices(Uint16 *out)
{
    const int n = LAB_MESH_REFILL_CELLS, w = n + 1;   /* w: vertices along a row */
    Uint32 k = 0;
    for (int row = 0; row < n; row++) {
        for (int col = 0; col < n; col++) {
            /* The cell's corners as vertex numbers: a, b along the row, c, d on the next. */
            const Uint16 a = (Uint16)(row * w + col), b = (Uint16)(a + 1), c = (Uint16)(a + w), d = (Uint16)(c + 1);
            out[k++] = a; out[k++] = c; out[k++] = b;
            out[k++] = b; out[k++] = c; out[k++] = d;
        }
    }
    return k;
}

static Uint32 lab_mesh_refill_expand(const Depth3Vertex *grid, const Uint16 *indices, Uint32 count, Depth3Vertex *out)
{
    for (Uint32 i = 0; i < count; i++) out[i] = grid[indices[i]];   /* a struct copied whole, all 48 bytes */
    return count;
}

/* ---- The draw side: the pool on the GPU ----------------------------------- */

/* Made by make_pool on the labs' pass, released by release_pool. Static:
 * they live for the run (the vertex arrays are too big for the stack). */
static Depth3Indices g_indices;                                   /* the grid's triangles, once, for every indexed room */
static Depth3Mesh    g_rooms[KIND_COUNT][LAB_MESH_REFILL_COPIES];
static Uint32        g_holds[KIND_COUNT][LAB_MESH_REFILL_COPIES];  /* the refill number each room holds (0: none yet) */
static Uint32        g_last_tick;                                 /* the state's tick at the last frame: smaller means the lab started again */
static bool          g_made;
static Uint16        g_index_list[LAB_MESH_REFILL_TRIANGLE_VERTICES];
static Depth3Vertex  g_grid[LAB_MESH_REFILL_GRID];
static Depth3Vertex  g_plain[LAB_MESH_REFILL_TRIANGLE_VERTICES];
/* Refills a second, counted on the lab's clock: the refills the draw really did, so a slow frame rate shows
 * (several ticks between two frames ask for one refill of a patch, its newest). */
static float g_window_start;
static int   g_window_refills, g_refill_rate = -1;

/* The GPU release (lab_gpu_on_release): the rooms, then the numbers they
 * draw through, then everything forgotten so a new pass makes them again. */
static void release_pool(void)
{
    for (int k = 0; k < KIND_COUNT; k++) {
        for (int i = 0; i < LAB_MESH_REFILL_COPIES; i++) depth3_mesh_release(&g_rooms[k][i]);
    }
    depth3_indices_release(&g_indices);
    SDL_memset(g_holds, 0, sizeof g_holds);   /* sizeof an array: all of its bytes */
    g_last_tick = 0;
    g_made = false;
}

/* Makes both sets of rooms on pass 'd' (BORROWED for the call). A failure
 * is logged by the engine and leaves that room zeroed: it is skipped. */
static void make_pool(Depth3 *d)
{
    g_made = true;
    const Uint32 n = lab_mesh_refill_indices(g_index_list);
    (void)depth3_indices_init(&g_indices, d, g_index_list, n);
    for (int i = 0; i < LAB_MESH_REFILL_COPIES; i++) {
        (void)depth3_mesh_init_room_indexed(&g_rooms[KIND_INDEXED][i], d, LAB_MESH_REFILL_GRID, &g_indices);
        (void)depth3_mesh_init_room(&g_rooms[KIND_PLAIN][i], d, LAB_MESH_REFILL_TRIANGLE_VERTICES);
    }
    (void)lab_gpu_on_release(release_pool);
}

/* Refills every room of the kind shown whose refill number is not the one
 * it holds. Returns how many were refilled. */
static int refill_pool(const LabMeshRefill *s, Depth3 *d)
{
    const int kind = s->plain ? KIND_PLAIN : KIND_INDEXED;
    if (s->tick < g_last_tick) SDL_memset(g_holds, 0, sizeof g_holds);   /* started again: the numbers count from 1 again */
    g_last_tick = s->tick;
    int done = 0;
    for (int i = 0; i < LAB_MESH_REFILL_COPIES; i++) {
        Depth3Mesh *m = &g_rooms[kind][i];
        if (m->capacity == 0) continue;   /* never made */
        if (g_holds[kind][i] == s->refill[i]) continue;
        const Uint32 grid = lab_mesh_refill_grid(s, i, g_grid);
        const bool ok = kind == KIND_PLAIN
            ? depth3_mesh_refill(m, d, g_plain, lab_mesh_refill_expand(g_grid, g_index_list, LAB_MESH_REFILL_TRIANGLE_VERTICES, g_plain))
            : depth3_mesh_refill(m, d, g_grid, grid);
        if (!ok) continue;
        g_holds[kind][i] = s->refill[i];
        done++;
    }
    return done;
}

/* A box far round the eye, every face the sky pattern (as halls' scene_draw_sky). */
static void draw_sky(Depth3 *d, Vec3 eye)
{
    const float h = SKY_HALF;
    const Color none = { 0, 0, 0, 1 };
    for (int axis = 0; axis < 3; axis++) {
        for (int k = -1; k <= 1; k += 2) {
            Vec3 pts[4];
            for (int c = 0; c < 4; c++) {
                const float u = (c == 1 || c == 2) ? h : -h, v = c >= 2 ? h : -h, w = (float)k * h;
                const Vec3 local = axis == 0 ? vec3(w, u, v) : axis == 1 ? vec3(u, w, v) : vec3(u, v, w);
                pts[c] = vec3_add(eye, local);
            }
            const Vec3 n = axis == 0 ? vec3((float)-k, 0, 0) : axis == 1 ? vec3(0, (float)-k, 0) : vec3(0, 0, (float)-k);
            depth3_polygon(d, pts, 4, n, none, 0.0f, DEPTH3_PATTERN_SKY);
        }
    }
}

/* Patch i's middle in the world: a 3 x 3 square round the origin. */
static Vec3 patch_at(int i)
{
    const int col = i % 3, row = i / 3;   /* whole-number division on purpose: the row */
    return vec3((float)(col - 1) * SPACING, 0.0f, (float)(row - 1) * SPACING);
}

/* The 3D half: the pool refilled and drawn through the labs' pass. */
static void draw_pool(const LabMeshRefill *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!g_made) make_pool(d);
    const int done = refill_pool(s, d);
    if (time < g_window_start || time - g_window_start >= 1.0f) {   /* a new second (or the lab started again) */
        g_refill_rate = time < g_window_start ? -1 : g_window_refills;   /* -1: no whole second counted yet */
        g_window_start = time;
        g_window_refills = 0;
    }
    g_window_refills += done;
    if (!depth3_begin(d, r)) return;

    const Basis3 view = basis3_from_yaw_pitch_roll(blend(s->prev_yaw, s->yaw, alpha), blend(s->prev_pitch, s->pitch, alpha), 0.0f);
    const Vec3 eye = vec3_sub(vec3(0.0f, 0.0f, 0.0f), vec3_scale(view.forward, blend(s->prev_dist, s->dist, alpha)));
    draw_sky(d, eye);
    const int kind = s->plain ? KIND_PLAIN : KIND_INDEXED;
    for (int i = 0; i < LAB_MESH_REFILL_COPIES; i++) {
        const Depth3Instance at = depth3_instance(patch_at(i), 0.0f, 1.0f);
        depth3_mesh_draw(d, &g_rooms[kind][i], &at);   /* a room never filled is refused, counted */
    }
    depth3_end_casters(d);   /* the floor only receives shadows */
    const Vec3 floor[4] = {
        { -FLOOR_HALF, FLOOR_Y, -FLOOR_HALF }, { FLOOR_HALF, FLOOR_Y, -FLOOR_HALF },
        { FLOOR_HALF, FLOOR_Y, FLOOR_HALF }, { -FLOOR_HALF, FLOOR_Y, FLOOR_HALF },
    };
    depth3_polygon(d, floor, 4, vec3(0.0f, 1.0f, 0.0f), FLOOR_COLOR, 0.0f, DEPTH3_PATTERN_GRATING);

    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = eye;
    scene.view = view;
    scene.time = time;
    scene.fog_density = 0.004f;   /* thin: the far patches stay clear */
    depth3_end(d, r, &scene);
}

/* The HUD: what the pool is, what a mesh costs, how often it is refilled. */
static void draw_hud(const LabMeshRefill *s, Renderer *r, bool drawn)
{
    const int grid_kb = (int)(LAB_MESH_REFILL_GRID * sizeof(Depth3Vertex) / 1024);
    const int plain_kb = (int)(LAB_MESH_REFILL_TRIANGLE_VERTICES * sizeof(Depth3Vertex) / 1024);
    const int index_kb = (int)(LAB_MESH_REFILL_TRIANGLE_VERTICES * sizeof(Uint16) / 1024);
    const int per_mesh_kb = s->plain ? plain_kb : grid_kb;
    char line[128];   /* snprintf never writes past 'sizeof line' bytes */
    float y = HUD_Y;
    /* A dark band under the lines, so they read over the bright 3D picture. */
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 3.6f, (Color){ 0, 0, 0, 0.55f });
    if (s->plain) {
        snprintf(line, sizeof line, "PLAIN TRIANGLES: %d VERTICES A MESH (%d KB), 3 FOR EVERY TRIANGLE",
                 LAB_MESH_REFILL_TRIANGLE_VERTICES, plain_kb);
    } else {
        snprintf(line, sizeof line, "SHARED INDICES: %d VERTICES A MESH (%d KB), ONE LIST OF %d NUMBERS FOR ALL (%d KB)",
                 LAB_MESH_REFILL_GRID, grid_kb, LAB_MESH_REFILL_TRIANGLE_VERTICES, index_kb);
    }
    font_draw_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    y += HUD_STEP;
    if (!drawn) {
        snprintf(line, sizeof line, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    } else if (s->frozen) {
        snprintf(line, sizeof line, "%d MESHES  REFILLS STOPPED: EACH KEEPS WHAT IT HOLDS", LAB_MESH_REFILL_COPIES);
    } else if (g_refill_rate < 0) {
        snprintf(line, sizeof line, "%d MESHES OF %dX%d CELLS  REFILLS A SECOND: COUNTING", LAB_MESH_REFILL_COPIES,
                 LAB_MESH_REFILL_CELLS, LAB_MESH_REFILL_CELLS);
    } else {
        snprintf(line, sizeof line, "%d MESHES OF %dX%d CELLS  %d REFILLS A SECOND  %.1f MB A SECOND TO THE GPU",
                 LAB_MESH_REFILL_COPIES, LAB_MESH_REFILL_CELLS, LAB_MESH_REFILL_CELLS, g_refill_rate,
                 (double)(g_refill_rate * per_mesh_kb) / 1024.0);
    }
    font_draw_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, s->frozen ? HUD_HOT : HUD_DIM);
    y += HUD_STEP;
    font_draw_text(r, "FIRE: INDICES / PLAIN   ALT: STOP / START REFILLS   ARROWS: TURN   W S WHEEL: NEARER",
                   vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_mesh_refill_draw(const LabMeshRefill *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_pool(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_mesh_refill_bot(const LabMeshRefill *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_LOOK_X] = ((tick / 480) % 2 == 0) ? 0.3f : -0.3f;   /* round one way, then the other */
    in->axis[AXIS_LOOK_Y] = ((tick / 300) % 4 == 1) ? 0.25f : (((tick / 300) % 4 == 3) ? -0.25f : 0.0f);
    in->down[ACTION_FIRE] = (tick % 360) >= 240 && (tick % 360) < 243;   /* a tap at 4 s, then every 6 s */
    const Uint64 minute = tick % 1800;
    in->down[ACTION_ALT] = (minute >= 1200 && minute < 1203) || (minute >= 1500 && minute < 1503);   /* frozen from 20 s to 25 s */
}

/* MESH REFILL: the rules take turns refilling the patches, and the two
 * kinds of room the draw side keeps them in give the same triangles. The
 * GPU side cannot run here, so the rooms are made on a COLLECTING pass
 * (no GPU: each is its CPU copy, and a draw writes its triangles out in
 * full) from the lab's own geometry. */
static void lab_mesh_refill_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("mesh_refill"), 1, LAB_TEST_TICKS);
    const LabMeshRefill *s = LAB_AS(LabMeshRefill, &run.state);
    /* FIRE at tick 240 of every 360: once in ten seconds; ALT not yet (20 s). */
    CHECK(s->switches == 1 && s->plain && !s->frozen && run.events_seen == 1);
    /* Every patch is refilled every 4th tick: 150 times in 600 ticks, after its first. */
    CHECK(s->refills == (Uint32)(LAB_MESH_REFILL_COPIES * LAB_TEST_TICKS / 4));
    for (int i = 0; i < LAB_MESH_REFILL_COPIES; i++) CHECK(s->refill[i] == 1 + LAB_TEST_TICKS / 4 && s->phase[i] > 9.0f);

    static Depth3Vertex grid[LAB_MESH_REFILL_GRID], plain[LAB_MESH_REFILL_TRIANGLE_VERTICES];
    static Depth3Vertex out[LAB_MESH_REFILL_TRIANGLE_VERTICES];
    static Uint16 ix[LAB_MESH_REFILL_TRIANGLE_VERTICES];
    CHECK(lab_mesh_refill_grid(s, 4, grid) == LAB_MESH_REFILL_GRID);
    bool normals = true;
    for (int v = 0; v < LAB_MESH_REFILL_GRID; v++) {
        const float len = SDL_sqrtf(grid[v].nx * grid[v].nx + grid[v].ny * grid[v].ny + grid[v].nz * grid[v].nz);
        normals = normals && SDL_fabsf(len - 1.0f) < 1e-4f && grid[v].ny > 0.0f && SDL_fabsf(grid[v].y) < 1.0f;
    }
    CHECK(normals);
    const Uint32 count = lab_mesh_refill_indices(ix);
    Uint16 highest = 0;
    for (Uint32 k = 0; k < count; k++) highest = ix[k] > highest ? ix[k] : highest;
    CHECK(count == LAB_MESH_REFILL_TRIANGLE_VERTICES && highest == LAB_MESH_REFILL_GRID - 1);
    CHECK(lab_mesh_refill_expand(grid, ix, count, plain) == count);

    /* The two kinds of room, refilled and drawn on a collecting pass. */
    static Depth3 collect;
    depth3_begin_collect(&collect, out, LAB_MESH_REFILL_TRIANGLE_VERTICES);
    Depth3Indices shared = { 0 };
    Depth3Mesh indexed = { 0 }, flat = { 0 };
    CHECK(depth3_indices_init(&shared, &collect, ix, count));
    CHECK(depth3_mesh_init_room_indexed(&indexed, &collect, LAB_MESH_REFILL_GRID, &shared));
    CHECK(depth3_mesh_init_room(&flat, &collect, LAB_MESH_REFILL_TRIANGLE_VERTICES));
    CHECK(depth3_mesh_refill(&indexed, &collect, grid, LAB_MESH_REFILL_GRID));
    CHECK(depth3_mesh_refill(&flat, &collect, plain, count));
    const Depth3Instance at = depth3_instance(vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f);
    for (int kind = 0; kind < 2; kind++) {
        CHECK(depth3_begin(&collect, NULL));
        depth3_mesh_draw(&collect, kind == 0 ? &indexed : &flat, &at);
        depth3_end(&collect, NULL, NULL);
        bool same = collect.count == count;
        for (Uint32 k = 0; same && k < count; k++) {
            same = SDL_fabsf(out[k].x - plain[k].x) < 1e-5f && SDL_fabsf(out[k].y - plain[k].y) < 1e-5f &&
                   SDL_fabsf(out[k].z - plain[k].z) < 1e-5f;
        }
        CHECK(same);
    }
    depth3_mesh_release(&indexed);
    depth3_mesh_release(&flat);
    depth3_indices_release(&shared);   /* after every mesh drawn through it */
    depth3_shutdown(&collect);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(mesh_refill, LabMeshRefill, "MESH REFILL", "A POOL OF MESHES REFILLED AS THEY RIPPLE. FIRE: SHARED INDICES OR PLAIN", "lit", lab_mesh_refill_check);
