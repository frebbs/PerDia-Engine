/* =============================================================================
 * game/lab_pbr.c: the PBR lab, glTF's metallic-roughness material on models
 *
 * The lab of the textured models' MATERIAL (render3d/depth3d_model.h,
 * assets/shaders/engine_pbr3d.glsl) read from a file as a game reads one
 * (render3d/depth3d_gltf.h). The build writes the materials sample beside
 * the program (<build>/labs/models/materials.glb, systems/gltf_samples.h),
 * and the lab draws it on a floor:
 *   - a grid of copper BALLS: metalness rising row by row from the bottom
 *     (a plastic, then ever more a metal), roughness rising column by
 *     column from the left (a mirror's tight highlight to chalk's wide one);
 *   - a brick PANEL whose bevels and mortar are a NORMAL picture and an
 *     OCCLUSION picture (no triangles of their own: it is one quad);
 *   - a glowing STRIP (an emissive picture, its strength past 1);
 *   - a LEAF cut out of a quad by its picture's coverage (MASK), its shadow
 *     a leaf's on the floor, from the sun and the lamp alike;
 *   - a PANE of glass (BLEND: drawn as a screen door).
 * The sun lights it from the side; a spot lamp swings in front of it. FIRE turns
 * the sky's cube map on and off: with it the metals mirror the sky as
 * drawn, without it the sky's two colours above the horizon and a dim
 * ground below (most scenes have no cube map: this is how they look). ALT
 * stops and starts the lamp; MOVE or LOOK turns the camera. A file that is
 * missing or broken is never fatal: a vector box stands in and the HUD says so.
 *
 * The state is plain numbers; the model is drawing state (a static of this
 * file, made on the labs' shared pass the first time it is drawn).
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/depth3d_gltf.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d_lights.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"
#include "game/labs_run.h"
#include "systems/gltf_samples.h"

typedef struct LabPbr {
    float yaw, prev_yaw;     /* the camera's turn round the middle, radians (prev_: last tick's) */
    float lamp, prev_lamp;   /* the lamp's place on its circle, radians */
    bool  still;             /* true: the lamp stands still (ALT) */
    bool  plain_sky;         /* true: no sky's cube map (FIRE): the metals mirror the sky's plain colours */
    int   switches;          /* how many times FIRE switched the reflections (the tests read it) */
} LabPbr;

static void lab_pbr_start(LabPbr *s, Uint64 seed);
static void lab_pbr_update(LabPbr *s, const LabTick *t);
static void lab_pbr_draw(const LabPbr *s, Renderer *r, float alpha, float time);
static void lab_pbr_bot(const LabPbr *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const float TURN_RATE   = 1.0f;
static const float TURN_LIMIT  = 0.9f;     /* the camera turns at most this far either side */
static const float EYE_DIST    = 6.2f;
static const float EYE_HEIGHT  = 1.5f;     /* the point it looks at */
static const float EYE_PITCH   = 0.12f;
static const float LAMP_RATE   = 0.7f;
static const float LAMP_SWING  = 2.2f;     /* metres the lamp swings either side of the middle */
static const float LAMP_HEIGHT = 3.2f;
static const float LAMP_AHEAD  = 2.6f;     /* metres in front of the model */
static const float LAMP_REACH  = 8.0f;
static const float LAMP_INNER  = 0.45f;    /* its cone's half-angles, radians */
static const float LAMP_OUTER  = 0.75f;
static const float FLOOR_HALF  = 10.0f;
static const float SKY_HALF    = 800.0f;
static const int   SKY_CUBE    = 128;      /* the sky's cube map's texels a side (reflections on) */
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 930.0f;
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;
static const Vec3  MIDDLE      = { 0.3f, 0.0f, 0.0f };   /* where the model stands (its own x 0.5 is the middle) */

static const Color FLOOR      = { 0.36f, 0.36f, 0.38f, 1.0f };
static const Color LAMP_COLOR = { 2.2f, 1.9f, 1.5f, 1.0f };
static const Color STANDIN    = { 0.75f, 0.2f, 0.6f, 1.0f };
static const Color HUD_TEXT   = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static float blend(float prev, float now, float alpha)
{
    return prev + (now - prev) * alpha;
}

static void lab_pbr_start(LabPbr *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->yaw = s->prev_yaw = 0.0f;
}

static void lab_pbr_update(LabPbr *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    s->prev_lamp = s->lamp;
    s->yaw = SDL_clamp(s->yaw + (in->axis[AXIS_LOOK_X] + in->move_x) * TURN_RATE * t->dt, -TURN_LIMIT, TURN_LIMIT);
    if (!s->still) s->lamp += LAMP_RATE * t->dt;
    const float turn = 2.0f * SDL_PI_F;
    if (s->lamp > turn) { s->lamp -= turn; s->prev_lamp -= turn; }
    if (input_pressed(in, ACTION_FIRE)) {
        s->plain_sky = !s->plain_sky;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->plain_sky ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->still = !s->still;
        lab_emit(t, EVT_LAB_PING, s->still ? 3 : 2, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The model ------------------------------------------------------------- */

/* Read and made by make_all on the labs' pass, released by release_all. */
static Depth3Gltf g_model;
static bool       g_made;
static bool       g_ok;   /* false: the file is missing or broken (a vector box stands in) */

static void release_all(void)
{
    depth3_gltf_release(&g_model);
    g_made = false;
}

static void make_all(Depth3 *d)
{
    g_made = true;
    char path[1024];
    const char *base = SDL_GetBasePath();   /* SDL's: not freed */
    SDL_snprintf(path, sizeof path, "%smodels/materials.glb", base != NULL ? base : "");
    static GltfModel file;   /* the CPU copy, only while the pass's is made */
    g_ok = gltf_model_load(&file, path) && depth3_gltf_init(&g_model, d, &file);
    gltf_model_free(&file);
    (void)lab_gpu_on_release(release_all);
}

/* A plain vector box where the file could not be read. */
static void draw_standin(Depth3 *d)
{
    const float h = 0.5f;
    const Vec3 c = vec3(MIDDLE.x, h, MIDDLE.z);
    const Vec3 q[4] = { vec3(c.x - h, c.y - h, c.z + h), vec3(c.x + h, c.y - h, c.z + h), vec3(c.x + h, c.y + h, c.z + h),
                        vec3(c.x - h, c.y + h, c.z + h) };
    depth3_polygon(d, q, 4, vec3(0.0f, 0.0f, 1.0f), STANDIN, 0.0f, DEPTH3_PATTERN_PLAIN);
}

static void draw_scene(const LabPbr *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!g_made) make_all(d);
    if (!depth3_begin(d, r)) return;
    if (g_ok) depth3_gltf_draw(d, &g_model, &(Depth3Instance){ .pos = vec3(MIDDLE.x - 0.5f, 0.0f, 0.0f), .x = vec3(1, 0, 0),
                                                                .y = vec3(0, 1, 0), .z = vec3(0, 0, 1), .tint = { 1, 1, 1, 1 },
                                                                .glow = 1.0f });
    else draw_standin(d);
    depth3_end_casters(d);   /* the floor only receives shadows */
    const Vec3 floor[4] = {
        { -FLOOR_HALF, 0.0f, -FLOOR_HALF }, { FLOOR_HALF, 0.0f, -FLOOR_HALF },
        { FLOOR_HALF, 0.0f, FLOOR_HALF }, { -FLOOR_HALF, 0.0f, FLOOR_HALF },
    };
    depth3_polygon(d, floor, 4, vec3(0.0f, 1.0f, 0.0f), FLOOR, 0.0f, DEPTH3_PATTERN_PLAIN);
    const float a = blend(s->prev_lamp, s->lamp, alpha);
    /* A spot swinging in front of the model, aimed at its middle: one face of the lamps' shadows (a point lamp
     * this near throws each ball's sharp shadow on its neighbours, a crescent that reads as a seam: a point
     * lamp has no size, so its shadows have hard edges). */
    const Vec3 lamp_at = vec3(MIDDLE.x + SDL_sinf(a) * LAMP_SWING, LAMP_HEIGHT, LAMP_AHEAD);
    Depth3Lamp spot = depth3_spot(lamp_at, vec3_sub(vec3(MIDDLE.x, 1.0f, 0.0f), lamp_at), LAMP_REACH, LAMP_COLOR, LAMP_INNER, LAMP_OUTER);
    spot.shadow = true;
    depth3_add_light(d, &spot);
    const Basis3 view = basis3_from_yaw_pitch_roll(SDL_PI_F + blend(s->prev_yaw, s->yaw, alpha), EYE_PITCH, 0.0f);
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = vec3_sub(vec3(MIDDLE.x, EYE_HEIGHT, 0.0f), vec3_scale(view.forward, EYE_DIST));
    scene.view = view;
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.sky_cube = s->plain_sky ? 0 : SKY_CUBE;
    scene.sun_dir = vec3(-0.55f, 0.62f, 0.55f);   /* from the left, in front, high: the leaf's shadow falls behind it */
    scene.fog_density = 0.003f;
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabPbr *s, Renderer *r, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    char line[200];
    if (!drawn) SDL_snprintf(line, sizeof line, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    else if (!g_ok) SDL_snprintf(line, sizeof line, "MODELS/MATERIALS.GLB COULD NOT BE READ: A VECTOR BOX STANDS IN");
    else SDL_snprintf(line, sizeof line, "BALLS: METAL UP, ROUGH ACROSS; BRICK PICTURES; GLOW; LEAF (MASK); GLASS. MIRROR: %s",
                      s->plain_sky ? "PLAIN SKY" : "SKY CUBE");
    lab_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    lab_text(r, "FIRE: SKY REFLECTIONS ON / OFF   ALT: STOP / START THE LAMP   ARROWS: TURN THE CAMERA",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_pbr_draw(const LabPbr *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_scene(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_pbr_bot(const LabPbr *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_LOOK_X] = ((tick / 360) % 2 == 0) ? 0.15f : -0.15f;   /* a little one way, then the other */
    in->down[ACTION_FIRE] = (tick % 480) == 400;                         /* reflections off and on every 8 s */
}

/* The PBR lab's own checks: the sample it reads is written and read back with its twenty materials, made on
 * a collecting pass (every part drawn as triangles), and the bot's FIRE switched the reflections. */
static void lab_pbr_check(void)
{
    char file[1024];   /* beside the program (the build's folder): never the working folder */
    const char *base = SDL_GetBasePath();   /* SDL's: not freed */
    SDL_snprintf(file, sizeof file, "%slab_pbr_check_materials.glb", base != NULL ? base : "");
    CHECK(gltf_sample_materials(file));
    static GltfModel m;
    CHECK(gltf_model_load(&m, file));
    CHECK(m.part_count == GLTF_SAMPLE_MATERIALS_PARTS && m.material_count == GLTF_SAMPLE_MATERIALS_PARTS);
    Uint32 triangles = 0;
    for (int i = 0; i < m.part_count; i++) triangles += m.parts[i].index_count;
    Depth3Vertex *out = SDL_malloc(triangles * sizeof *out);   /* about 2.6 MB: for the check only */
    Depth3 d;
    depth3_begin_collect(&d, out, triangles);
    static Depth3Gltf g;
    CHECK(out != NULL && depth3_gltf_init(&g, &d, &m));
    gltf_model_free(&m);
    CHECK(depth3_begin(&d, NULL));
    depth3_gltf_draw(&d, &g, &(Depth3Instance){ .pos = vec3(0, 0, 0), .x = vec3(1, 0, 0), .y = vec3(0, 1, 0), .z = vec3(0, 0, 1),
                                                 .tint = { 1, 1, 1, 1 }, .glow = 1.0f });
    CHECK(d.count == triangles && d.dropped == 0);
    depth3_end(&d, NULL, NULL);
    CHECK(g.materials[GLTF_SAMPLE_LEAF].alpha == DEPTH3_ALPHA_MASK && g.materials[GLTF_SAMPLE_PANE].alpha == DEPTH3_ALPHA_BLEND);
    depth3_gltf_release(&g);
    SDL_free(out);
    static LabRun run;
    run_lab(&run, lab_find("pbr"), 5, LAB_TEST_TICKS);
    const LabPbr *s = LAB_AS(LabPbr, &run.state);
    CHECK(s->switches > 0 && s->yaw >= -TURN_LIMIT && s->yaw <= TURN_LIMIT);
    CHECK(run.events_dropped == 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(pbr, LabPbr, "PBR", "GLTF'S METALLIC-ROUGHNESS MATERIAL ON MODELS. FIRE: SKY REFLECTIONS  ALT: THE LAMP", "lit", lab_pbr_check);
