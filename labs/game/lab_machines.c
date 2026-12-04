/* =============================================================================
 * game/lab_machines.c: the MACHINES lab, the five rigs of rigid parts at work
 *
 * The lab of render3d/mech3d.h. On a concrete floor: a WALKER strides round
 * one loop and a CRAWLER scuttles round another, their feet planted while
 * the body passes over them (the phase runs with the distance walked); a
 * TURRET stands between them; a DRONE circles overhead, nose down and
 * banked into its turn; a STRIDER paces a wide loop behind them all. A
 * small glowing TARGET drifts about the middle: every machine turns its
 * head, torso or guns to it, fires at it in its own rhythm (the recoil, the
 * flash, a bolt from its muzzle along its aim), and now and then is hit
 * (the flinch, the flash of a hit); the crawler also throws its hull forward in a blow from close now and then
 * (mech3_pose_strike).
 *
 * FIRE: a blast. Every machine flies apart into its rigid parts
 * (mech3_burst: the frames of the moment it died, each part tumbling on
 * its own, and each comes to rest on the floor under where it lands: a low
 * LEDGE beyond the turret is a floor of its own, through the burst's floor
 * callback); a few seconds later they are whole again. ALT: the armour's
 * SKIN on and off (on: a textured surface laid in each part's own frame,
 * tinted by the armour's colour, and the machines' WEAR: about half of the
 * parts wear a second surface and tint, chosen by the machine's seed; off:
 * flat colour with a shine).
 * W or S: each machine's hit box and muzzle points, off and on.
 *
 * Named views for pictures (PERDIA_VIEW, Debug builds: core/snap.h):
 * walker, crawler, turret, drone, strider (a camera that follows the rig,
 * three quarters from its front), the same with -side (walker-side: square
 * to its side) or -face (from in front of its eye, wherever it has turned
 * to), far (the four small ones from 20 m).
 *
 * The state is a clock and a few switches; where each machine is and what
 * it is doing are functions of the clock, so the draw side needs nothing
 * else.
 *
 * Three parts:
 *   the RULES (start, update): a clock, the moment of the blast, switches.
 *   the STAGE: for each machine, WHERE it is at the clock (a point on its
 *     loop and the way it faces), its POSE (the walk's phase from the
 *     distance walked, the aim at the target, a shot and a flinch in their
 *     rhythms), then its frames, drawn whole, or thrown apart from the
 *     frames of the moment of the blast.
 *   the DRAW: the stage through the labs' lit pass, a camera, the HUD.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/depth3d.h"
#include "render3d/math3d.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/snap.h"   /* snap_view_is: the named cameras */
#include "render/font.h"
#include "render3d/depth3d_lights.h"
#include "render3d/depth3d_surface.h"
#include "render3d/mech3d.h"
#include "game/labs_gpu.h"
#include "game/lab_surface.h"   /* the baked surfaces every lab shares */

typedef struct LabMachines {
    float clock, prev_clock;   /* seconds the machines have been at work (prev_: last tick's, for a smooth draw) */
    float bang;                /* the clock's value at the blast; below 0: none, the machines are whole */
    bool  skinned;             /* the armour wears its surface (ALT) */
    bool  boxes;               /* the hit boxes and muzzle points are drawn (W or S) */
    bool  pushed;              /* W or S was held last tick: the switch acts once a push */
    int   blasts;              /* how many times FIRE blew them apart (the tests read it) */
    int   switches;            /* how many times ALT or W / S switched something */
} LabMachines;

/* Starts the lab: the clock at 0, the machines whole, no skin, no boxes. */
static void lab_machines_start(LabMachines *s, Uint64 seed);

/* One tick: the clock runs on; FIRE blasts the machines apart (they are
 * whole again after a few seconds); ALT switches the skin, W or S the boxes. */
static void lab_machines_update(LabMachines *s, const LabTick *t);

/* The machines through the labs' lit pass (nothing 3D without a GPU), then the HUD. */
static void lab_machines_draw(const LabMachines *s, Renderer *r, float alpha, float time);

/* Lets them work; the skin on at 6 s, a blast at 11 s. */
static void lab_machines_bot(const LabMachines *s, Input *in, Uint64 tick);

/* Draws the floor and the five machines at 'clock' into 'd', a pass in a
 * frame: 'since_bang' the seconds since the blast (below 0: whole),
 * 'skinned' and 'boxes' as the state's, 'eye' where the camera is (the
 * bolts are turned to it). The lab's own drawing, and what a test counts
 * on a collecting pass. */
static void lab_machines_stage(Depth3 *d, float clock, float since_bang, bool skinned, bool boxes, Vec3 eye);

/* The lab's numbers: metres, seconds and radians. */
static const float FLOOR_HALF    = 40.0f;
static const float LEDGE_HEIGHT  = 0.5f;     /* a low slab beyond the turret: the floor a blast's parts may land on instead of the concrete */
static const float LEDGE_X       = 3.5f;     /* its half width, and the z it spans */
static const float LEDGE_Z0      = 5.5f, LEDGE_Z1 = 9.0f;
static const float REBUILD_AFTER = 5.0f;     /* seconds after a blast the machines are whole again */
static const float BLAST_FORCE   = 5.0f;     /* metres a second the parts fly at */
static const float SHOT_TIME     = 0.4f;     /* seconds a shot's recoil lasts */
static const float HIT_TIME      = 0.45f;    /* ... and a flinch */
static const float STRIKE_TIME   = 0.6f;     /* ... and the crawler's blow from close (mech3_pose_strike) */
static const float STRIKE_EVERY  = 3.1f;
static const float BOLT_LENGTH   = 5.0f;
static const float SKY_HALF      = 800.0f;
static const float HUD_X         = 40.0f;
static const float HUD_Y         = 930.0f;
static const float HUD_SIZE      = 20.0f;
static const float HUD_STEP      = 34.0f;

enum { CONCRETE = 3, METAL = 4, PLATING = 5 };   /* the shared surfaces' numbers (game/lab_surface.c) */
enum { WALKER, CRAWLER, TURRET, DRONE, STRIDER, MACHINES };

/* One machine's loop and rhythms. A radius of 0: it stands at its centre. */
typedef struct Loop {
    Vec3  centre;
    float radius, speed;     /* the loop, and the metres a second it goes round it */
    float shot_every;        /* seconds between shots ... */
    float shot_at;           /* ... the first after this many */
    float hit_every;         /* seconds between the hits it takes */
} Loop;

static const Loop LOOPS[MACHINES] = {
    [WALKER]  = { { -4.2f, 0.0f, 0.5f }, 2.6f, 1.5f, 1.7f, 0.3f, 6.5f },
    [CRAWLER] = { { 3.6f, 0.0f, -1.0f }, 2.0f, 1.1f, 2.3f, 1.0f, 7.5f },
    [TURRET]  = { { 0.0f, 0.0f, 3.2f }, 0.0f, 0.0f, 1.1f, 0.6f, 9.0f },
    [DRONE]   = { { 0.0f, 2.6f, 0.5f }, 4.6f, 2.2f, 1.9f, 1.4f, 8.0f },
    [STRIDER] = { { 0.0f, 0.0f, 17.0f }, 7.0f, 1.6f, 3.1f, 2.0f, 11.0f },
};

static const Color WHITE      = { 1.0f, 1.0f, 1.0f, 1.0f };
static const Color TARGET     = { 0.4f, 1.0f, 0.5f, 1.0f };
static const Color GLASS      = { 0.3f, 0.9f, 1.0f, 1.0f };
static const Color LAMP_COLOR = { 0.8f, 0.72f, 0.6f, 1.0f };
static const Color FLOOR_TINT = { 0.5f, 0.5f, 0.52f, 1.0f };   /* a darker floor: pale machines read against it */
static const Color HUD_TEXT   = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_machines_start(LabMachines *s, Uint64 seed)
{
    (void)seed;   /* no randomness here: the blast's is a fixed seed a machine */
    s->bang = -1.0f;
}

static void lab_machines_update(LabMachines *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_clock = s->clock;
    s->clock += t->dt;
    if (s->bang >= 0.0f && s->clock - s->bang > REBUILD_AFTER) s->bang = -1.0f;
    if (input_pressed(in, ACTION_FIRE) && s->bang < 0.0f) {
        s->bang = s->clock;
        s->blasts++;
        lab_emit(t, EVT_LAB_BOOM, s->blasts, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->skinned = !s->skinned;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->skinned ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    const bool push = in->move_y != 0.0f || in->axis[AXIS_MOVE_Y] != 0.0f;   /* an axis: acts when the push begins */
    if (push && !s->pushed) {
        s->boxes = !s->boxes;
        s->switches++;
    }
    s->pushed = push;
}

/* ---- The stage ------------------------------------------------------------------- */

/* The target every machine aims at: drifting about over the middle. */
static Vec3 target_at(float clock)
{
    return vec3(3.0f * SDL_sinf(clock * 0.5f), 1.5f + 0.9f * SDL_sinf(clock * 0.9f), 0.5f + 2.2f * SDL_cosf(clock * 0.37f));
}

/* Machine 'which' at 'clock': its root frame, and (out, may be NULL) the metres it has gone round its loop. */
static Frame3 root_at(int which, float clock, float *walked)
{
    const Loop *l = &LOOPS[which];
    const float gone = l->speed * clock;
    if (walked != NULL) *walked = gone;
    if (l->radius <= 0.0f) return frame3_yaw(l->centre, 0.0f);
    const float a = gone / l->radius;
    /* Round the centre; it faces the way it goes: a quarter turn on from the angle it stands at. */
    return frame3_yaw(vec3_add(l->centre, vec3(SDL_sinf(a) * l->radius, 0.0f, SDL_cosf(a) * l->radius)), a + SDL_PI_F * 0.5f);
}

/* 0..1 through the shot (or flinch) of a rhythm 'every' seconds long that began 'at'; above 1 between two. */
static float beat(float clock, float every, float at, float lasts)
{
    const float since = clock - at;
    if (since < 0.0f) return 2.0f;
    return (since - every * SDL_floorf(since / every)) / lasts;
}

/* What 'base' becomes with machine 'which''s shot and flinch at 'clock'; '*hurt' (out) the flash of the hit. */
static Mech3Pose with_rhythms(int which, float clock, Mech3Pose base, float *hurt)
{
    const Loop *l = &LOOPS[which];
    Mech3Pose p = mech3_pose_fire(base, beat(clock, l->shot_every, l->shot_at, SHOT_TIME));
    if (which == CRAWLER) {   /* it throws its hull forward at the target now and then */
        const float blow = beat(clock, STRIKE_EVERY, 1.8f, STRIKE_TIME);
        if (blow <= 1.0f) p = mech3_pose_strike(p, blow);
    }
    const float hit = beat(clock, l->hit_every, l->hit_every * 0.6f, HIT_TIME);
    if (hit <= 1.0f) p = mech3_pose_hurt(p, hit);
    *hurt = hit <= 1.0f ? 1.0f - hit : 0.0f;
    return p;
}

/* Every machine's look and proportions, the same each frame: made once a call, changed by the switches. */
typedef struct Kit {
    Mech3Walker  walker;
    Mech3Crawler crawler;
    Mech3Turret  turret;
    Mech3Drone   drone;
    Mech3Strider strider;
} Kit;

static void kit_skin(Mech3Look *look, bool skinned, Uint32 seed)
{
    look->seed = seed;
    if (!skinned) return;
    look->surface = PLATING;
    look->surface_metal = 0;
    look->surface_size = 0.6f;
    /* WEAR: about half of the parts (picked by the seed and the part's number) wear the second surface, in a bluer tint. */
    look->surface_worn = METAL;
    look->wear = 0.5f;
    look->tint_worn = (Color){ 0.75f, 0.9f, 1.25f, 1.0f };
}

static Kit kit_make(bool skinned)
{
    Kit k = { mech3_walker_default(), mech3_crawler_default(), mech3_turret_default(), mech3_drone_default(), mech3_strider_default() };
    kit_skin(&k.walker.look, skinned, 3u);
    kit_skin(&k.crawler.look, skinned, 5u);
    kit_skin(&k.turret.look, skinned, 7u);
    kit_skin(&k.drone.look, skinned, 11u);
    kit_skin(&k.strider.look, skinned, 13u);
    if (skinned) k.strider.look.surface_size = 2.0f;   /* a hull's plates are larger than a walker's */
    return k;
}

/* Machine 'which''s frames at 'clock' into '*fr', its root into '*root' (out), the hit's flash into its look. */
static void frames_at(Kit *k, int which, float clock, Mech3Frames *fr, Frame3 *root)
{
    float walked, hurt;
    *root = root_at(which, clock, &walked);
    const Vec3 target = target_at(clock);
    const float turns = 2.0f * SDL_PI_F;
    Mech3Pose p;
    switch (which) {
    case WALKER:
        p = with_rhythms(which, clock, mech3_pose_walk(walked * turns / k->walker.cycle, 1.0f), &hurt);
        mech3_walker_aim(root, &k->walker, &p, target);
        k->walker.look.hurt = hurt;
        mech3_walker_frames(root, &k->walker, &p, fr);
        break;
    case CRAWLER:
        p = with_rhythms(which, clock, mech3_pose_walk(walked * turns / k->crawler.cycle, 1.0f), &hurt);
        mech3_crawler_aim(root, &k->crawler, &p, target);
        k->crawler.look.hurt = hurt;
        mech3_crawler_frames(root, &k->crawler, &p, fr);
        break;
    case TURRET:
        p = with_rhythms(which, clock, mech3_turret_idle(&k->turret, clock), &hurt);
        mech3_turret_aim(root, &k->turret, &p, target);
        k->turret.look.hurt = hurt;
        mech3_turret_frames(root, &k->turret, &p, fr);
        break;
    case DRONE:
        p = with_rhythms(which, clock, mech3_pose_hover(clock, 0.45f, 0.7f), &hurt);   /* going ahead, sliding into its turn */
        mech3_drone_aim(root, &k->drone, &p, target);
        k->drone.look.hurt = hurt;
        mech3_drone_frames(root, &k->drone, &p, fr);
        break;
    case STRIDER:
    default:
        p = with_rhythms(which, clock, mech3_pose_walk(walked * turns / k->strider.cycle, 1.0f), &hurt);
        mech3_strider_aim(root, &k->strider, &p, target);
        k->strider.look.hurt = hurt;
        mech3_strider_frames(root, &k->strider, &p, fr);
        break;
    }
}

static void draw_frames(Depth3 *d, const Kit *k, int which, const Mech3Frames *fr)
{
    switch (which) {
    case WALKER:  mech3_walker_draw(d, &k->walker, fr); break;
    case CRAWLER: mech3_crawler_draw(d, &k->crawler, fr); break;
    case TURRET:  mech3_turret_draw(d, &k->turret, fr); break;
    case DRONE:   mech3_drone_draw(d, &k->drone, fr); break;
    case STRIDER:
    default:      mech3_strider_draw(d, &k->strider, fr); break;
    }
}

static Props3Solid box_of(const Kit *k, int which)
{
    switch (which) {
    case WALKER:  return mech3_walker_box(&k->walker);
    case CRAWLER: return mech3_crawler_box(&k->crawler);
    case TURRET:  return mech3_turret_box(&k->turret);
    case DRONE:   return mech3_drone_box(&k->drone);
    case STRIDER:
    default:      return mech3_strider_box(&k->strider);
    }
}

/* A machine's hit box as glass, a small bright gem on its eye and on each muzzle. */
static void draw_box(Depth3 *d, const Kit *k, int which, const Frame3 *root, const Mech3Frames *fr)
{
    const Props3Solid solid = box_of(k, which);
    Vec3 lo, hi;
    props3_solid_box(root, &solid, &lo, &hi);
    depth3_set_see_through(d, 0.75f);
    shape_box(d, vec3_lerp(lo, hi, 0.5f), vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), vec3_scale(vec3_sub(hi, lo), 0.5f), (Paint){ GLASS, 0.12f });
    depth3_set_see_through(d, 0.0f);
    const float size = which == STRIDER ? 0.12f : 0.035f;
    const Vec3 h = vec3(size, size, size);
    shape_box(d, fr->eye, vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), h, (Paint){ WHITE, 1.2f });
    for (int i = 0; i < fr->muzzles; i++) shape_box(d, fr->muzzle[i], vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), h, (Paint){ TARGET, 1.2f });
}

/* The floor under a point of the burst's pieces: the ledge's top for a point over it that is not below that top, else the concrete.
 * (A Mech3Floor: render3d/mech3d.h; 'user' is not used.) */
static float lab_floor(Vec3 at, const void *user)
{
    (void)user;
    const bool over = SDL_fabsf(at.x) < LEDGE_X && at.z > LEDGE_Z0 && at.z < LEDGE_Z1;
    return (over && at.y >= LEDGE_HEIGHT - 0.05f) ? LEDGE_HEIGHT : 0.0f;
}

/* The floor (surfaced, laid by the world), the ledge and the target. */
static void draw_ground(Depth3 *d, float clock)
{
    const float x = FLOOR_HALF;
    const Vec3 ground[4] = { vec3(-x, 0, -x), vec3(x, 0, -x), vec3(x, 0, x), vec3(-x, 0, x) };
    depth3_set_surface(d, CONCRETE);
    depth3_polygon(d, ground, 4, vec3(0, 1, 0), FLOOR_TINT, 0.0f, DEPTH3_PATTERN_GRATING);
    depth3_set_surface(d, 0);
    const Frame3 ledge = frame3_yaw(vec3(0, 0, 0.5f * (LEDGE_Z0 + LEDGE_Z1)), 0.0f);
    shape_box_in(d, &ledge, vec3(0, LEDGE_HEIGHT * 0.5f, 0), vec3(LEDGE_X, LEDGE_HEIGHT * 0.5f, 0.5f * (LEDGE_Z1 - LEDGE_Z0)), (Paint){ FLOOR_TINT, 0 });
    const Frame3 gem = frame3_turn(frame3_yaw(target_at(clock), clock * 2.0f), 0.6f, 0.0f, 0.6f);
    shape_box_in(d, &gem, vec3(0, 0, 0), vec3(0.07f, 0.07f, 0.07f), (Paint){ TARGET, 1.3f });
}

static void lab_machines_stage(Depth3 *d, float clock, float since_bang, bool skinned, bool boxes, Vec3 eye)
{
    Kit kit = kit_make(skinned);
    draw_ground(d, clock);
    for (int which = 0; which < MACHINES; which++) {
        Mech3Frames fr;
        Frame3 root;
        if (since_bang >= 0.0f) {
            /* Thrown apart: the frames of the moment of the blast, each part on its own way since. */
            Mech3Frames whole;
            frames_at(&kit, which, clock - since_bang, &whole, &root);
            mech3_burst(&whole, &fr, whole.centre, 17u + (Uint32)which, since_bang, BLAST_FORCE * (which == STRIDER ? 2.2f : 1.0f), lab_floor, NULL);
            draw_frames(d, &kit, which, &fr);
            continue;
        }
        frames_at(&kit, which, clock, &fr, &root);
        draw_frames(d, &kit, which, &fr);
        if (boxes) draw_box(d, &kit, which, &root, &fr);
        if (fr.fire <= 0.25f) continue;
        for (int i = 0; i < fr.muzzles; i++) {   /* a bolt from each muzzle, along the aim */
            const float len = BOLT_LENGTH * (which == STRIDER ? 3.0f : 1.0f), from = len * (1.0f - fr.fire);
            const Vec3 a = vec3_add(fr.muzzle[i], vec3_scale(fr.aim, from)), b = vec3_add(a, vec3_scale(fr.aim, len * 0.35f));
            shape_streak(d, a, b, 0.015f, 0.03f, eye, (Paint){ { 1.0f, 0.7f, 0.3f, 1.0f }, 2.5f });
        }
    }
}

/* ---- The draw side ----------------------------------------------------------- */

/* The camera: the lab's own, or one that follows a machine (the named views). */
static void place_camera(Depth3Scene *scene, float clock)
{
    static const char *const NAMES[MACHINES] = { "walker", "crawler", "turret", "drone", "strider" };
    static const char *const SIDES[MACHINES] = { "walker-side", "crawler-side", "turret-side", "drone-side", "strider-side" };
    static const char *const FACES[MACHINES] = { "walker-face", "crawler-face", "turret-face", "drone-face", "strider-face" };
    static const float FACE_FROM[MACHINES] = { 3.6f, 2.4f, 3.0f, 1.8f, 13.0f };   /* metres in front of its eye, for -face */
    /* Where the camera stands, in the machine's own frame (x to its right, z ahead of it): three quarters
     * from its front, or square to its side; and how far above its root it looks. */
    static const Vec3 FRONT[MACHINES] = { { 2.2f, 1.5f, 3.4f }, { 1.6f, 1.2f, 2.4f }, { 1.5f, 1.3f, 2.6f }, { 1.0f, 0.5f, 1.9f }, { 8.0f, 2.0f, 14.0f } };
    static const Vec3 SIDE[MACHINES] = { { 4.2f, 1.1f, 0.2f }, { 3.0f, 0.7f, 0.2f }, { 3.0f, 1.0f, 0.0f }, { 2.2f, 0.2f, 0.0f }, { 17.0f, 2.5f, 1.0f } };
    static const float LOOK_UP[MACHINES] = { 1.05f, 0.35f, 0.6f, 0.0f, 3.2f };
    depth3_look_at(scene, vec3(0.0f, 3.0f, -11.5f), vec3(0.0f, 2.0f, 5.0f), vec3(0, 1, 0));
    if (snap_view_is("far")) depth3_look_at(scene, vec3(0.0f, 1.7f, -19.0f), vec3(0.0f, 1.5f, 1.0f), vec3(0, 1, 0));
    for (int which = 0; which < MACHINES; which++) {
        const bool side = snap_view_is(SIDES[which]), face = snap_view_is(FACES[which]);
        if (!side && !face && !snap_view_is(NAMES[which])) continue;
        Frame3 root = root_at(which, clock, NULL);
        const Vec3 look = vec3_add(root.o, vec3(0, LOOK_UP[which], 0));
        if (face) {
            /* In front of its eye, a little off the line it looks along: its face, wherever it has turned to. */
            Kit kit = kit_make(false);
            Mech3Frames fr;
            frames_at(&kit, which, clock, &fr, &root);
            const Vec3 ahead = vec3_normalise(vec3(fr.aim.x, 0.0f, fr.aim.z), root.z), across = vec3(ahead.z, 0.0f, -ahead.x);
            const Vec3 from = vec3_add(fr.eye, vec3_add(vec3_scale(ahead, FACE_FROM[which]), vec3_scale(across, FACE_FROM[which] * 0.35f)));
            depth3_look_at(scene, vec3(from.x, SDL_max(from.y - 0.2f, 0.3f), from.z), vec3_lerp(look, fr.eye, 0.5f), vec3(0, 1, 0));
            continue;
        }
        depth3_look_at(scene, frame3_point(&root, side ? SIDE[which] : FRONT[which]), look, vec3(0, 1, 0));
    }
}

static void draw_world(const LabMachines *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    lab_surface_load(d, false);
    if (!depth3_begin(d, r)) return;
    const float clock = s->prev_clock + (s->clock - s->prev_clock) * alpha;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.sky_cube = 128;
    scene.fog_density = 0.003f;
    scene.fov_x = 1.2f;
    place_camera(&scene, clock);
    lab_machines_stage(d, clock, s->bang >= 0.0f ? clock - s->bang : -1.0f, s->skinned, s->boxes, scene.eye);
    depth3_add_light(d, &(Depth3Lamp){ .light = { vec3(5.0f * SDL_cosf(clock * 0.6f), 5.0f, 1.0f + 4.0f * SDL_sinf(clock * 0.6f)), 16.0f, LAMP_COLOR } });
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabMachines *s, Renderer *r, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    const char *first = !drawn ? "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN"
                      : s->bang >= 0.0f ? "BLOWN APART: EVERY RIGID PART TUMBLES ON ITS OWN FROM WHERE IT WAS (MECH3 BURST)"
                      : s->skinned ? "WALKER - CRAWLER - TURRET - DRONE - STRIDER: ARMOUR SKINNED, HALF THE PARTS WORN, THE PICTURES RIDE WITH EACH PART"
                                   : "WALKER - CRAWLER - TURRET - DRONE - STRIDER: FEET PLANT, HEADS AND GUNS TURN TO THE GREEN TARGET";
    font_draw_text(r, first, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "FIRE: BLOW THEM APART   ALT: ARMOUR SKIN (AND WEAR) OFF / ON   W: HIT BOXES, EYES AND MUZZLES",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_machines_draw(const LabMachines *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_machines_bot(const LabMachines *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 t = tick % 1200;   /* every 20 s */
    in->down[ACTION_ALT] = (t >= 360 && t < 363) || (t >= 1080 && t < 1083);     /* the skin on from 6 s to 18 s */
    in->down[ACTION_FIRE] = t >= 660 && t < 663;                                  /* the blast at 11 s; whole again at 16 s */
    in->axis[AXIS_MOVE_Y] = ((t >= 480 && t < 483) || (t >= 570 && t < 573)) ? -1.0f : 0.0f;   /* the boxes from 8 s to 9.5 s */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(machines, LabMachines, "MACHINES", "FIVE RIGS OF RIGID PARTS: WALKER CRAWLER TURRET DRONE STRIDER. FIRE: BLOW THEM APART  ALT: SKIN  W: BOXES", "world", NULL);
