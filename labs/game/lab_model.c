/* =============================================================================
 * game/lab_model.c: the MODEL lab, a textured model beside a plain mesh
 *
 * The lab of render3d/depth3d_model.h. Two balls of the SAME few triangles
 * turn side by side under the sun and a lamp that circles them: the left
 * one is a MODEL, its colour, relief, roughness, glow and occlusion read
 * from three pictures baked here from a few lines of arithmetic (glazed
 * tiles with rounded edges in matt grout, a glowing band); the right one is a plain retained MESH, one colour a
 * vertex. FIRE turns the model's relief (its normal picture) off and on;
 * ALT stops and starts the turning; MOVE or LOOK turns the camera.
 *
 * The state is plain numbers; the model, the material and the mesh are
 * drawing state (statics of lab_model.c, made on the labs' shared pass).
 * The ball's geometry and the pictures' bytes are pure functions, so the
 * tests check them with no GPU.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/depth3d_model.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d_lights.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"

enum {
    LAB_MODEL_AROUND = 32,   /* the ball's segments round its axis */
    LAB_MODEL_DOWN = 16,     /* ... and from pole to pole */
    LAB_MODEL_VERTICES = (LAB_MODEL_AROUND + 1) * (LAB_MODEL_DOWN + 1),   /* a seam of doubled vertices: 561 */
    LAB_MODEL_INDICES = LAB_MODEL_AROUND * LAB_MODEL_DOWN * 6,            /* two triangles a cell: 3072 */
    LAB_MODEL_PICTURE = 512, /* the baked pictures' texels a side */
};

typedef struct LabModel {
    float yaw, prev_yaw;        /* the camera's turn round the balls, radians (prev_: last tick's) */
    float spin, prev_spin;      /* the balls' own turn */
    bool  flat;                 /* true: the model's relief is off (FIRE) */
    bool  still;                /* true: the balls do not turn (ALT) */
    int   switches;             /* how many times FIRE switched the relief (the tests read it) */
} LabModel;

/* Starts the lab: relief on, the balls turning. */
static void lab_model_start(LabModel *s, Uint64 seed);

/* One tick: the camera and the balls turn, FIRE switches the relief, ALT the turning. */
static void lab_model_update(LabModel *s, const LabTick *t);

/* The two balls through the labs' lit pass (nothing 3D without a GPU), then the HUD. */
static void lab_model_draw(const LabModel *s, Renderer *r, float alpha, float time);

/* Turns the camera one way and the other, taps FIRE now and then. */
static void lab_model_bot(const LabModel *s, Input *in, Uint64 tick);

/* ---- The geometry and the pictures: pure, so the tests can check them ------ */

/* Writes a ball of radius 1 round the origin: LAB_MODEL_VERTICES vertices
 * into 'vertices' (u round the axis, v from the top pole down; tangents
 * not yet filled: depth3_model_tangents does that) and LAB_MODEL_INDICES
 * vertex numbers into 'indices'. */
static void lab_model_ball(Depth3ModelVertex *vertices, Uint32 *indices);

/* Bakes the three pictures (each LAB_MODEL_PICTURE x LAB_MODEL_PICTURE x 4
 * bytes): 'colour' the tiles' base colour, 'finish' their rounded edges as a
 * lean and their roughness (smooth glaze, rough grout), 'light' a glowing
 * band round the middle and the grout's occlusion. */
static void lab_model_bake(Uint8 *colour, Uint8 *finish, Uint8 *light);

/* The lab's numbers: metres, seconds and radians. */
static const float BALL_APART   = 1.3f;     /* each ball's middle from the centre line */
static const float BALL_HEIGHT  = 1.2f;     /* their middles above the floor */
static const float SPIN_RATE    = 0.35f;    /* the balls' turn, radians a second */
static const float TURN_RATE    = 1.2f;     /* the camera's turn at a full push */
static const float EYE_DIST     = 5.2f;     /* the camera's distance from the centre */
static const float EYE_PITCH    = 0.22f;    /* how far it looks down */
static const float LAMP_RADIUS  = 2.6f;     /* the lamp's circle round the centre */
static const float LAMP_RATE    = 0.9f;     /* its radians a second */
static const float LAMP_REACH   = 7.0f;
static const float FLOOR_HALF   = 9.0f;
static const float SKY_HALF     = 800.0f;
static const float TILES_AROUND = 12.0f;    /* tiles across the picture */
static const float TILES_DOWN   = 6.0f;     /* ... and down it */
static const float EDGE         = 0.14f;    /* a tile's rounded edge, as a share of the tile */
static const float EDGE_LEAN    = 0.75f;    /* the normal's lean at the very edge */
static const float BAND_LOW     = 0.47f;    /* the glowing band: v from here ... */
static const float BAND_HIGH    = 0.53f;    /* ... to here */
static const float GLAZE        = 0.22f;    /* the tiles' roughness: a glaze's tight highlight */
static const float GROUT_ROUGH  = 0.9f;     /* the grout's: matt */
static const float GROUT_SHADE  = 0.45f;    /* how much of the light from all round reaches down into the grout */
static const float ROUGHNESS    = 1.0f;     /* the material's roughness number: the picture's as it is */
static const float HUD_X        = 40.0f;
static const float HUD_Y        = 930.0f;
static const float HUD_SIZE     = 20.0f;
static const float HUD_STEP     = 34.0f;

/* Colours: art direction, so they stay in code. */
static const Color TILE_A     = { 0.78f, 0.42f, 0.30f, 1.0f };
static const Color TILE_B     = { 0.30f, 0.52f, 0.62f, 1.0f };
static const Color GROUT      = { 0.16f, 0.15f, 0.14f, 1.0f };
static const Color BAND       = { 0.25f, 0.95f, 0.85f, 1.0f };
static const Color MESH_COLOR = { 0.54f, 0.47f, 0.46f, 1.0f };   /* about the tiles' average */
static const Color FLOOR      = { 0.33f, 0.34f, 0.38f, 1.0f };
static const Color LAMP_COLOR = { 2.6f, 2.2f, 1.6f, 1.0f };
static const Color HUD_TEXT   = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };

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

static void lab_model_start(LabModel *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->yaw = s->prev_yaw = 0.0f;
}

static void lab_model_update(LabModel *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    s->prev_spin = s->spin;
    s->yaw += (in->axis[AXIS_LOOK_X] + in->move_x) * TURN_RATE * t->dt;
    if (!s->still) s->spin += SPIN_RATE * t->dt;
    wrap_turn(&s->yaw, &s->prev_yaw);
    wrap_turn(&s->spin, &s->prev_spin);
    if (input_pressed(in, ACTION_FIRE)) {
        s->flat = !s->flat;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->flat ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->still = !s->still;
        lab_emit(t, EVT_LAB_PING, s->still ? 3 : 2, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The geometry and the pictures ------------------------------------------- */

static void lab_model_ball(Depth3ModelVertex *vertices, Uint32 *indices)
{
    const int around = LAB_MODEL_AROUND, down = LAB_MODEL_DOWN, w = around + 1;   /* w: vertices along a ring */
    Uint32 k = 0;
    for (int row = 0; row <= down; row++) {
        for (int col = 0; col <= around; col++) {
            const float u = (float)col / (float)around, v = (float)row / (float)down;
            const float lon = u * 2.0f * SDL_PI_F, lat = v * SDL_PI_F;   /* lat: 0 at the top pole */
            const Vec3 p = vec3(SDL_sinf(lat) * SDL_sinf(lon), SDL_cosf(lat), SDL_sinf(lat) * SDL_cosf(lon));
            Depth3ModelVertex out;
            SDL_memset(&out, 0, sizeof out);   /* the tangent zeroed: depth3_model_tangents fills it */
            out.x = p.x; out.y = p.y; out.z = p.z;
            out.nx = p.x; out.ny = p.y; out.nz = p.z;   /* a unit ball: the normal is the point */
            out.u = u; out.v = v;
            vertices[k++] = out;
        }
    }
    k = 0;
    for (int row = 0; row < down; row++) {
        for (int col = 0; col < around; col++) {
            const Uint32 a = (Uint32)(row * w + col), b = a + 1u, c = a + (Uint32)w, d = c + 1u;
            indices[k++] = a; indices[k++] = c; indices[k++] = b;
            indices[k++] = b; indices[k++] = c; indices[k++] = d;
        }
    }
}

static Uint8 to_byte(float v)
{
    return (Uint8)(SDL_clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

/* How far a tile's surface leans at 'f' (0..1 across the tile): none in
 * its flat middle, down towards the grout within EDGE of either side. */
static float edge_lean(float f)
{
    if (f < EDGE) return -(1.0f - f / EDGE) * EDGE_LEAN;          /* the near edge: leaning back */
    if (f > 1.0f - EDGE) return (1.0f - (1.0f - f) / EDGE) * EDGE_LEAN;   /* the far edge: leaning on */
    return 0.0f;
}

static void lab_model_bake(Uint8 *colour, Uint8 *finish, Uint8 *light)
{
    const int size = LAB_MODEL_PICTURE;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            const float u = ((float)x + 0.5f) / (float)size, v = ((float)y + 0.5f) / (float)size;
            const float tu = u * TILES_AROUND, tv = v * TILES_DOWN;
            const int cu = (int)tu, cv = (int)tv;   /* which tile */
            const float fu = tu - (float)cu, fv = tv - (float)cv;   /* where in it, 0..1 */
            const float lean_u = edge_lean(fu), lean_v = edge_lean(fv);
            const bool grout = fu < 0.03f || fu > 0.97f || fv < 0.03f || fv > 0.97f;
            const bool band = v > BAND_LOW && v < BAND_HIGH;
            const Color tile = (cu + cv) % 2 == 0 ? TILE_A : TILE_B;
            const Color c = band ? BAND : grout ? GROUT : tile;
            const size_t at = ((size_t)y * (size_t)size + (size_t)x) * 4u;
            Uint8 *px = &colour[at];
            px[0] = to_byte(c.r); px[1] = to_byte(c.g); px[2] = to_byte(c.b); px[3] = 255;
            Uint8 *fn = &finish[at];
            fn[0] = depth3_model_lean_byte(band ? 0.0f : lean_u);
            fn[1] = depth3_model_lean_byte(band ? 0.0f : lean_v);
            fn[2] = to_byte(grout || band ? GROUT_ROUGH : GLAZE);   /* glazed tiles shine; the grout is matt */
            fn[3] = 0;                                              /* no metal */
            Uint8 *lt = &light[at];
            lt[0] = band ? to_byte(BAND.r) : 0;   /* only the band glows, in its own colour */
            lt[1] = band ? to_byte(BAND.g) : 0;
            lt[2] = band ? to_byte(BAND.b) : 0;
            lt[3] = to_byte(grout ? GROUT_SHADE : 1.0f);
        }
    }
}

/* ---- The draw side ----------------------------------------------------------- */

/* Made by make_all on the labs' pass, released by release_all. Static: the
 * arrays are too big for the stack, and the GPU objects live for the run. */
static Depth3Model       g_model;
static Depth3Material    g_material;
static Depth3Mesh        g_mesh;
static bool              g_made;
static Depth3ModelVertex g_vertices[LAB_MODEL_VERTICES];
static Uint32            g_indices[LAB_MODEL_INDICES];
static Depth3Vertex      g_plain[LAB_MODEL_INDICES];
static Uint8             g_colour[LAB_MODEL_PICTURE * LAB_MODEL_PICTURE * 4];
static Uint8             g_finish[LAB_MODEL_PICTURE * LAB_MODEL_PICTURE * 4];
static Uint8             g_light[LAB_MODEL_PICTURE * LAB_MODEL_PICTURE * 4];

static void release_all(void)
{
    depth3_material_release(&g_material);
    depth3_model_release(&g_model);
    depth3_mesh_release(&g_mesh);
    g_made = false;
}

/* Makes the model, its material, and the plain mesh of the same triangles
 * on pass 'd' (BORROWED for the call). A failure is logged by the engine
 * and leaves that thing zeroed: drawing it is then refused. */
static void make_all(Depth3 *d)
{
    g_made = true;
    lab_model_ball(g_vertices, g_indices);
    depth3_model_tangents(g_vertices, LAB_MODEL_VERTICES, g_indices, LAB_MODEL_INDICES);
    (void)depth3_model_init(&g_model, d, g_vertices, LAB_MODEL_VERTICES, g_indices, LAB_MODEL_INDICES);
    lab_model_bake(g_colour, g_finish, g_light);
    const Depth3ModelPictures px = { .size = LAB_MODEL_PICTURE, .colour = g_colour, .finish = g_finish, .light = g_light };
    if (depth3_material_init(&g_material, d, &px)) {
        g_material.roughness = ROUGHNESS;   /* the numbers are the game's to set once it is made */
    }
    /* The same triangles as a plain mesh: each corner written out, one colour. */
    for (Uint32 i = 0; i < LAB_MODEL_INDICES; i++) {
        const Depth3ModelVertex *v = &g_vertices[g_indices[i]];
        g_plain[i] = (Depth3Vertex){ v->x, v->y, v->z, v->nx, v->ny, v->nz, MESH_COLOR.r, MESH_COLOR.g, MESH_COLOR.b, 0.0f, 0.0f, 0.0f, 0.0f };
    }
    (void)depth3_mesh_init(&g_mesh, d, g_plain, LAB_MODEL_INDICES);
    (void)lab_gpu_on_release(release_all);
}

/* The 3D half: the two balls, the floor, the lamp. */
static void draw_balls(const LabModel *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!g_made) make_all(d);
    g_material.relief = s->flat ? 0.0f : 1.0f;   /* the game's to set, outside depth3_end */
    if (!depth3_begin(d, r)) return;
    const Basis3 view = basis3_from_yaw_pitch_roll(blend(s->prev_yaw, s->yaw, alpha), EYE_PITCH, 0.0f);
    const Vec3 centre = vec3(0.0f, BALL_HEIGHT, 0.0f);
    const Vec3 eye = vec3_sub(centre, vec3_scale(view.forward, EYE_DIST));
    const float spin = blend(s->prev_spin, s->spin, alpha);
    const Depth3Instance left = depth3_instance(vec3(-BALL_APART, BALL_HEIGHT, 0.0f), spin, 1.0f);
    const Depth3Instance right = depth3_instance(vec3(BALL_APART, BALL_HEIGHT, 0.0f), spin, 1.0f);
    depth3_model_draw(d, &g_model, &g_material, &left);
    depth3_mesh_draw(d, &g_mesh, &right);
    depth3_end_casters(d);   /* the floor only receives shadows */
    const Vec3 floor[4] = {
        { -FLOOR_HALF, 0.0f, -FLOOR_HALF }, { FLOOR_HALF, 0.0f, -FLOOR_HALF },
        { FLOOR_HALF, 0.0f, FLOOR_HALF }, { -FLOOR_HALF, 0.0f, FLOOR_HALF },
    };
    depth3_polygon(d, floor, 4, vec3(0.0f, 1.0f, 0.0f), FLOOR, 0.0f, DEPTH3_PATTERN_GRATING);
    const float a = time * LAMP_RATE;
    const Vec3 lamp_at = vec3(SDL_cosf(a) * LAMP_RADIUS, BALL_HEIGHT + 0.6f, SDL_sinf(a) * LAMP_RADIUS);
    depth3_add_light(d, &(Depth3Lamp){ .light = { lamp_at, LAMP_REACH, LAMP_COLOR } });

    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = eye;
    scene.view = view;
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.fog_density = 0.004f;
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabModel *s, Renderer *r, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    const char *first = !drawn ? "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN"
                      : s->flat ? "LEFT: A MODEL, ITS RELIEF OFF (COLOUR, ROUGHNESS AND GLOW STILL FROM ITS PICTURES)   RIGHT: A PLAIN MESH"
                                : "LEFT: A MODEL, ITS DETAIL IN THREE PICTURES   RIGHT: THE SAME 1024 TRIANGLES AS A PLAIN MESH";
    lab_text(r, first, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    lab_text(r, "FIRE: RELIEF OFF / ON   ALT: STOP / START THE TURNING   ARROWS: TURN THE CAMERA",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_model_draw(const LabModel *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_balls(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_model_bot(const LabModel *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_LOOK_X] = ((tick / 420) % 2 == 0) ? 0.25f : -0.25f;   /* round one way, then the other */
    in->down[ACTION_FIRE] = (tick % 300) >= 240 && (tick % 300) < 243;  /* a tap at 4 s, then every 5 s */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(model, LabModel, "MODEL", "A TEXTURED MODEL BESIDE A PLAIN MESH: DETAIL FROM PICTURES. FIRE: RELIEF", "lit", NULL);
