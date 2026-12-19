/* =============================================================================
 * game/lab_gltf.c: the GLTF lab, models read from glTF files, lit
 *
 * The lab of systems/gltf_read.h and render3d/depth3d_gltf.h. The build
 * writes two models beside the program (<build>/labs/models/, by
 * tools/gltf_samples.c: systems/gltf_samples.h), and the lab READS them
 * from there as a game reads its own: a textured box, drawn nine times in a
 * ring (one model, nine placements, each its own turn and tint), and three
 * bars in the middle that BEND: the bar's skeleton is posed from its clips
 * (systems/gltf_pose.h) and bent on the GPU (render3d/depth3d_model_skin.h).
 * FIRE moves on to the next clip, CROSSFADING from the one playing over
 * half a second; a small glowing box rides on the middle bar's tip, placed
 * by the tip joint's world matrix (what a game does to put a muzzle flash
 * on a gun or a torch in a hand). Everything is lit by the sun and a lamp
 * that circles, and casts shadows on the floor (the bars' shadows bend). A
 * file that is missing or broken is never fatal: its place shows a plain
 * vector box instead, and the HUD says which file is missing. ALT stops and
 * starts the turning; MOVE or LOOK turns the camera.
 *
 * The state is plain numbers (the clips' times and the fade are the lab's
 * World: a replay poses the bars the same); the models are drawing state
 * (statics of this file, made on the labs' shared pass the first time it is
 * drawn), with the bar's GltfModel kept for its skeleton and clips.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/depth3d_gltf.h"
#include "systems/gltf_pose.h"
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

enum { LAB_GLTF_RING = 9 };   /* copies of the box round the bar */

typedef struct LabGltf {
    float yaw, prev_yaw;     /* the camera's turn round the middle, radians (prev_: last tick's) */
    float spin, prev_spin;   /* the boxes' own turn */
    bool  still;             /* true: nothing turns (ALT) */
    int   clip, from;        /* the bar's clip playing, and the one it fades from (FIRE moves on) */
    float time, from_time;   /* seconds into each */
    float fade;              /* 0..1: how far the crossfade from 'from' to 'clip' has gone */
    int   switches;          /* how many times FIRE moved on (the tests read it) */
} LabGltf;

static void lab_gltf_start(LabGltf *s, Uint64 seed);
static void lab_gltf_update(LabGltf *s, const LabTick *t);
static void lab_gltf_draw(const LabGltf *s, Renderer *r, float alpha, float time);
static void lab_gltf_bot(const LabGltf *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const float RING_RADIUS = 3.2f;    /* the boxes' circle round the middle */
static const float BOX_SCALE   = 0.6f;    /* each box's size (the file's box is 2 x 1 x 1 m) */
static const float SPIN_RATE   = 0.4f;
static const float TURN_RATE   = 1.2f;
static const float EYE_DIST    = 8.5f;
static const float EYE_HEIGHT  = 1.0f;
static const float EYE_PITCH   = 0.30f;
static const float LAMP_RADIUS = 2.0f;
static const float LAMP_RATE   = 0.8f;
static const float LAMP_REACH  = 7.0f;
static const float FLOOR_HALF  = 12.0f;
static const float SKY_HALF    = 800.0f;
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 930.0f;
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;
static const float FADE_TIME   = 0.5f;    /* seconds a crossfade takes */
static const float BAR_APART   = 1.1f;    /* the three bars' spacing along x */
static const float BAR_LAG     = 0.3f;    /* seconds each bar runs behind the one before (one pose each) */
static const int   BAR_CLIPS   = 3;       /* the bar's clips: bend, straight, hop (systems/gltf_samples.h) */

static const Color FLOOR      = { 0.30f, 0.31f, 0.34f, 1.0f };
static const Color LAMP_COLOR = { 2.4f, 2.0f, 1.5f, 1.0f };
static const Color STANDIN    = { 0.75f, 0.2f, 0.6f, 1.0f };   /* the vector box drawn for a missing file */
static const Color MARKER     = { 1.0f, 0.55f, 0.15f, 1.0f };  /* the box riding on the tip */
static const Color HUD_TEXT   = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static float blend(float prev, float now, float alpha)
{
    return prev + (now - prev) * alpha;
}

static void wrap_turn(float *now, float *prev)
{
    const float turn = 2.0f * SDL_PI_F;
    if (*now > turn)  { *now -= turn; *prev -= turn; }
    if (*now < -turn) { *now += turn; *prev += turn; }
}

static void lab_gltf_start(LabGltf *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->yaw = s->prev_yaw = 0.0f;
}

static void lab_gltf_update(LabGltf *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    s->prev_spin = s->spin;
    s->yaw += (in->axis[AXIS_LOOK_X] + in->move_x) * TURN_RATE * t->dt;
    if (!s->still) s->spin += SPIN_RATE * t->dt;
    wrap_turn(&s->yaw, &s->prev_yaw);
    wrap_turn(&s->spin, &s->prev_spin);
    if (input_pressed(in, ACTION_ALT)) {
        s->still = !s->still;
        lab_emit(t, EVT_LAB_PING, s->still ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    /* The clips' clocks (wrapped now and then, so they stay small: the clips loop by their own lengths). */
    s->time = SDL_fmodf(s->time + t->dt, 1000.0f);
    s->from_time = SDL_fmodf(s->from_time + t->dt, 1000.0f);
    s->fade = SDL_min(s->fade + t->dt / FADE_TIME, 1.0f);
    if (input_pressed(in, ACTION_FIRE)) {   /* on to the next clip, fading from where this one is */
        s->from = s->clip;
        s->from_time = s->time;
        s->clip = (s->clip + 1) % BAR_CLIPS;
        s->time = 0.0f;
        s->fade = 0.0f;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, 2 + s->clip, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The models ------------------------------------------------------------ */

/* Read and made by make_all on the labs' pass, released by release_all. */
static Depth3Gltf g_box, g_bar;
static GltfModel  g_bar_file;           /* kept for the run: its skeleton and clips pose the bars */
static bool       g_made;
static bool       g_box_ok, g_bar_ok;   /* false: that file is missing or broken (the vector box is drawn) */

static void release_all(void)
{
    depth3_gltf_release(&g_box);
    depth3_gltf_release(&g_bar);
    gltf_model_free(&g_bar_file);
    g_made = false;
}

/* "models/<name>" beside the program, into 'path'. */
static void model_path(char *path, size_t size, const char *name)
{
    const char *base = SDL_GetBasePath();   /* SDL's: not freed */
    SDL_snprintf(path, size, "%smodels/%s", base != NULL ? base : "", name);
}

/* Reads "models/<name>" beside the program into 'out' on pass 'd'. False
 * (logged by the reader or the pass) when the file is missing or broken. */
static bool load_model(Depth3Gltf *out, Depth3 *d, const char *name)
{
    char path[1024];
    model_path(path, sizeof path, name);
    static GltfModel file;   /* the CPU copy, only while the pass's is made */
    const bool ok = gltf_model_load(&file, path) && depth3_gltf_init(out, d, &file);
    gltf_model_free(&file);
    return ok;
}

static void make_all(Depth3 *d)
{
    g_made = true;
    g_box_ok = load_model(&g_box, d, "box.glb");
    char path[1024];
    model_path(path, sizeof path, "bar.glb");   /* the bar's file is kept: the poses read its clips */
    g_bar_ok = gltf_model_load(&g_bar_file, path) && depth3_gltf_init(&g_bar, d, &g_bar_file) && g_bar_file.joint_count == 2;
    (void)lab_gpu_on_release(release_all);
}

/* A plain vector box of 'colour' glowing by 'glow'. */
static void draw_vector_box(Depth3 *d, Vec3 centre, float half, Color colour, float glow)
{
    static const int AXES[3][3] = { { 0, 1, 2 }, { 1, 2, 0 }, { 2, 0, 1 } };
    for (int a = 0; a < 3; a++) {
        for (int side = -1; side <= 1; side += 2) {
            float n[3] = { 0, 0, 0 }, u[3] = { 0, 0, 0 }, v[3] = { 0, 0, 0 };
            n[AXES[a][0]] = (float)side;
            u[AXES[a][1]] = 1.0f;
            v[AXES[a][2]] = 1.0f;
            const Vec3 nn = vec3(n[0], n[1], n[2]), uu = vec3(u[0], u[1], u[2]), vv = vec3(v[0], v[1], v[2]);
            const Vec3 mid = vec3_add(centre, vec3_scale(nn, half));
            Vec3 q[4];
            for (int k = 0; k < 4; k++) {
                const float su = (k == 1 || k == 2) ? half : -half, sv = k >= 2 ? half : -half;
                q[k] = vec3_add(mid, vec3_add(vec3_scale(uu, su), vec3_scale(vv, sv)));
            }
            depth3_polygon(d, q, 4, nn, colour, glow, DEPTH3_PATTERN_PLAIN);
        }
    }
}

/* Where a model's file could not be read: the engine's rule (a model is optional). */
static void draw_standin(Depth3 *d, Vec3 centre, float half)
{
    draw_vector_box(d, centre, half, STANDIN, 0.0f);
}

/* The box riding on the middle bar's tip. */
static void draw_marker(Depth3 *d, Vec3 centre)
{
    draw_vector_box(d, centre, 0.08f, MARKER, 1.5f);
}

/* The three bars, each in a pose of its own (the clip a little later for each), and the marker on the middle one's tip. */
static void draw_bars(const LabGltf *s, Depth3 *d)
{
    static GltfPose pose;   /* about 5 KB: a static, not the stack */
    const float fade = s->fade * s->fade * (3.0f - 2.0f * s->fade);   /* eased in and out */
    for (int b = 0; b < 3; b++) {
        const float lag = BAR_LAG * (float)(b - 1);
        gltf_pose_crossfade(&pose, &g_bar_file, s->from, s->from_time - lag, s->clip, s->time - lag, fade);
        const Uint32 posed = depth3_gltf_put_pose(d, &g_bar_file, &pose);
        const Depth3Instance in = depth3_instance(vec3(BAR_APART * (float)(b - 1), 0.0f, 0.0f), 0.0f, 1.0f);
        depth3_gltf_draw_posed(d, &g_bar, &in, posed, pose.weights);
        if (b != 1) continue;
        /* The marker: the tip joint's world matrix carries a point just above the bar's top, then the copy's place. */
        static GltfMatrix world[GLTF_MODEL_MAX_JOINTS];
        if (gltf_pose_world(&g_bar_file, &pose, world, GLTF_MODEL_MAX_JOINTS) < 2) continue;
        const Vec3 top = gltf_matrix_point(&world[1], vec3(0.0f, 1.15f, 0.0f));
        draw_marker(d, vec3_add(in.pos, vec3_add(vec3_add(vec3_scale(in.x, top.x), vec3_scale(in.y, top.y)), vec3_scale(in.z, top.z))));
    }
}

/* The ring of boxes and the bars in the middle. */
static void draw_models(const LabGltf *s, Depth3 *d, float alpha)
{
    const float spin = blend(s->prev_spin, s->spin, alpha);
    for (int i = 0; i < LAB_GLTF_RING; i++) {
        const float a = (float)i / (float)LAB_GLTF_RING * 2.0f * SDL_PI_F;
        const Vec3 at = vec3(SDL_cosf(a) * RING_RADIUS, 0.0f, SDL_sinf(a) * RING_RADIUS);
        if (!g_box_ok) {
            draw_standin(d, vec3(at.x, BOX_SCALE * 0.5f, at.z), BOX_SCALE * 0.5f);
            continue;
        }
        Depth3Instance in = depth3_instance(at, spin + a, BOX_SCALE);
        const float shade = 0.7f + 0.3f * (float)(i % 3) / 2.0f;   /* each copy its own tint */
        in.tint = (Color){ shade, 1.0f, 1.0f - 0.25f * (float)(i % 2), 1.0f };
        depth3_gltf_draw(d, &g_box, &in);
    }
    if (g_bar_ok) draw_bars(s, d);
    else draw_standin(d, vec3(0.0f, 1.0f, 0.0f), 0.3f);
}

static void draw_scene(const LabGltf *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!g_made) make_all(d);
    if (!depth3_begin(d, r)) return;
    draw_models(s, d, alpha);
    depth3_end_casters(d);   /* the floor only receives shadows */
    const Vec3 floor[4] = {
        { -FLOOR_HALF, 0.0f, -FLOOR_HALF }, { FLOOR_HALF, 0.0f, -FLOOR_HALF },
        { FLOOR_HALF, 0.0f, FLOOR_HALF }, { -FLOOR_HALF, 0.0f, FLOOR_HALF },
    };
    depth3_polygon(d, floor, 4, vec3(0.0f, 1.0f, 0.0f), FLOOR, 0.0f, DEPTH3_PATTERN_GRATING);
    const float a = time * LAMP_RATE;
    depth3_add_light(d, &(Depth3Lamp){ .light = { vec3(SDL_cosf(a) * LAMP_RADIUS, 2.2f, SDL_sinf(a) * LAMP_RADIUS), LAMP_REACH, LAMP_COLOR } });
    const Basis3 view = basis3_from_yaw_pitch_roll(blend(s->prev_yaw, s->yaw, alpha), EYE_PITCH, 0.0f);
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = vec3_sub(vec3(0.0f, EYE_HEIGHT, 0.0f), vec3_scale(view.forward, EYE_DIST));
    scene.view = view;
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.fog_density = 0.004f;
    depth3_end(d, r, &scene);
}

/* The bar's clip 'k' by name, as the HUD prints it. */
static const char *clip_name(int k)
{
    static const char *const NAMES[3] = { "BEND", "STRAIGHT", "HOP" };
    return k >= 0 && k < 3 ? NAMES[k] : "?";
}

static void draw_hud(const LabGltf *s, Renderer *r, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    char line[160];
    if (!drawn) SDL_snprintf(line, sizeof line, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    else if (!g_box_ok || !g_bar_ok) SDL_snprintf(line, sizeof line, "MODELS/%s COULD NOT BE READ: A VECTOR BOX STANDS IN", !g_box_ok ? "BOX.GLB" : "BAR.GLB");
    else SDL_snprintf(line, sizeof line, "FROM GLTF FILES: ONE TEXTURED BOX NINE TIMES; THREE BARS BENT ON THE GPU, CLIP %s",
                      clip_name(s->clip));
    lab_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    lab_text(r, "FIRE: NEXT CLIP (A CROSSFADE)   ALT: STOP / START THE TURNING   ARROWS: TURN THE CAMERA",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_gltf_draw(const LabGltf *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_scene(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_gltf_bot(const LabGltf *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_LOOK_X] = ((tick / 480) % 2 == 0) ? 0.2f : -0.2f;   /* round one way, then the other */
    in->down[ACTION_FIRE] = (tick % 240) == 200;                      /* the next clip every 4 s */
}

/* The GLTF lab's own checks: the samples it reads are written and read back whole, and the bot's
 * FIRE moved the bars through their clips. */
static void lab_gltf_check(void)
{
    char file[1024];   /* beside the program (the build's folder): never the working folder */
    const char *base = SDL_GetBasePath();   /* SDL's: not freed */
    SDL_snprintf(file, sizeof file, "%slab_gltf_check_box.glb", base != NULL ? base : "");
    CHECK(gltf_sample_box(file));
    GltfModel m;
    CHECK(gltf_model_load(&m, file));
    CHECK(m.part_count == 1 && m.material_count == 1);
    gltf_model_free(&m);
    static LabRun run;
    run_lab(&run, lab_find("gltf"), 3, LAB_TEST_TICKS);
    const LabGltf *s = LAB_AS(LabGltf, &run.state);
    CHECK(s->switches > 0 && s->clip >= 0 && s->clip < BAR_CLIPS && s->fade >= 0.0f && s->fade <= 1.0f);
    CHECK(run.events_dropped == 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(gltf, LabGltf, "GLTF", "MODELS FROM GLTF FILES, LIT, BENT ON THE GPU. FIRE: NEXT CLIP  ALT: STOP", "lit", lab_gltf_check);
