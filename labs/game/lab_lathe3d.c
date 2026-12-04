/* =============================================================================
 * game/lab_lathe3d.c: the LATHE 3D lab, hard-surface shapes from a few
 * numbers, in the lit 3D pass
 *
 * What it shows: render3d/lathe3d.h. Four shapes stand in a row on a floor
 * and turn slowly, each made from a handful of numbers:
 *   a TANK: a profile with domed ends turned round its axis (both ends on
 *     the axis, so it is closed), with two ribs (closed profiles: rings of
 *     square section) round it;
 *   a DOME: a quarter circle turned round, on a low base, with a row of
 *     lit and dark windows leaning with its surface (window3_row_draw);
 *   a RING: a closed profile of eight points, a hollow wheel;
 *   a PYLON: a beam swept up a curve, tapering (sweep3_draw), on a lathed
 *     foot.
 * FIRE steps the number of SEGMENTS round the axis (6, 12, 24, 48, 96, then
 * 6 again): the silhouettes go from faceted to smooth, and the HUD gives the
 * triangles that costs. ALT stops and starts the turning.
 *
 * Each shape is drawn ONCE into a collecting pass and kept as a retained
 * mesh (render3d/depth3d_mesh.h), the way a game uses these functions; a
 * change of segments refills the meshes (no allocation), and every frame
 * only places them (an instance each). Seen through the labs' shared lit
 * pass (game/labs_gpu.h); with no GPU only the HUD is drawn.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The meshes are the
 * draw side's (lab_lathe3d.c), never the state's: the state says only how
 * many segments, and the draw refills the meshes when that changes.
 *
 * Three parts:
 *   the RULES (start, update): the shapes' turn, the segment level (FIRE),
 *     frozen or not (ALT). Pure: no GPU, no clock of their own.
 *   the SHAPES (lab_lathe3d_shape): each shape's numbers handed to
 *     render3d/lathe3d.h, pure, so the tests check them.
 *   the DRAW SIDE: four retained meshes (file-scope statics: drawing state,
 *     never the lab's state), made the first time a frame has the labs' lit
 *     pass (game/labs_gpu.h) with ROOM for the finest level, and released by
 *     the labs' GPU shutdown hook through lab_gpu_on_release. When the
 *     segments differ from the ones the meshes hold, each shape is drawn
 *     into a COLLECTING pass round the origin and its vertices refill its
 *     mesh (depth3_mesh_refill: no allocation). Then every frame only
 *     places the four meshes.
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
#include "render3d/lathe3d.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"

enum {
    LAB_LATHE3D_SHAPES = 4,          /* tank, dome, ring, pylon */
    LAB_LATHE3D_LEVELS = 5,          /* the segment counts FIRE steps through */
    LAB_LATHE3D_MAX_VERTICES = 24576 /* room for any one shape at the finest level (three a triangle) */
};

typedef struct LabLathe3d {
    float yaw, prev_yaw;   /* the shapes' turn, radians (prev_: last tick's) */
    int   level;           /* which of the segment counts (0 .. LAB_LATHE3D_LEVELS - 1) */
    bool  frozen;          /* true: the shapes stand still (ALT) */
    int   presses;         /* how many times FIRE changed the level (the tests read it) */
} LabLathe3d;

/* Starts the lab: 24 segments, turning. */
static void lab_lathe3d_start(LabLathe3d *s, Uint64 seed);

/* One tick: the shapes turn, FIRE steps the segments, ALT freezes. */
static void lab_lathe3d_update(LabLathe3d *s, const LabTick *t);

/* Refills the meshes if the segments changed, draws the four shapes on a
 * floor through the labs' lit pass (nothing 3D without a GPU), then the HUD. */
static void lab_lathe3d_draw(const LabLathe3d *s, Renderer *r, float alpha, float time);

/* Taps FIRE every four seconds and ALT now and then. */
static void lab_lathe3d_bot(const LabLathe3d *s, Input *in, Uint64 tick);

/* ---- The shapes: pure, so the tests can check them ------------------------- */

/* The segments round the axis at the state's level. */
static int lab_lathe3d_segments(const LabLathe3d *s);

/* Draws shape 'shape' (0 .. LAB_LATHE3D_SHAPES - 1) round the origin, its
 * foot at y = 0, cut into 'segments' steps, into 'd' (BORROWED: a
 * collecting pass, begun). Returns the triangles drawn. */
static int lab_lathe3d_shape(Depth3 *d, int shape, int segments);

/* The lab's numbers: metres, seconds and radians. */
static const int   LEVELS[LAB_LATHE3D_LEVELS] = { 6, 12, 24, 48, 96 };   /* segments round the axis */
static const int   START_LEVEL = 2;           /* 24 */
static const float TURN_RATE   = 0.25f;       /* the shapes' turn, radians a second */
static const float SPACING     = 12.0f;       /* between the shapes' middles, along x */
static const float RING_HEIGHT = 5.1f;        /* the upright ring's middle above the floor */
static const float CAM_YAW     = 0.0f;        /* the camera looks north (+z) at the row */
static const float CAM_PITCH   = 0.28f;       /* and a little down */
static const float CAM_DIST    = 36.0f;       /* from the point it looks at */
static const float CAM_AIM_Y   = 4.0f;        /* that point's height */
static const float FLOOR_HALF  = 40.0f;
static const float SKY_HALF    = 1500.0f;     /* the sky box round the eye */
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 900.0f;      /* the first HUD line's top */
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;       /* between HUD lines */

/* Colours: art direction, so they stay in code. */
static const Paint HULL      = { { 0.62f, 0.60f, 0.56f, 1.0f }, 0.0f };   /* pale plating */
static const Paint HULL_DARK = { { 0.30f, 0.32f, 0.36f, 1.0f }, 0.0f };   /* ribs, the foot */
static const Paint HULL_BLUE = { { 0.30f, 0.50f, 0.70f, 1.0f }, 0.0f };   /* the ring */
static const Paint HULL_WARM = { { 0.75f, 0.45f, 0.25f, 1.0f }, 0.0f };   /* the pylon */
static const Color WINDOW_LIT  = { 1.0f, 0.84f, 0.6f, 1.0f };
static const Color WINDOW_DARK = { 0.05f, 0.06f, 0.08f, 1.0f };
static const Color FLOOR_COLOR = { 0.35f, 0.36f, 0.40f, 1.0f };
static const Color HUD_TEXT    = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM     = { 0.55f, 0.7f, 0.85f, 1.0f };

enum { SHAPE_TANK, SHAPE_DOME, SHAPE_RING, SHAPE_PYLON };
enum { DOME_STEPS = 8, PYLON_MAX_SAMPLES = 32 };
static const char *const SHAPE_NAMES[LAB_LATHE3D_SHAPES] = { "TANK", "DOME", "RING", "PYLON" };

/* ---- The rules ------------------------------------------------------------- */

static void wrap_turn(float *now, float *prev)
{
    const float turn = 2.0f * SDL_PI_F;
    if (*now > turn)  { *now -= turn; *prev -= turn; }
    if (*now < -turn) { *now += turn; *prev += turn; }
}

static void lab_lathe3d_start(LabLathe3d *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->level = START_LEVEL;
    s->yaw = s->prev_yaw = 0.4f;
}

static void lab_lathe3d_update(LabLathe3d *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    if (input_pressed(in, ACTION_FIRE)) {
        s->level = (s->level + 1) % LAB_LATHE3D_LEVELS;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->level, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->frozen = !s->frozen;
        lab_emit(t, EVT_LAB_PING, s->frozen ? 6 : 5, (float)GAME_WIDTH * 0.5f);
    }
    if (!s->frozen) s->yaw += TURN_RATE * t->dt;
    wrap_turn(&s->yaw, &s->prev_yaw);
}

static int lab_lathe3d_segments(const LabLathe3d *s)
{
    return LEVELS[SDL_clamp(s->level, 0, LAB_LATHE3D_LEVELS - 1)];
}

/* ---- The shapes ---------------------------------------------------------------- */

static float plain(void)
{
    return depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f);
}

/* A rib: a ring of square section round radius r at height y. A CLOSED
 * profile, walked with the solid on the right (lathe3d.h). */
static int rib(Depth3 *d, float r, float y, int segments)
{
    const Lathe3Point p[4] = { { r, y + 0.25f }, { r + 0.35f, y + 0.25f }, { r + 0.35f, y - 0.25f }, { r, y - 0.25f } };
    return lathe3_draw(d, p, 4, true, segments, HULL_DARK, plain());
}

/* A tank: down the outside from the top of its dome to the middle of its
 * flat foot. Both ends on the axis: the solid is closed. */
static int draw_tank(Depth3 *d, int segments)
{
    static const Lathe3Point TANK[] = {
        { 0, 9.0f }, { 1.6f, 8.7f }, { 2.7f, 8.0f }, { 3.4f, 7.0f }, { 3.6f, 6.0f },
        { 3.6f, 1.0f }, { 3.8f, 0.6f }, { 3.8f, 0.0f }, { 0, 0.0f },
    };
    int tris = lathe3_draw(d, TANK, (int)(sizeof TANK / sizeof TANK[0]), false, segments, HULL, plain());
    tris += rib(d, 3.6f, 5.0f, segments);
    tris += rib(d, 3.6f, 2.2f, segments);
    return tris;
}

/* A dome: a quarter circle on a low base, and a row of windows round it
 * leaning with its surface. The windows stand on the FACETS' middles (a
 * facet's middle is cos(pi / segments) of the circle's radius from the
 * axis), so with few segments they still sit on the hull. */
static int draw_dome(Depth3 *d, int segments)
{
    const float radius = 5.0f, base = 0.6f;
    Lathe3Point p[DOME_STEPS + 4];
    int n = 0;
    for (int k = 0; k <= DOME_STEPS; k++) {
        const float a = 0.5f * SDL_PI_F * (float)k / (float)DOME_STEPS;   /* from the top, down to the side */
        p[n++] = (Lathe3Point){ radius * SDL_sinf(a), base + radius * SDL_cosf(a) };
    }
    p[n++] = (Lathe3Point){ radius + 0.3f, base };
    p[n++] = (Lathe3Point){ radius + 0.3f, 0.0f };
    p[n++] = (Lathe3Point){ 0.0f, 0.0f };
    int tris = lathe3_draw(d, p, n, false, segments, HULL, plain());

    const float down = 1.2f;   /* where the row stands: this far down from the top, radians */
    const float facet = SDL_cosf(SDL_PI_F / (float)segments);
    const float r = radius * SDL_sinf(down) * facet;
    const Window3Row row = {
        .r = r, .y = base + radius * SDL_cosf(down), .lean = 0.5f * SDL_PI_F - down, .stand_off = 0.05f,
        .count = segments, .half_w = SDL_min(0.3f, SDL_PI_F * r / (float)segments * 0.5f), .half_h = 0.3f,
        .lit_share = 0.6f, .lit = WINDOW_LIT, .dark = WINDOW_DARK, .glow = 2.5f, .seed = 11,
    };
    tris += window3_row_draw(d, &row);
    return tris;
}

/* A ring: a closed profile of eight points round its section's middle
 * (radius 4, height 0); placed upright by its instance. */
static int draw_ring(Depth3 *d, int segments)
{
    static const Lathe3Point RING[] = {
        { 3.4f, 0.5f }, { 4.4f, 0.5f }, { 4.7f, 0.3f }, { 4.8f, 0.0f }, { 4.7f, -0.3f }, { 4.4f, -0.5f },
        { 3.4f, -0.5f }, { 3.3f, 0.0f },
    };
    return lathe3_draw(d, RING, (int)(sizeof RING / sizeof RING[0]), true, segments, HULL_BLUE, plain());
}

/* A pylon: a beam swept up a curve, tapering, its samples a quarter of the
 * segments (at least 3), on a lathed foot. */
static int draw_pylon(Depth3 *d, int segments)
{
    static const Lathe3Point FOOT[] = { { 0, 0.6f }, { 1.4f, 0.6f }, { 1.9f, 0.0f }, { 0, 0.0f } };
    int tris = lathe3_draw(d, FOOT, (int)(sizeof FOOT / sizeof FOOT[0]), false, segments, HULL_DARK, plain());
    const int n = SDL_clamp(segments / 4 + 2, 3, PYLON_MAX_SAMPLES);
    Vec3 path[PYLON_MAX_SAMPLES];
    float hw[PYLON_MAX_SAMPLES], hh[PYLON_MAX_SAMPLES];
    for (int i = 0; i < n; i++) {
        const float t = (float)i / (float)(n - 1);
        path[i] = vec3(2.5f * SDL_sinf(1.4f * t) - 0.8f * t, 0.5f + 9.5f * t, 0.0f);   /* up, leaning out and back */
        hw[i] = 0.8f - 0.5f * t;
        hh[i] = 0.6f - 0.35f * t;
    }
    tris += sweep3_draw(d, path, hw, hh, n, vec3(0.0f, 0.0f, 1.0f), HULL_WARM, plain());
    return tris;
}

static int lab_lathe3d_shape(Depth3 *d, int shape, int segments)
{
    switch (shape) {
    case SHAPE_TANK:  return draw_tank(d, segments);
    case SHAPE_DOME:  return draw_dome(d, segments);
    case SHAPE_RING:  return draw_ring(d, segments);
    case SHAPE_PYLON: return draw_pylon(d, segments);
    default:          return 0;
    }
}

/* ---- The draw side: the meshes on the GPU ----------------------------------- */

/* Made by make_meshes on the labs' pass, released by release_meshes. Static:
 * they live for the run (the vertex array is too big for the stack). */
static Depth3Mesh   g_meshes[LAB_LATHE3D_SHAPES];
static int          g_tris[LAB_LATHE3D_SHAPES];   /* the triangles each mesh holds */
static int          g_held;                       /* the segments the meshes hold (0: none yet) */
static bool         g_made;
static Depth3Vertex g_verts[LAB_LATHE3D_MAX_VERTICES];
static Depth3       g_collect;                    /* the collecting pass the shapes are drawn into */

/* Draws shape 'shape' at 'segments' into g_verts. Returns its vertex count,
 * 0 when it did not fit (then nothing is refilled). */
static Uint32 build(int shape, int segments, int *tris)
{
    depth3_begin_collect(&g_collect, g_verts, LAB_LATHE3D_MAX_VERTICES);
    (void)depth3_begin(&g_collect, NULL);
    *tris = lab_lathe3d_shape(&g_collect, shape, segments);
    depth3_end(&g_collect, NULL, NULL);
    return g_collect.dropped == 0 ? g_collect.count : 0;
}

/* The GPU release (lab_gpu_on_release): the meshes, then everything
 * forgotten so a new pass makes them again. */
static void release_meshes(void)
{
    for (int i = 0; i < LAB_LATHE3D_SHAPES; i++) depth3_mesh_release(&g_meshes[i]);
    g_held = 0;
    g_made = false;
}

/* Makes the meshes on pass 'd' (BORROWED for the call), each with room for
 * its shape at the finest level. A failure is logged by the engine and
 * leaves that mesh zeroed: it is skipped. */
static void make_meshes(Depth3 *d)
{
    g_made = true;
    for (int i = 0; i < LAB_LATHE3D_SHAPES; i++) {
        int tris = 0;
        const Uint32 room = build(i, LEVELS[LAB_LATHE3D_LEVELS - 1], &tris);
        if (room > 0) (void)depth3_mesh_init_room(&g_meshes[i], d, room);
    }
    (void)lab_gpu_on_release(release_meshes);
}

/* Refills every mesh when the state's segments are not the ones they hold. */
static void refill_meshes(const LabLathe3d *s, Depth3 *d)
{
    const int segments = lab_lathe3d_segments(s);
    if (segments == g_held) return;
    for (int i = 0; i < LAB_LATHE3D_SHAPES; i++) {
        int tris = 0;
        const Uint32 count = build(i, segments, &tris);
        g_tris[i] = 0;
        if (g_meshes[i].capacity == 0 || count == 0) continue;   /* never made, or did not fit */
        if (depth3_mesh_refill(&g_meshes[i], d, g_verts, count)) g_tris[i] = tris;
    }
    g_held = segments;
}

/* A box far round the eye, every face the sky pattern (as lab_mesh_refill). */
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

/* Shape i's instance: in a row along x, turned 'yaw' about y. The ring is
 * stood upright: its own y axis (the lathe's) goes to the world's level
 * "ahead", its x stays level and its z points down, so it turns like a
 * wheel on a turntable (the three axes still a right-handed turn). */
static Depth3Instance place(int i, float yaw)
{
    const Vec3 at = vec3(((float)i - 1.5f) * SPACING, 0.0f, 0.0f);
    if (i != SHAPE_RING) return depth3_instance(at, yaw, 1.0f);
    const float sn = SDL_sinf(yaw), cs = SDL_cosf(yaw);
    const Depth3Instance up = {
        vec3(at.x, RING_HEIGHT, at.z), vec3(cs, 0.0f, -sn), vec3(sn, 0.0f, cs), vec3(0.0f, -1.0f, 0.0f), { 1, 1, 1, 1 }, 1.0f,
    };
    return up;
}

/* The 3D half: the meshes refilled if need be, placed, and drawn through the labs' pass. */
static void draw_shapes(const LabLathe3d *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!g_made) make_meshes(d);
    refill_meshes(s, d);
    if (!depth3_begin(d, r)) return;

    const Basis3 view = basis3_from_yaw_pitch_roll(CAM_YAW, CAM_PITCH, 0.0f);
    const Vec3 eye = vec3_sub(vec3(0.0f, CAM_AIM_Y, 0.0f), vec3_scale(view.forward, CAM_DIST));
    draw_sky(d, eye);
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    for (int i = 0; i < LAB_LATHE3D_SHAPES; i++) {
        const Depth3Instance at = place(i, yaw);
        depth3_mesh_draw(d, &g_meshes[i], &at);   /* a mesh never filled is refused, counted */
    }
    depth3_end_casters(d);   /* the floor only receives shadows */
    const Vec3 floor[4] = {
        { -FLOOR_HALF, 0.0f, -FLOOR_HALF }, { FLOOR_HALF, 0.0f, -FLOOR_HALF },
        { FLOOR_HALF, 0.0f, FLOOR_HALF }, { -FLOOR_HALF, 0.0f, FLOOR_HALF },
    };
    depth3_polygon(d, floor, 4, vec3(0.0f, 1.0f, 0.0f), FLOOR_COLOR, 0.0f, DEPTH3_PATTERN_GRATING);

    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = eye;
    scene.view = view;
    scene.time = time;
    scene.fog_density = 0.004f;
    depth3_end(d, r, &scene);
}

/* The HUD: the segments and what each shape costs at them. */
static void draw_hud(const LabLathe3d *s, Renderer *r, bool drawn)
{
    char line[160];   /* snprintf never writes past 'sizeof line' bytes */
    float y = HUD_Y;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 3.6f, (Color){ 0, 0, 0, 0.55f });
    if (drawn && g_held == lab_lathe3d_segments(s)) {
        snprintf(line, sizeof line, "%d SEGMENTS   %s %d   %s %d   %s %d   %s %d TRIANGLES", g_held, SHAPE_NAMES[0], g_tris[0],
                 SHAPE_NAMES[1], g_tris[1], SHAPE_NAMES[2], g_tris[2], SHAPE_NAMES[3], g_tris[3]);
    } else if (drawn) {
        snprintf(line, sizeof line, "%d SEGMENTS", lab_lathe3d_segments(s));
    } else {
        snprintf(line, sizeof line, "%d SEGMENTS   NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN", lab_lathe3d_segments(s));
    }
    font_draw_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    y += HUD_STEP;
    font_draw_text(r, "A PROFILE TURNED ROUND AN AXIS - A BEAM SWEPT ALONG A PATH - A ROW OF WINDOWS",
                   vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    y += HUD_STEP;
    font_draw_text(r, s->frozen ? "FIRE: SEGMENTS   ALT: TURN AGAIN" : "FIRE: SEGMENTS   ALT: STOP TURNING",
                   vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_lathe3d_draw(const LabLathe3d *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_shapes(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_lathe3d_bot(const LabLathe3d *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick % 240) >= 180 && (tick % 240) < 183;   /* a tap at 3 s, then every 4 s */
    const Uint64 minute = tick % 1800;
    in->down[ACTION_ALT] = (minute >= 1200 && minute < 1203) || (minute >= 1440 && minute < 1443);   /* still from 20 s to 24 s */
}

static void lab_lathe3d_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("lathe3d"), 1, LAB_TEST_TICKS);
    const LabLathe3d *s = LAB_AS(LabLathe3d, &run.state);
    /* FIRE at tick 180 of every 240: twice in ten seconds, from 24 to 96. */
    CHECK(s->presses == 2 && lab_lathe3d_segments(s) == 96 && !s->frozen && s->yaw != s->prev_yaw);
    static Depth3Vertex verts[LAB_LATHE3D_MAX_VERTICES];
    static Depth3 collect;
    for (int shape = 0; shape < LAB_LATHE3D_SHAPES; shape++) {
        int before = 0;
        for (int segments = 6; segments <= 96; segments *= 2) {
            depth3_begin_collect(&collect, verts, LAB_LATHE3D_MAX_VERTICES);
            CHECK(depth3_begin(&collect, NULL));
            const int tris = lab_lathe3d_shape(&collect, shape, segments);
            depth3_end(&collect, NULL, NULL);
            CHECK(tris > before && collect.dropped == 0 && collect.count == (Uint32)tris * 3);
            before = tris;
        }
    }
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(lathe3d, LabLathe3d, "LATHE 3D", "A TANK - A DOME - A RING - A PYLON FROM A FEW NUMBERS. FIRE: SEGMENTS", "lit", lab_lathe3d_check);
