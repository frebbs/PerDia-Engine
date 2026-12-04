/* =============================================================================
 * game/lab_habitat.c: the SPINNING HABITAT lab, a ring that turns for gravity
 *
 * What it shows: render3d/habitat3d.h. A short ring, 40 m from its axis to
 * the floor, turning once in 12.7 s (about one g at the floor), built of
 * deck tiles that close the ring (habitat3_units): floor strips in two
 * shades, walls on both sides, a pillar every few tiles and a lamp on the
 * wall. The walker moves on the FLAT deck (x along the ring, z across) and
 * only the drawing bends it (habitat3_point, habitat3_dir): ahead and
 * behind, the floor climbs up and over, and the sky turns with the ring.
 *   MOVE: walk (ahead, back, sideways) on the deck; x wraps round.
 *   LOOK: turn and nod.
 *   ALT:  the view from outside the ring and back to the deck (outside,
 *         the walker is a bright post on the floor, turning with the ring).
 * The HUD prints the ring's numbers: its gravity at the floor and up the
 * wall, the walker's deck x, the tiles and the turn.
 *
 * Seen through the labs' shared lit pass (game/labs_gpu.h); with no GPU only
 * the HUD is drawn.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update.
 *
 * Two parts:
 *   the RULES (start, update): the walker on the FLAT deck (x, z, the way
 *     it faces) and the ring's clock. Pure: no drawing, no curve, no clock
 *     but the LabTick's step. Walking is plain flat motion; x is wrapped
 *     with habitat3_wrap, so the walk goes round and round.
 *   the DRAW SIDE: every tile of the ring streamed each frame with
 *     depth3_polygon, its corners given on the flat deck and bent one by one
 *     with habitat3_point at the ring's turn, its normal turned with
 *     habitat3_dir; the camera is the walker's eye on the deck, bent the
 *     same way, or a fixed place outside the ring looking at its centre.
 *     Nothing of the lab's own on the GPU.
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
#include "render3d/depth3d_lights.h"
#include "render3d/habitat3d.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"

typedef struct LabHabitat {
    float x, prev_x;           /* the walker's deck x, metres along the ring (kept in 0 .. the circumference) */
    float z, prev_z;           /* and across it, metres from the middle */
    float yaw, prev_yaw;       /* the way the walker faces on the flat deck, radians (0: along +z) */
    float pitch, prev_pitch;   /* and how far it looks down (down > 0) */
    float time, prev_time;     /* seconds the ring has turned for (kept below one period) */
    bool  outside;             /* the view from outside the ring (ALT) */
    int   presses;             /* how many times ALT was pressed (the tests read it) */
} LabHabitat;

/* Starts the lab: on the deck at x 0, facing along the ring, the ring at turn 0. */
static void lab_habitat_start(LabHabitat *s, Uint64 seed);

/* One tick: MOVE walks on the flat deck, LOOK turns, ALT the view, the ring turns. */
static void lab_habitat_update(LabHabitat *s, const LabTick *t);

/* The ring through the labs' lit pass, bent and turned, then the HUD. */
static void lab_habitat_draw(const LabHabitat *s, Renderer *r, float alpha, float time);

/* Walks ahead along the ring, turning a little; ALT at 5 s and every 10 s after. */
static void lab_habitat_bot(const LabHabitat *s, Input *in, Uint64 tick);

static const float RADIUS       = 40.0f;   /* metres from the axis to the floor */
static const float SPIN_PERIOD  = 12.7f;   /* seconds a turn: rate^2 x 40 m is about 9.8 m/s^2 */
static const float TILE_LENGTH  = 4.0f;    /* metres a tile is meant to be along the ring (nudged to close it) */
static const float HALF_WIDTH   = 5.0f;    /* metres from the deck's middle to each wall */
static const float WALL_HEIGHT  = 3.5f;    /* metres */
static const float HULL_DEPTH   = 0.6f;    /* metres of floor under the deck: the ring's outside */
static const float WALL_THICK   = 0.3f;    /* metres between a wall's inner face and its outer one (never in one plane) */
static const float PILLAR_HALF  = 0.3f;    /* metres: half a pillar's side */
static const float PILLAR_IN    = 1.2f;    /* metres in from the wall */
static const int   PILLAR_EVERY = 5;       /* tiles between pillars (and lamps) */
static const float LAMP_REACH   = 14.0f;   /* metres each lamp lights */
static const float EYE_HEIGHT   = 1.7f;    /* metres above the deck */
static const float WALK_SPEED   = 4.0f;    /* metres a second with MOVE held */
static const float TURN_RATE    = 1.6f;    /* radians a second with LOOK held */
static const float PITCH_LIMIT  = 1.3f;    /* the nod is kept within this, up and down */
static const float START_YAW    = 1.5707964f;   /* facing +x: along the ring (pi / 2) */
static const float START_PITCH  = -0.12f;  /* looking a little up, at the floor climbing ahead */
static const float FOV_DEG      = 80.0f;   /* the view across */
static const Vec3  OUTSIDE_AT   = { 70.0f, 30.0f, -95.0f };   /* the outside view's eye, from the ring's centre */
static const float HUD_X        = 40.0f;
static const float HUD_Y        = 860.0f;  /* the first HUD line's top */
static const float HUD_SIZE     = 20.0f;
static const float HUD_STEP     = 34.0f;   /* between HUD lines */
static const float BOT_TURN     = 0.08f;   /* how hard the bot holds LOOK right */
static const Uint64 BOT_ALT     = 300;     /* the bot's first ALT tap (5 s) ... */
static const Uint64 BOT_EVERY   = 600;     /* ... and every 10 s after */

/* The ring: its centre straight above the floor at deck x 0, so that floor
 * point at turn 0 is the world's origin. */
static const Habitat3 HAB = { .radius = RADIUS, .spin_period = SPIN_PERIOD, .centre = { 0.0f, RADIUS, 0.0f } };

/* Colours: art direction, so they stay in code. */
static const Color FLOOR_A      = { 0.32f, 0.34f, 0.38f, 1.0f };
static const Color FLOOR_B      = { 0.22f, 0.24f, 0.28f, 1.0f };
static const Color WALL_COLOR   = { 0.55f, 0.52f, 0.46f, 1.0f };
static const Color HULL_COLOR   = { 0.40f, 0.42f, 0.46f, 1.0f };
static const Color PILLAR_COLOR = { 0.85f, 0.45f, 0.18f, 1.0f };
static const Color WALKER_COLOR = { 0.3f, 1.0f, 0.6f, 1.0f };
static const Color LAMP_COLOR   = { 1.4f, 1.2f, 0.9f, 1.0f };
static const Color HUD_TEXT     = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM      = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_habitat_start(LabHabitat *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->x = s->prev_x = 0.0f;
    s->z = s->prev_z = 0.0f;
    s->yaw = s->prev_yaw = START_YAW;
    s->pitch = s->prev_pitch = START_PITCH;
    s->time = s->prev_time = 0.0f;
    s->outside = false;
}

static void lab_habitat_update(LabHabitat *s, const LabTick *t)
{
    const Input *in = t->in;   /* read only: the lab never changes its input */
    s->prev_x = s->x;
    s->prev_z = s->z;
    s->prev_yaw = s->yaw;
    s->prev_pitch = s->pitch;
    s->prev_time = s->time;
    if (input_pressed(in, ACTION_ALT)) {
        s->outside = !s->outside;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->outside ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    s->yaw += in->axis[AXIS_LOOK_X] * TURN_RATE * t->dt;
    s->pitch = SDL_clamp(s->pitch + in->axis[AXIS_LOOK_Y] * TURN_RATE * t->dt, -PITCH_LIMIT, PITCH_LIMIT);
    /* Plain flat walking: the deck knows nothing of the curve. */
    const Basis3 flat = basis3_from_yaw_pitch_roll(s->yaw, 0.0f, 0.0f);
    const float ahead = -in->axis[AXIS_MOVE_Y] * WALK_SPEED * t->dt;   /* up (negative) is ahead */
    const float side = in->axis[AXIS_MOVE_X] * WALK_SPEED * t->dt;
    s->x += flat.forward.x * ahead + flat.right.x * side;
    s->z = SDL_clamp(s->z + flat.forward.z * ahead + flat.right.z * side, -HALF_WIDTH + 0.5f, HALF_WIDTH - 0.5f);
    const float wrapped = habitat3_wrap(&HAB, s->x);
    s->prev_x += wrapped - s->x;   /* both moved by the same lap: the step between them, which alpha reads, stays */
    s->x = wrapped;
    s->time += t->dt;
    if (s->time >= SPIN_PERIOD) {   /* both back by a period: the same turn */
        s->time -= SPIN_PERIOD;
        s->prev_time -= SPIN_PERIOD;
    }
}

/* ---- The draw side ---------------------------------------------------------- */

/* A flat quad on the deck: its four corners in order round its edge and its
 * normal, both on the flat deck, bent into the ring at 'turn'. The normal
 * is turned at the quad's middle x (a tile is short beside the radius). */
static void deck_quad(Depth3 *d, const Vec3 deck[4], Vec3 normal, Color albedo, float emissive, Depth3Pattern pattern,
                      float turn)
{
    Vec3 q[4];
    for (int k = 0; k < 4; k++) q[k] = habitat3_point(&HAB, deck[k], turn);
    const float mid_x = (deck[0].x + deck[2].x) * 0.5f;
    depth3_polygon(d, q, 4, habitat3_dir(&HAB, normal, mid_x, turn), albedo, emissive, pattern);
}

/* A box on the deck from 'lo' to 'hi' (deck corners), its four sides and its top. */
static void deck_box(Depth3 *d, Vec3 lo, Vec3 hi, Color albedo, float emissive, float turn)
{
    const Vec3 sides[5][4] = {
        { { lo.x, lo.y, lo.z }, { lo.x, hi.y, lo.z }, { hi.x, hi.y, lo.z }, { hi.x, lo.y, lo.z } },   /* -z */
        { { hi.x, lo.y, hi.z }, { hi.x, hi.y, hi.z }, { lo.x, hi.y, hi.z }, { lo.x, lo.y, hi.z } },   /* +z */
        { { lo.x, lo.y, hi.z }, { lo.x, hi.y, hi.z }, { lo.x, hi.y, lo.z }, { lo.x, lo.y, lo.z } },   /* -x */
        { { hi.x, lo.y, lo.z }, { hi.x, hi.y, lo.z }, { hi.x, hi.y, hi.z }, { hi.x, lo.y, hi.z } },   /* +x */
        { { lo.x, hi.y, lo.z }, { lo.x, hi.y, hi.z }, { hi.x, hi.y, hi.z }, { hi.x, hi.y, lo.z } },   /* top */
    };
    const Vec3 normals[5] = { { 0, 0, -1 }, { 0, 0, 1 }, { -1, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
    for (int f = 0; f < 5; f++) deck_quad(d, sides[f], normals[f], albedo, emissive, DEPTH3_PATTERN_PLAIN, turn);
}

/* One tile from deck x 'x0' to 'x1': the floor, the hull under it, both
 * walls inside and out, their tops; a pillar and a lamp on every PILLAR_EVERY-th. */
static void draw_tile(Depth3 *d, int k, float x0, float x1, float turn)
{
    const float w = HALF_WIDTH, h = WALL_HEIGHT, b = -HULL_DEPTH, o = HALF_WIDTH + WALL_THICK;
    const Vec3 floor[4] = { { x0, 0, -w }, { x0, 0, w }, { x1, 0, w }, { x1, 0, -w } };
    const Vec3 hull[4] = { { x1, b, -o }, { x1, b, o }, { x0, b, o }, { x0, b, -o } };
    const Vec3 wall_l_in[4] = { { x0, b, -w }, { x0, h, -w }, { x1, h, -w }, { x1, b, -w } };
    const Vec3 wall_l_out[4] = { { x1, b, -o }, { x1, h, -o }, { x0, h, -o }, { x0, b, -o } };
    const Vec3 wall_r_in[4] = { { x1, b, w }, { x1, h, w }, { x0, h, w }, { x0, b, w } };
    const Vec3 wall_r_out[4] = { { x0, b, o }, { x0, h, o }, { x1, h, o }, { x1, b, o } };
    const Vec3 top_l[4] = { { x0, h, -o }, { x0, h, -w }, { x1, h, -w }, { x1, h, -o } };
    const Vec3 top_r[4] = { { x0, h, w }, { x0, h, o }, { x1, h, o }, { x1, h, w } };
    deck_quad(d, floor, vec3(0, 1, 0), (k % 2) ? FLOOR_A : FLOOR_B, 0.0f, DEPTH3_PATTERN_GRATING, turn);
    deck_quad(d, hull, vec3(0, -1, 0), HULL_COLOR, 0.0f, DEPTH3_PATTERN_HULL, turn);
    deck_quad(d, wall_l_in, vec3(0, 0, 1), WALL_COLOR, 0.0f, DEPTH3_PATTERN_PANELS, turn);
    deck_quad(d, wall_l_out, vec3(0, 0, -1), HULL_COLOR, 0.0f, DEPTH3_PATTERN_HULL, turn);
    deck_quad(d, wall_r_in, vec3(0, 0, -1), WALL_COLOR, 0.0f, DEPTH3_PATTERN_PANELS, turn);
    deck_quad(d, wall_r_out, vec3(0, 0, 1), HULL_COLOR, 0.0f, DEPTH3_PATTERN_HULL, turn);
    deck_quad(d, top_l, vec3(0, 1, 0), HULL_COLOR, 0.0f, DEPTH3_PATTERN_PLAIN, turn);
    deck_quad(d, top_r, vec3(0, 1, 0), HULL_COLOR, 0.0f, DEPTH3_PATTERN_PLAIN, turn);
    if (k % PILLAR_EVERY != 0) return;
    const float mid = (x0 + x1) * 0.5f, p = PILLAR_HALF, zc = w - PILLAR_IN;
    deck_box(d, vec3(mid - p, 0.0f, zc - p), vec3(mid + p, h, zc + p), PILLAR_COLOR, 0.0f, turn);
    deck_box(d, vec3(mid - p, 0.0f, -zc - p), vec3(mid + p, h, -zc + p), PILLAR_COLOR, 0.0f, turn);
    const Vec3 lamp = habitat3_point(&HAB, vec3(mid, h - 0.4f, 0.0f), turn);
    depth3_add_light(d, &(Depth3Lamp){ .light = { lamp, LAMP_REACH, LAMP_COLOR } });
}

static float blend(float a, float b, float alpha)
{
    return a + (b - a) * alpha;
}

/* The camera: the walker's eye bent into the ring, or the place outside. */
static void place_camera(const LabHabitat *s, Depth3Scene *scene, float alpha, float turn)
{
    if (s->outside) {
        scene->eye = vec3_add(HAB.centre, OUTSIDE_AT);
        const Vec3 forward = vec3_normalise(vec3_sub(HAB.centre, scene->eye), vec3(0, 0, 1));
        const Vec3 right = vec3_normalise(vec3_cross(vec3(0, 1, 0), forward), vec3(1, 0, 0));
        scene->view = (Basis3){ .right = right, .up = vec3_cross(forward, right), .forward = forward };
        return;
    }
    /* The walker's view on the flat deck, then every axis turned with the ring at its x. */
    const float x = blend(s->prev_x, s->x, alpha);
    const Vec3 deck_eye = vec3(x, EYE_HEIGHT, blend(s->prev_z, s->z, alpha));
    const Basis3 flat = basis3_from_yaw_pitch_roll(blend(s->prev_yaw, s->yaw, alpha),
                                                   blend(s->prev_pitch, s->pitch, alpha), 0.0f);
    scene->eye = habitat3_point(&HAB, deck_eye, turn);
    scene->view.right = habitat3_dir(&HAB, flat.right, x, turn);
    scene->view.up = habitat3_dir(&HAB, flat.up, x, turn);
    scene->view.forward = habitat3_dir(&HAB, flat.forward, x, turn);
}

static void draw_world(const LabHabitat *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    const float turn = habitat3_turn(&HAB, blend(s->prev_time, s->time, alpha));
    float len = 0.0f;
    const int tiles = habitat3_units(&HAB, TILE_LENGTH, &len);
    for (int k = 0; k < tiles; k++) draw_tile(d, k, len * (float)k, len * (float)(k + 1), turn);
    if (s->outside) {   /* the walker, a bright post where it stands */
        const float x = blend(s->prev_x, s->x, alpha), z = blend(s->prev_z, s->z, alpha);
        deck_box(d, vec3(x - 0.3f, 0.0f, z - 0.3f), vec3(x + 0.3f, 1.8f, z + 0.3f), WALKER_COLOR, 1.5f, turn);
    }
    Depth3Scene scene;
    depth3_scene_default(&scene);
    place_camera(s, &scene, alpha, turn);
    scene.fov_x = FOV_DEG * SDL_PI_F / 180.0f;
    scene.time = time;
    scene.sky = DEPTH3_SKY_SPACE;
    scene.planet_radius = 0.0f;
    scene.fog_density = 0.0f;
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabHabitat *s, Renderer *r, bool drawn)
{
    char line[160];
    float len = 0.0f;
    const int tiles = habitat3_units(&HAB, TILE_LENGTH, &len);
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 4.6f,
                  (Color){ 0, 0, 0, 0.55f });
    SDL_snprintf(line, sizeof line, "RADIUS %.0f M - ONE TURN IN %.1f S - GRAVITY %.2f M/S2 AT THE FLOOR, %.2f AT THE WALL'S TOP",
                 (double)RADIUS, (double)SPIN_PERIOD, (double)habitat3_gravity(&HAB, 0.0f),
                 (double)habitat3_gravity(&HAB, WALL_HEIGHT));
    font_draw_text(r, drawn ? line : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN", vec2(HUD_X, HUD_Y), HUD_SIZE,
                   FONT_ALIGN_LEFT, HUD_TEXT);
    SDL_snprintf(line, sizeof line, "DECK X %.1f M OF %.1f - %d TILES OF %.2f M - TURNED %.0f DEG", (double)s->x,
                 (double)habitat3_circumference(&HAB), tiles, (double)len,
                 (double)(habitat3_turn(&HAB, s->time) * 180.0f / SDL_PI_F));
    font_draw_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, s->outside ? "OUTSIDE THE RING: THE WALKER IS THE GREEN POST, TURNING WITH IT"
                                 : "ON THE DECK: WALKING IS FLAT - ONLY THE PICTURE BENDS",
                   vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, "MOVE: WALK   LOOK: TURN   ALT: OUTSIDE / ON THE DECK",
                   vec2(HUD_X, HUD_Y + HUD_STEP * 3.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_habitat_draw(const LabHabitat *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_habitat_bot(const LabHabitat *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_MOVE_Y] = -1.0f;                                                  /* ahead, along the ring */
    in->axis[AXIS_LOOK_X] = BOT_TURN;                                               /* turning a little */
    in->down[ACTION_ALT] = tick >= BOT_ALT && (tick - BOT_ALT) % BOT_EVERY < 3;    /* a tap at 5 s, 15 s, ... */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(habitat, LabHabitat, "SPINNING HABITAT", "A TURNING RING: WALK A FLAT DECK - THE PICTURE BENDS. ALT: OUTSIDE", "lit", NULL);
