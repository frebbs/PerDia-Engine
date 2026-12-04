/* =============================================================================
 * game/lab_anchored.c: the ANCHORED lab, patterns that ride with a mesh
 *
 * What it shows: depth3_mesh_set_anchored (render3d/depth3d_mesh.h). Two
 * identical panelled boxes stand side by side on a floor, both drifting
 * and turning slowly. They are two retained meshes made from the SAME
 * vertices; one is anchored. The PLAIN one's panels are placed by the world
 * position, so as the box moves and turns its panel seams swim across its
 * faces; the ANCHORED one's are placed in the mesh's own space, so its
 * seams stay where they are on the box, wherever it goes. FIRE swaps which
 * side is which; the HUD says which is which.
 *
 * Seen through the labs' shared lit pass (game/labs_gpu.h); with no GPU only
 * the HUD is drawn.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The meshes are the
 * draw side's (lab_anchored.c), never the state's.
 *
 * Two parts:
 *   the RULES (start, update): a clock the boxes' motion is worked out from,
 *     and which side the anchored box is on (FIRE). Pure: no GPU, no clock
 *     of their own.
 *   the DRAW SIDE: two retained meshes (file-scope statics: drawing state,
 *     never the lab's state) made the first time a frame has the labs' lit
 *     pass (game/labs_gpu.h), both from ONE box drawn into a collecting pass
 *     round the origin; the second is anchored (depth3_mesh_set_anchored).
 *     They are released by the labs' GPU shutdown hook through
 *     lab_gpu_on_release. Every frame only places the two meshes: the same
 *     drift and turn for both, each round its own side of the floor.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_mesh.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"

typedef struct LabAnchored {
    float clock, prev_clock;   /* seconds of motion (prev_: last tick's): the boxes' places come from it */
    bool  swapped;             /* false: the plain box on the left, the anchored one on the right (FIRE) */
    int   presses;             /* how many times FIRE swapped them (the tests read it) */
} LabAnchored;

/* Starts the lab: the plain box on the left, the clock at 0. */
static void lab_anchored_start(LabAnchored *s, Uint64 seed);

/* One tick: the clock runs on, FIRE swaps the two boxes' sides. */
static void lab_anchored_update(LabAnchored *s, const LabTick *t);

/* The two boxes on a floor through the labs' lit pass (nothing 3D without a GPU), then the HUD. */
static void lab_anchored_draw(const LabAnchored *s, Renderer *r, float alpha, float time);

/* Taps FIRE every ten seconds, from the ninth. */
static void lab_anchored_bot(const LabAnchored *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const float SIDE_X      = 5.5f;        /* each box's home, left and right of the middle */
static const float DRIFT_X     = 1.5f;        /* how far a box drifts across ... */
static const float DRIFT_Z     = 2.5f;        /* ... and to and fro */
static const float DRIFT_RATE  = 0.35f;       /* radians of the drift's wave a second */
static const float TURN_RATE   = 0.3f;        /* the boxes' turn, radians a second */
static const float BOX_HALF_W  = 2.5f;        /* half the box's width and depth */
static const float BOX_HEIGHT  = 4.0f;
static const float CAM_PITCH   = 0.32f;       /* the camera looks north (+z), a little down */
static const float CAM_DIST    = 17.0f;       /* from the point it looks at */
static const float CAM_AIM_Y   = 2.0f;        /* that point's height */
static const float FLOOR_HALF  = 40.0f;
static const float SKY_HALF    = 1500.0f;     /* the sky box round the eye */
static const float LABEL_Y     = 150.0f;      /* the two labels' top, over the boxes */
static const float LABEL_STEP  = 40.0f;       /* to the second line of a label */
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 960.0f;      /* the first HUD line's top */
static const float HUD_SIZE    = 20.0f;
static const float LABEL_SIZE  = 26.0f;
static const float HUD_STEP    = 34.0f;       /* between HUD lines */
static const Uint64 BOT_EVERY  = 600;         /* ticks between the bot's FIRE taps (10 s) */
static const Uint64 BOT_AT     = 540;         /* the first at 9 s: after the snapshots at 2 s and 6 s */

/* Colours: art direction, so they stay in code. */
static const Color BOX_COLOR   = { 0.62f, 0.64f, 0.68f, 1.0f };   /* pale plating */
static const Color FLOOR_COLOR = { 0.30f, 0.31f, 0.34f, 1.0f };
static const Color HUD_TEXT    = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM     = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color PLAIN_TEXT  = { 1.0f, 0.62f, 0.4f, 1.0f };
static const Color ANCHOR_TEXT = { 0.5f, 1.0f, 0.6f, 1.0f };

enum { BOX_VERTICES = 36 };   /* six faces of two triangles */

/* ---- The rules ------------------------------------------------------------- */

static void lab_anchored_start(LabAnchored *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->clock = s->prev_clock = 0.0f;
    s->swapped = false;
}

static void lab_anchored_update(LabAnchored *s, const LabTick *t)
{
    s->prev_clock = s->clock;
    s->clock += t->dt;
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->swapped = !s->swapped;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->swapped ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The draw side: the meshes on the GPU ----------------------------------- */

static Depth3Mesh   g_plain;      /* patterns placed by the world, as every mesh is made */
static Depth3Mesh   g_anchored;   /* the same vertices, anchored */
static bool         g_made;
static Depth3Vertex g_verts[BOX_VERTICES];
static Depth3       g_collect;    /* the collecting pass the box is drawn into */

/* The box round its own origin, its foot at y = 0: six panelled faces. */
static void draw_box(Depth3 *d)
{
    const float w = BOX_HALF_W, h = BOX_HEIGHT;
    for (int axis = 0; axis < 3; axis++) {
        for (int k = -1; k <= 1; k += 2) {
            Vec3 pts[4];
            for (int c = 0; c < 4; c++) {
                const float u = (c == 1 || c == 2) ? 1.0f : -1.0f, v = c >= 2 ? 1.0f : -1.0f, s = (float)k;
                /* Each face's corners in order round its edge (either way: the pass culls nothing). */
                const Vec3 unit = axis == 0 ? vec3(s, u, v) : axis == 1 ? vec3(u, s, v) : vec3(u, v, s);
                pts[c] = vec3(unit.x * w, (unit.y + 1.0f) * 0.5f * h, unit.z * w);
            }
            const Vec3 n = axis == 0 ? vec3((float)k, 0, 0) : axis == 1 ? vec3(0, (float)k, 0) : vec3(0, 0, (float)k);
            depth3_polygon(d, pts, 4, n, BOX_COLOR, 0.0f, DEPTH3_PATTERN_PANELS);
        }
    }
}

/* The GPU release (lab_gpu_on_release): both meshes, and forgotten. */
static void release_meshes(void)
{
    depth3_mesh_release(&g_plain);
    depth3_mesh_release(&g_anchored);
    g_made = false;
}

/* Makes both meshes on pass 'd' (BORROWED for the call) from one box. A
 * failure is logged by the engine and leaves that mesh zeroed: it is refused
 * when drawn (counted), and the lab still runs. */
static void make_meshes(Depth3 *d)
{
    g_made = true;
    depth3_begin_collect(&g_collect, g_verts, BOX_VERTICES);
    (void)depth3_begin(&g_collect, NULL);
    draw_box(&g_collect);
    depth3_end(&g_collect, NULL, NULL);
    if (g_collect.count == BOX_VERTICES) {
        (void)depth3_mesh_init(&g_plain, d, g_verts, BOX_VERTICES);
        (void)depth3_mesh_init(&g_anchored, d, g_verts, BOX_VERTICES);
        depth3_mesh_set_anchored(&g_anchored, true);   /* the one line this lab is about */
    }
    (void)lab_gpu_on_release(release_meshes);
}

/* A box far round the eye, every face the sky pattern (as lab_lathe3d). */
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

/* A box's instance at 'clock' seconds round its home at x = 'home': the
 * same drift and turn for both sides, so only the anchoring differs. */
static Depth3Instance place(float home, float clock)
{
    const float a = clock * DRIFT_RATE;
    const Vec3 at = vec3(home + DRIFT_X * SDL_sinf(a), 0.02f, DRIFT_Z * SDL_sinf(a * 0.7f + 1.0f));
    return depth3_instance(at, clock * TURN_RATE, 1.0f);
}

/* The 3D half: both boxes placed and drawn through the labs' pass. */
static void draw_boxes(const LabAnchored *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!g_made) make_meshes(d);
    if (!depth3_begin(d, r)) return;

    const Basis3 view = basis3_from_yaw_pitch_roll(0.0f, CAM_PITCH, 0.0f);
    const Vec3 eye = vec3_sub(vec3(0.0f, CAM_AIM_Y, 0.0f), vec3_scale(view.forward, CAM_DIST));
    draw_sky(d, eye);
    const float clock = s->prev_clock + (s->clock - s->prev_clock) * alpha;
    const Depth3Instance left = place(-SIDE_X, clock), right = place(SIDE_X, clock);
    depth3_mesh_draw(d, s->swapped ? &g_anchored : &g_plain, &left);
    depth3_mesh_draw(d, s->swapped ? &g_plain : &g_anchored, &right);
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

/* The HUD: a label over each side, and what to look for. */
static void draw_hud(const LabAnchored *s, Renderer *r, bool drawn)
{
    for (int side = 0; side < 2; side++) {
        const bool anchored = (side == 1) != s->swapped;   /* the right one unless swapped */
        const float x = (float)GAME_WIDTH * (side == 0 ? 0.3f : 0.7f);
        const Color c = anchored ? ANCHOR_TEXT : PLAIN_TEXT;
        font_draw_text(r, anchored ? "ANCHORED" : "PLAIN", vec2(x, LABEL_Y), LABEL_SIZE, FONT_ALIGN_CENTER, c);
        font_draw_text(r, anchored ? "PLACED ON THE MESH" : "PLACED BY THE WORLD", vec2(x, LABEL_Y + LABEL_STEP), HUD_SIZE,
                       FONT_ALIGN_CENTER, c);
    }
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.8f), (float)GAME_WIDTH, HUD_STEP * 2.6f, (Color){ 0, 0, 0, 0.55f });
    font_draw_text(r, drawn ? "ONE BOX, TWO MESHES, ONE MOTION: PLAIN PANELS SWIM - ANCHORED PANELS RIDE WITH THE BOX"
                            : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN",
                   vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "FIRE: SWAP THE SIDES", vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_anchored_draw(const LabAnchored *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_boxes(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_anchored_bot(const LabAnchored *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 at = tick % BOT_EVERY;
    in->down[ACTION_FIRE] = at >= BOT_AT && at < BOT_AT + 3;   /* a tap at 9 s, then every 10 s */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(anchored, LabAnchored, "ANCHORED", "PATTERNS ON A MOVING MESH: PLACED BY THE WORLD OR ANCHORED. FIRE: SWAP", "lit", NULL);
