/* =============================================================================
 * game/lab_anim.c: the ANIMATION lab, a figure that walks, runs, aims and
 * plants its feet
 *
 * The lab of systems/gltf_anim.h (layers, masks, IK, aiming, root motion)
 * and the pieces under it (systems/gltf_layers.h, systems/gltf_ik.h,
 * systems/ik2.h). The build writes a figure of boxes beside the program
 * (<build>/labs/models/figure.glb, systems/gltf_samples.h), and the lab
 * reads it as a game reads its own. The figure goes round a ring:
 *   - its legs WALK, or RUN, or anything between (FIRE): one layer playing
 *     the "walk" and "run" clips mixed by a speed, in step;
 *   - it moves by ROOT MOTION alone: each tick the clips' root travel comes
 *     back from gltf_anim_step and the lab moves the figure by it, turned
 *     by its facing, so its feet do not slide on the floor;
 *   - its feet are PLANTED on the steps it crosses by two-bone IK (each
 *     foot's target is where the clip puts it, raised by the ground under
 *     it; the body sinks to the lower foot's ground, so a foot only ever
 *     reaches up);
 *   - ALT raises a weapon: an "aim" layer fades in over the arms alone (a
 *     MASK: the legs walk on beneath it), the spine turns towards a glowing
 *     orb that drifts round inside the ring (an AIM, at most 75 degrees),
 *     and both hands go onto the weapon's grips by IK, all fading in and
 *     out together.
 * The camera follows from outside the ring.
 *
 * THE WORLD is the GltfAnim (layers, goals: a value) and the figure's place,
 * facing and height, the orb's place, the mix: all moved by the fixed tick
 * (a replay repeats). The limbs' targets are worked out from the pose by
 * place_goals, each tick into the World and again for the moment drawn.
 * The figure's file, its rig and the scratch are set-up data (statics of
 * this file, read the first time the lab starts); its copy on the lit pass
 * is drawing state, made the first time it is drawn.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/depth3d_gltf.h"
#include "systems/gltf_anim.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d_lights.h"
#include "render3d/orient3d.h"
#include "systems/gltf_ik.h"
#include "systems/gltf_samples.h"
#include "game/labs_gpu.h"
#include "game/labs_run.h"

typedef struct LabAnim {
    GltfAnim anim, prev_anim;    /* the figure's layers and goals (this tick's, last tick's) */
    Vec3     pos, prev_pos;      /* the figure's root: x, z on the ring, y how high it stands (the lower foot's ground) */
    float    yaw, prev_yaw;      /* its facing (depth3_instance's) */
    Vec3     orb, prev_orb;      /* what it aims at, in the world */
    float    run;                /* 0 walking .. 1 running: the base layer's mix */
    float    run_goal;
    bool     aiming;             /* ALT: the weapon up */
    float    clock;              /* seconds */
    float    travelled;          /* metres moved by root motion */
    float    worst_gap;          /* the most a planted foot stood off its ground, metres (the tests read it) */
    int      toggles;            /* FIRE and ALT presses (the tests read it) */
    bool     ready;              /* the figure's file was read */
} LabAnim;

static void lab_anim_start(LabAnim *s, Uint64 seed);
static void lab_anim_update(LabAnim *s, const LabTick *t);
static void lab_anim_draw(const LabAnim *s, Renderer *r, float alpha, float time);
static void lab_anim_bot(const LabAnim *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const float RING        = 4.0f;    /* the path's radius */
static const float STEER       = 0.5f;    /* how hard it turns back onto the ring, radians a metre off it */
static const float BAND_IN     = 3.2f;    /* the steps span the path from here ... */
static const float BAND_OUT    = 4.8f;    /* ... to here */
static const float RUN_RATE    = 0.6f;    /* the mix's change a second */
static const float RISE_RATE   = 0.8f;    /* how fast the body rises to its lower foot's ground, m/s ... */
static const float SINK_RATE   = 3.0f;    /* ... and sinks to it: quicker, as a straight leg cannot reach down */
static const float AIM_FADE    = 0.4f;    /* seconds the weapon takes to come up */
static const float AIM_LIMIT   = 1.3f;    /* the spine turns at most this far */
static const float ORB_RADIUS  = 2.2f;
static const float ORB_LEAD    = 1.0f;    /* the orb's angle round the ring ahead of the figure's */
static const float EYE_DIST    = 3.6f;
static const float EYE_PITCH   = 0.16f;
static const float EYE_AHEAD   = 0.25f;   /* the camera's angle round the ring ahead of the figure: a three-quarter view */
static const float FLOOR_HALF  = 12.0f;
static const float SKY_HALF    = 800.0f;
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 930.0f;
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;

/* The steps: arcs of the ring (from, to: radians round it) and their heights. */
enum { LAB_ANIM_STEPS = 5, LAB_ANIM_ARC_PIECES = 6 };
static const float STEPS[LAB_ANIM_STEPS][3] = {
    { 0.7f, 0.95f, 0.12f }, { 0.95f, 1.6f, 0.24f }, { 1.6f, 1.85f, 0.12f }, { 3.4f, 3.7f, 0.15f }, { 4.9f, 5.3f, 0.08f },
};

/* The weapon on the spine (the spine's own space: x left, y up, z forward) and its grips. */
static const Vec3 GUN      = { -0.06f, 0.30f, 0.32f };
static const Vec3 GRIP_R   = { -0.06f, 0.26f, 0.32f };
static const Vec3 GRIP_L   = { -0.06f, 0.28f, 0.42f };
static const Vec3 ELBOW_R  = { -1.0f, -1.5f, -0.3f };   /* the elbows out and down */
static const Vec3 ELBOW_L  = { 1.0f, -1.5f, -0.3f };

static const Color FLOOR      = { 0.30f, 0.31f, 0.34f, 1.0f };
static const Color STEP       = { 0.46f, 0.44f, 0.40f, 1.0f };
static const Color GUN_COLOUR = { 0.12f, 0.13f, 0.15f, 1.0f };
static const Color ORB_COLOUR = { 1.0f, 0.45f, 0.2f, 1.0f };
static const Color ORB_LIGHT  = { 2.2f, 1.1f, 0.5f, 1.0f };
static const Color STANDIN    = { 0.75f, 0.2f, 0.6f, 1.0f };
static const Color HUD_TEXT   = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };

/* The figure's limbs and aims, in the order the rig makes them. */
enum { LEG_L, LEG_R, ARM_R, ARM_L };

/* ---- The figure: set-up data ------------------------------------------------- */

static GltfModel    g_file;    /* read once: its skeleton and clips */
static GltfAnimRig  g_rig;
static bool         g_tried, g_ok;
static int          g_walk, g_run, g_aim, g_upper, g_spine, g_foot[2];
static GltfAnimWork g_work;                               /* about 23 KB a scratch: one for the World ... */
static GltfAnimWork g_draw_work;                          /* ... one for drawing */

/* Reads the figure beside the program and makes its rig, once. */
static bool load_figure(void)
{
    if (g_tried) return g_ok;
    g_tried = true;
    char path[1024];
    const char *base = SDL_GetBasePath();   /* SDL's: not freed */
    SDL_snprintf(path, sizeof path, "%smodels/figure.glb", base != NULL ? base : "");
    if (!gltf_model_load(&g_file, path)) return false;
    g_walk = gltf_model_clip(&g_file, "walk");
    g_run = gltf_model_clip(&g_file, "run");
    g_aim = gltf_model_clip(&g_file, "aim");
    g_spine = gltf_model_joint(&g_file, "spine");
    g_foot[0] = gltf_model_joint(&g_file, "foot_l");
    g_foot[1] = gltf_model_joint(&g_file, "foot_r");
    gltf_anim_rig_init(&g_rig, &g_file);
    g_upper = gltf_anim_rig_mask(&g_rig, &g_file, "arm_l", 1.0f);
    g_ok = g_walk >= 0 && g_run >= 0 && g_aim >= 0 && g_spine >= 0 && g_foot[0] >= 0 && g_foot[1] >= 0 && g_upper >= 0 &&
           gltf_anim_rig_mask_add(&g_rig, &g_file, g_upper, "arm_r", 1.0f) && gltf_anim_rig_root(&g_rig, &g_file, "root") &&
           gltf_anim_rig_chain(&g_rig, &g_file, "thigh_l", "shin_l", "foot_l", true) == LEG_L &&
           gltf_anim_rig_chain(&g_rig, &g_file, "thigh_r", "shin_r", "foot_r", true) == LEG_R &&
           gltf_anim_rig_chain(&g_rig, &g_file, "arm_r", "forearm_r", "hand_r", false) == ARM_R &&
           gltf_anim_rig_chain(&g_rig, &g_file, "arm_l", "forearm_l", "hand_l", false) == ARM_L &&
           gltf_anim_rig_aim(&g_rig, &g_file, "spine", vec3(0, 0, 1), AIM_LIMIT) == 0;
    return g_ok;
}

/* ---- The ground ------------------------------------------------------------------ */

/* The angle round the ring of (x, z), 0..2 pi. */
static float ring_angle(float x, float z)
{
    const float a = SDL_atan2f(z, x);
    return a < 0.0f ? a + 2.0f * SDL_PI_F : a;
}

/* How high the ground is at (x, z): a step's height on its arc of the band, else 0. */
static float ground(float x, float z)
{
    const float r = SDL_sqrtf(x * x + z * z);
    if (r < BAND_IN || r > BAND_OUT) return 0.0f;
    const float a = ring_angle(x, z);
    for (int i = 0; i < LAB_ANIM_STEPS; i++) {
        if (a >= STEPS[i][0] && a < STEPS[i][1]) return STEPS[i][2];
    }
    return 0.0f;
}

/* ---- Between the figure's space and the world ------------------------------------- */

static Depth3Instance figure_at(Vec3 pos, float yaw)
{
    return depth3_instance(pos, yaw, 1.0f);
}

static Vec3 to_world(const Depth3Instance *in, Vec3 p)
{
    return vec3_add(in->pos, vec3_add(vec3_add(vec3_scale(in->x, p.x), vec3_scale(in->y, p.y)), vec3_scale(in->z, p.z)));
}

/* A point of the world in the figure's space (its axes are square and of length 1: the inverse is the transpose). */
static Vec3 to_model(const Depth3Instance *in, Vec3 p)
{
    const Vec3 d = vec3_sub(p, in->pos);
    return vec3(vec3_dot(d, in->x), vec3_dot(d, in->y), vec3_dot(d, in->z));
}

/* ---- The goals ------------------------------------------------------------------------ */

/* The limbs' and the aim's targets of 'a' for a figure at 'pos', 'yaw' aiming at 'orb': each foot where
 * the clip puts it, raised by the ground under it; the hands on the grips of the weapon on the aimed
 * spine ('w': scratch). Returns the height the body should stand at (the lower foot's ground). */
static float place_goals(GltfAnim *a, Vec3 pos, float yaw, Vec3 orb, GltfAnimWork *w)
{
    static GltfPose pose;   /* about 5 KB: a static (one thread poses the lab) */
    static GltfMatrix world[GLTF_MODEL_MAX_JOINTS];
    const Depth3Instance in = figure_at(pos, yaw);
    a->aim[0].target = to_model(&in, orb);
    GltfAnim free_limbs = *a;
    for (int i = 0; i < GLTF_ANIM_MAX_CHAINS; i++) free_limbs.chain[i].weight = 0.0f;
    gltf_anim_pose(&free_limbs, &g_rig, &g_file, w, &pose);
    if (gltf_pose_world(&g_file, &pose, world, GLTF_MODEL_MAX_JOINTS) == 0) return pos.y;
    float lowest = 1e9f;
    for (int f = 0; f < 2; f++) {
        const Vec3 ankle = gltf_matrix_origin(&world[g_foot[f]]);
        const Vec3 at = to_world(&in, ankle);
        const float h = ground(at.x, at.z);
        lowest = SDL_min(lowest, h);
        a->chain[LEG_L + f].target = vec3(ankle.x, ankle.y + h - pos.y, ankle.z);
        a->chain[LEG_L + f].pole = vec3(0, 0, 1);   /* the knees forward */
    }
    const GltfMatrix *spine = &world[g_spine];
    a->chain[ARM_R].target = gltf_matrix_point(spine, GRIP_R);
    a->chain[ARM_L].target = gltf_matrix_point(spine, GRIP_L);
    a->chain[ARM_R].pole = gltf_matrix_dir(spine, ELBOW_R);
    a->chain[ARM_L].pole = gltf_matrix_dir(spine, ELBOW_L);
    return lowest;
}

/* How far a planted foot of 'a' (one the clip puts on the ground) stands off the ground under it once the
 * limbs are on their targets, for a figure at 'pos', 'yaw': the larger of the two feet's, 0 when neither is down. */
static float planted_gap(const GltfAnim *a, Vec3 pos, float yaw)
{
    static GltfPose free_pose, pose;
    static GltfMatrix world[GLTF_MODEL_MAX_JOINTS];
    GltfAnim free_limbs = *a;
    for (int i = 0; i < GLTF_ANIM_MAX_CHAINS; i++) free_limbs.chain[i].weight = 0.0f;
    gltf_anim_pose(&free_limbs, &g_rig, &g_file, &g_work, &free_pose);
    gltf_anim_pose(a, &g_rig, &g_file, &g_work, &pose);
    if (gltf_pose_world(&g_file, &free_pose, world, GLTF_MODEL_MAX_JOINTS) == 0) return 0.0f;
    bool down[2];
    for (int f = 0; f < 2; f++) down[f] = gltf_matrix_origin(&world[g_foot[f]]).y < 0.052f;   /* the clip's sole on its floor */
    if (gltf_pose_world(&g_file, &pose, world, GLTF_MODEL_MAX_JOINTS) == 0) return 0.0f;
    const Depth3Instance in = figure_at(pos, yaw);
    float gap = 0.0f;
    for (int f = 0; f < 2; f++) {
        const Vec3 ankle = to_world(&in, gltf_matrix_origin(&world[g_foot[f]]));
        if (down[f]) gap = SDL_max(gap, SDL_fabsf(ankle.y - 0.05f - ground(ankle.x, ankle.z)));
    }
    return gap;
}

/* ---- The rules ------------------------------------------------------------------------- */

/* Where the orb is when the figure is 'a' round the ring at 'clock' seconds: drifting ahead of it, inside the ring. */
static Vec3 orb_place(float a, float clock)
{
    const float o = a + ORB_LEAD + 0.5f * SDL_sinf(0.7f * clock);
    return vec3(ORB_RADIUS * SDL_cosf(o), 1.3f + 0.35f * SDL_sinf(1.1f * clock), ORB_RADIUS * SDL_sinf(o));
}

static void lab_anim_start(LabAnim *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->ready = load_figure();
    gltf_anim_init(&s->anim);
    s->pos = s->prev_pos = vec3(RING, 0.0f, 0.0f);
    s->orb = s->prev_orb = orb_place(0.0f, 0.0f);
    if (!s->ready) return;
    GltfAnim *a = &s->anim;
    gltf_anim_play(a, 0, g_walk, true, 0.0f);   /* the base: the walk, mixed towards the run by speed */
    a->layer[0].clip_b = g_run;
    a->layer[0].weight = 1.0f;
    gltf_anim_play(a, 1, g_aim, false, AIM_FADE);   /* the weapon up: over the arms alone, down at first */
    a->layer[1].mask = g_upper;
    a->layer[1].goal = 0.0f;
    for (int f = LEG_L; f <= LEG_R; f++) a->chain[f] = (GltfAnimGoal){ .weight = 1.0f, .goal = 1.0f };   /* feet always planted */
    for (int h = ARM_R; h <= ARM_L; h++) a->chain[h].fade = AIM_FADE;
    a->aim[0].fade = AIM_FADE;
    s->pos.y = place_goals(a, s->pos, s->yaw, s->orb, &g_work);
    s->prev_anim = s->anim;
}

/* The controls: FIRE walks or runs, ALT raises or lowers the weapon (its layer, its aim, its hands). */
static void controls(LabAnim *s, const LabTick *t)
{
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->run_goal = s->run_goal > 0.5f ? 0.0f : 1.0f;
        s->toggles++;
        lab_emit(t, EVT_LAB_PING, s->run_goal > 0.5f ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(t->in, ACTION_ALT)) {
        s->aiming = !s->aiming;
        s->toggles++;
        const float up = s->aiming ? 1.0f : 0.0f;
        s->anim.layer[1].goal = up;
        s->anim.aim[0].goal = up;
        s->anim.chain[ARM_R].goal = s->anim.chain[ARM_L].goal = up;
        lab_emit(t, EVT_LAB_PING, 2 + (s->aiming ? 1 : 0), (float)GAME_WIDTH * 0.5f);
    }
}

static void lab_anim_update(LabAnim *s, const LabTick *t)
{
    s->prev_anim = s->anim;
    s->prev_pos = s->pos;
    s->prev_yaw = s->yaw;
    s->prev_orb = s->orb;
    s->clock += t->dt;
    if (!s->ready) return;
    controls(s, t);
    s->run = s->run < s->run_goal ? SDL_min(s->run + RUN_RATE * t->dt, s->run_goal) : SDL_max(s->run - RUN_RATE * t->dt, s->run_goal);
    s->anim.layer[0].mix = s->run * s->run * (3.0f - 2.0f * s->run);   /* eased */
    /* Root motion: the clips' travel this tick, turned by the facing, is how far the figure goes. */
    const Vec3 moved = gltf_anim_step(&s->anim, &g_rig, &g_file, t->dt);
    const Depth3Instance in = figure_at(s->pos, s->yaw);
    const Vec3 step = vec3_add(vec3_scale(in.x, moved.x), vec3_scale(in.z, moved.z));
    s->pos.x += step.x;
    s->pos.z += step.z;
    s->travelled += vec3_length(moved);
    /* Steered round the ring: facing along it, turned back in when off it. */
    const float a = ring_angle(s->pos.x, s->pos.z), r = SDL_sqrtf(s->pos.x * s->pos.x + s->pos.z * s->pos.z);
    s->yaw = -a - STEER * (r - RING);
    if (s->yaw - s->prev_yaw > SDL_PI_F) s->prev_yaw += 2.0f * SDL_PI_F;   /* kept beside last tick's: no jump to draw */
    if (s->yaw - s->prev_yaw < -SDL_PI_F) s->prev_yaw -= 2.0f * SDL_PI_F;
    s->orb = orb_place(a, s->clock);
    /* The goals for this pose; the body rises or sinks towards its lower foot's ground. */
    const float stand = place_goals(&s->anim, s->pos, s->yaw, s->orb, &g_work);
    s->pos.y = s->pos.y < stand ? SDL_min(s->pos.y + RISE_RATE * t->dt, stand) : SDL_max(s->pos.y - SINK_RATE * t->dt, stand);
    (void)place_goals(&s->anim, s->pos, s->yaw, s->orb, &g_work);   /* the feet's targets for the height it now stands at */
    s->worst_gap = SDL_max(s->worst_gap, planted_gap(&s->anim, s->pos, s->yaw));
}

/* ---- Drawing ----------------------------------------------------------------------------- */

static Depth3Gltf g_figure;   /* the figure on the lit pass: drawing state */
static bool       g_made, g_drawable;

static void release_all(void)
{
    depth3_gltf_release(&g_figure);
    g_made = false;
}

static void make_all(Depth3 *d)
{
    g_made = true;
    g_drawable = g_ok && depth3_gltf_init(&g_figure, d, &g_file);
    (void)lab_gpu_on_release(release_all);
}

/* A box of half sizes 'h' along the axes 'x', 'y', 'z' (unit, square) round 'c'. */
static void draw_box(Depth3 *d, Vec3 c, const Vec3 axis[3], Vec3 h, Color colour, float glow)
{
    const float half[3] = { h.x, h.y, h.z };
    for (int a = 0; a < 3; a++) {
        const Vec3 u = axis[(a + 1) % 3], v = axis[(a + 2) % 3];
        const float hu = half[(a + 1) % 3], hv = half[(a + 2) % 3];
        for (int side = -1; side <= 1; side += 2) {
            const Vec3 n = vec3_scale(axis[a], (float)side);
            const Vec3 mid = vec3_add(c, vec3_scale(n, half[a]));
            Vec3 q[4];
            for (int k = 0; k < 4; k++) {
                const float su = (k == 1 || k == 2) ? hu : -hu, sv = k >= 2 ? hv : -hv;
                q[k] = vec3_add(mid, vec3_add(vec3_scale(u, su * (float)side), vec3_scale(v, sv)));
            }
            depth3_polygon(d, q, 4, n, colour, glow, DEPTH3_PATTERN_PLAIN);
        }
    }
}

/* The steps: each arc a slab in pieces, its top and its two curved sides and ends. */
static void draw_steps(Depth3 *d)
{
    for (int i = 0; i < LAB_ANIM_STEPS; i++) {
        const float h = STEPS[i][2];
        for (int k = 0; k < LAB_ANIM_ARC_PIECES; k++) {
            const float a0 = STEPS[i][0] + (STEPS[i][1] - STEPS[i][0]) * (float)k / (float)LAB_ANIM_ARC_PIECES;
            const float a1 = STEPS[i][0] + (STEPS[i][1] - STEPS[i][0]) * (float)(k + 1) / (float)LAB_ANIM_ARC_PIECES;
            const Vec3 d0 = vec3(SDL_cosf(a0), 0, SDL_sinf(a0)), d1 = vec3(SDL_cosf(a1), 0, SDL_sinf(a1));
            const Vec3 i0 = vec3_scale(d0, BAND_IN), i1 = vec3_scale(d1, BAND_IN), o0 = vec3_scale(d0, BAND_OUT), o1 = vec3_scale(d1, BAND_OUT);
            const Vec3 up = vec3(0, h, 0);
            const Vec3 top[4] = { vec3_add(i0, up), vec3_add(i1, up), vec3_add(o1, up), vec3_add(o0, up) };
            depth3_polygon(d, top, 4, vec3(0, 1, 0), STEP, 0.0f, DEPTH3_PATTERN_PANELS);
            const Vec3 outer[4] = { o0, vec3_add(o0, up), vec3_add(o1, up), o1 };
            depth3_polygon(d, outer, 4, vec3_lerp(d0, d1, 0.5f), STEP, 0.0f, DEPTH3_PATTERN_PLAIN);
            const Vec3 inner[4] = { i0, i1, vec3_add(i1, up), vec3_add(i0, up) };
            depth3_polygon(d, inner, 4, vec3_scale(vec3_lerp(d0, d1, 0.5f), -1.0f), STEP, 0.0f, DEPTH3_PATTERN_PLAIN);
        }
        for (int e = 0; e < 2; e++) {   /* the two ends, facing round the ring */
            const float a = STEPS[i][e];
            const Vec3 dir = vec3(SDL_cosf(a), 0, SDL_sinf(a)), round = vec3(-SDL_sinf(a) * (e == 0 ? -1.0f : 1.0f), 0, SDL_cosf(a) * (e == 0 ? -1.0f : 1.0f));
            const Vec3 in0 = vec3_scale(dir, BAND_IN), out0 = vec3_scale(dir, BAND_OUT), up = vec3(0, h, 0);
            const Vec3 end[4] = { in0, out0, vec3_add(out0, up), vec3_add(in0, up) };
            depth3_polygon(d, end, 4, round, STEP, 0.0f, DEPTH3_PATTERN_PLAIN);
        }
    }
}

/* The figure posed for the moment drawn, and the weapon on its spine when it shows. */
static void draw_figure(const LabAnim *s, Depth3 *d, float alpha)
{
    static GltfAnim now;
    static GltfPose pose;
    static GltfMatrix world[GLTF_MODEL_MAX_JOINTS];
    gltf_anim_lerp(&s->prev_anim, &s->anim, alpha, &now);
    const Vec3 pos = vec3_lerp(s->prev_pos, s->pos, alpha), orb = vec3_lerp(s->prev_orb, s->orb, alpha);
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    (void)place_goals(&now, pos, yaw, orb, &g_draw_work);
    gltf_anim_pose(&now, &g_rig, &g_file, &g_draw_work, &pose);
    const Depth3Instance in = figure_at(pos, yaw);
    depth3_gltf_draw_posed(d, &g_figure, &in, depth3_gltf_put_pose(d, &g_file, &pose), pose.weights);
    const float up = now.layer[1].weight;
    if (up < 0.05f || gltf_pose_world(&g_file, &pose, world, GLTF_MODEL_MAX_JOINTS) == 0) return;
    const GltfMatrix *spine = &world[g_spine];
    Vec3 axis[3];
    const Vec3 ref[3] = { vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1) };
    for (int k = 0; k < 3; k++) {
        const Vec3 m = vec3_normalise(gltf_matrix_dir(spine, ref[k]), ref[k]);
        axis[k] = vec3_normalise(vec3_sub(to_world(&in, m), in.pos), ref[k]);
    }
    const Vec3 centre = to_world(&in, gltf_matrix_point(spine, vec3_add(GUN, vec3(0, 0.02f, 0.12f))));
    draw_box(d, centre, axis, vec3(0.03f * up, 0.05f * up, 0.3f * up), GUN_COLOUR, 0.0f);
}

static void draw_scene(const LabAnim *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!g_made) make_all(d);
    if (!depth3_begin(d, r)) return;
    const Vec3 pos = vec3_lerp(s->prev_pos, s->pos, alpha), orb = vec3_lerp(s->prev_orb, s->orb, alpha);
    if (g_drawable) draw_figure(s, d, alpha);
    else draw_box(d, vec3(pos.x, 0.9f, pos.z), (const Vec3[3]){ { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }, vec3(0.2f, 0.9f, 0.2f), STANDIN, 0.0f);
    const Vec3 axes[3] = { vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1) };
    draw_box(d, orb, axes, vec3(0.09f, 0.09f, 0.09f), ORB_COLOUR, 2.0f);
    draw_steps(d);
    depth3_end_casters(d);   /* the floor only receives shadows */
    const Vec3 floor[4] = {
        { -FLOOR_HALF, 0.0f, -FLOOR_HALF }, { FLOOR_HALF, 0.0f, -FLOOR_HALF },
        { FLOOR_HALF, 0.0f, FLOOR_HALF }, { -FLOOR_HALF, 0.0f, FLOOR_HALF },
    };
    depth3_polygon(d, floor, 4, vec3(0.0f, 1.0f, 0.0f), FLOOR, 0.0f, DEPTH3_PATTERN_GRATING);
    depth3_add_light(d, &(Depth3Lamp){ .light = { orb, 6.0f, ORB_LIGHT } });
    /* The camera: outside the ring, a little ahead of the figure, looking back at it. */
    const float a = ring_angle(pos.x, pos.z) + EYE_AHEAD;
    const Vec3 look = vec3(pos.x, pos.y + 1.0f, pos.z), eye_flat = vec3(SDL_cosf(a) * (RING + EYE_DIST), 0.0f, SDL_sinf(a) * (RING + EYE_DIST));
    const float view_yaw = SDL_atan2f(look.x - eye_flat.x, look.z - eye_flat.z);
    const Basis3 view = basis3_from_yaw_pitch_roll(view_yaw, EYE_PITCH, 0.0f);
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = vec3_sub(look, vec3_scale(view.forward, EYE_DIST));
    scene.view = view;
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.fog_density = 0.004f;
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabAnim *s, Renderer *r, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    char line[200];
    if (!drawn) SDL_snprintf(line, sizeof line, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    else if (!s->ready) SDL_snprintf(line, sizeof line, "MODELS/FIGURE.GLB COULD NOT BE READ: A VECTOR BOX STANDS IN");
    else SDL_snprintf(line, sizeof line, "%s (MIX %.2f)   WEAPON %s   %.1f M BY ROOT MOTION", s->run_goal > 0.5f ? "RUNNING" : "WALKING",
                      (double)s->anim.layer[0].mix, s->aiming ? "UP, AIMED AT THE ORB" : "DOWN", (double)s->travelled);
    lab_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    lab_text(r, "FIRE: WALK / RUN   ALT: WEAPON UP / DOWN   FEET ON THE STEPS BY IK",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_anim_draw(const LabAnim *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_scene(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);
}

static void lab_anim_bot(const LabAnim *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_ALT] = (tick % 300) == 90;    /* the weapon up and down every 5 s */
    in->down[ACTION_FIRE] = (tick % 420) == 330;  /* walk and run in turn every 7 s */
}

/* ---- The lab's own checks ---------------------------------------------------------------- */

/* The figure of 's' posed with everything on: its feet not in the ground, its spine aimed, its hands on the grips. */
static void check_pose(const LabAnim *s)
{
    static GltfAnim a;
    static GltfPose pose, before;
    static GltfMatrix world[GLTF_MODEL_MAX_JOINTS];
    a = s->anim;
    a.aim[0].weight = a.chain[ARM_R].weight = a.chain[ARM_L].weight = a.layer[1].weight = 1.0f;
    (void)place_goals(&a, s->pos, s->yaw, s->orb, &g_work);
    const Depth3Instance in = figure_at(s->pos, s->yaw);
    GltfAnim unaimed = a;
    unaimed.aim[0].weight = 0.0f;
    gltf_anim_pose(&unaimed, &g_rig, &g_file, &g_work, &before);
    CHECK(gltf_pose_world(&g_file, &before, world, GLTF_MODEL_MAX_JOINTS) > 0);
    const Vec3 at = gltf_matrix_origin(&world[g_spine]), want = vec3_normalise(vec3_sub(a.aim[0].target, at), vec3(0, 0, 1));
    const float off_before = SDL_acosf(SDL_clamp(vec3_dot(vec3_normalise(gltf_matrix_dir(&world[g_spine], vec3(0, 0, 1)), want), want), -1.0f, 1.0f));
    gltf_anim_pose(&a, &g_rig, &g_file, &g_work, &pose);
    CHECK(gltf_pose_world(&g_file, &pose, world, GLTF_MODEL_MAX_JOINTS) > 0);
    const float off = SDL_acosf(SDL_clamp(vec3_dot(vec3_normalise(gltf_matrix_dir(&world[g_spine], vec3(0, 0, 1)), want), want), -1.0f, 1.0f));
    CHECK(off <= SDL_max(off_before - AIM_LIMIT, 0.0f) + 0.02f);
    for (int f = 0; f < 2; f++) {   /* no foot in the ground under it (to a centimetre) */
        const Vec3 ankle = to_world(&in, gltf_matrix_origin(&world[g_foot[f]]));
        CHECK(ankle.y >= ground(ankle.x, ankle.z) + 0.04f);
    }
    const int hand_r = gltf_model_joint(&g_file, "hand_r"), hand_l = gltf_model_joint(&g_file, "hand_l");
    CHECK(vec3_length(vec3_sub(gltf_matrix_origin(&world[hand_r]), a.chain[ARM_R].target)) < 0.01f);
    CHECK(vec3_length(vec3_sub(gltf_matrix_origin(&world[hand_l]), a.chain[ARM_L].target)) < 0.01f);
}

/* The ANIMATION lab's own checks: the figure was read and went round by root motion, the bot walked,
 * ran and aimed, and its pose at the end holds what the lab promises. */
static void lab_anim_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("anim"), 3, LAB_TEST_TICKS);
    const LabAnim *s = LAB_AS(LabAnim, &run.state);
    CHECK(s->ready);
    if (!s->ready) return;
    CHECK(s->travelled > 0.9f * GLTF_SAMPLE_WALK_TRAVEL * 10.0f / GLTF_SAMPLE_WALK_TIME);   /* at least walking pace */
    CHECK(s->toggles >= 2 && run.events_dropped == 0);
    const float r = SDL_sqrtf(s->pos.x * s->pos.x + s->pos.z * s->pos.z);
    CHECK(SDL_fabsf(r - RING) < 0.3f && s->pos.y >= 0.0f && s->pos.y <= 0.24f);   /* on the ring, on the ground */
    CHECK(s->worst_gap < 0.01f);   /* a planted foot on its ground to a centimetre, up and down the steps (4 mm seen) */
    check_pose(s);
}

/* ---- Registration: this file is the whole lab ------------------------------------------------ */
LAB_DEFINE(anim, LabAnim, "ANIMATION", "LAYERS, MASKS, IK AND ROOT MOTION. FIRE: WALK / RUN  ALT: WEAPON UP", "lit", lab_anim_check);
