/* =============================================================================
 * game/lab_units.c: the UNITS lab, a turret and a drone against a target that moves
 *
 * The lab of systems/units3d.h. On a concrete floor stands a square PILLAR; a
 * green TARGET walks a ring round it. A TURRET stands at one end of the floor
 * and a DRONE hovers at the other. While a unit sees no one it idles (the
 * turret sweeps from side to side, the drone hangs); when the target comes
 * into its sight, with a clear line (the pillar hides it now and then), it
 * is SPOTTED: the turret turns to it and fires BURSTS of three, the drone
 * flies to its stand-off distance and hover height, drifting round, and fires
 * single bolts. Every shot is a FIRE event with its muzzle and aim; the lab
 * draws a bolt along it and counts the ones that find the target.
 *
 * FIRE: hits both units (a hit wakes an idle one; enough of them destroy it;
 * the destroyed are rebuilt after a few seconds; a dead drone falls).
 * ALT: the target stops walking and hides behind the pillar from the turret
 * (and walks again at the next press): the units lose it and go back to idle.
 *
 * The state is the units' pool (Units3) and a clock; the units' rules are the
 * engine's, the target's path and the bolts are the lab's.
 *
 * Three parts:
 *   the RULES (start, update): the target's walk, the engine's units3_tick,
 *     and each event turned into what the lab shows (a bolt, a sound, a count).
 *   the WORLD the units ask: a trace through two brushes (floor and pillar),
 *     the line of sight through the same, and the real muzzle of the rig the
 *     unit is drawn as, worked out from its state.
 *   the STAGE and the DRAW: the rigs posed from the units' state, the bolts,
 *     a camera, the HUD.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "physics/brush3d.h"
#include "render/renderer.h"
#include "render3d/depth3d.h"
#include "render3d/math3d.h"
#include "systems/units3d.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d_lights.h"
#include "render3d/depth3d_surface.h"
#include "render3d/mech3d.h"
#include "render3d/shape3d.h"
#include "game/labs_gpu.h"
#include "game/lab_surface.h"   /* the baked surfaces every lab shares */

enum { LAB_UNITS_BOLTS = 16 };   /* bolts in the air at once */

/* A bolt the lab draws and moves for each FIRE event (the engine makes none). */
typedef struct LabUnitsBolt {
    bool  active;
    Vec3  pos, prev_pos, dir;
    float age;               /* seconds flown */
    int   from;              /* the unit that fired it */
} LabUnitsBolt;

typedef struct LabUnits {
    Units3 units;                    /* the turret (kind 0) and the drone (kind 1) */
    Brush3 solids[2];                /* the floor and the pillar: what the units trace and see through */
    float  clock, prev_clock;        /* seconds since the start (prev_: last tick's, for a smooth draw) */
    float  ring;                     /* how far the target is round its ring, radians */
    Vec3   target, prev_target;      /* its feet */
    bool   hiding;                   /* ALT: it parks behind the pillar */
    float  target_flash;             /* 1 when a bolt finds it, fading */
    float  rebuild;                  /* seconds until the destroyed are rebuilt (0: none waiting) */
    LabUnitsBolt bolts[LAB_UNITS_BOLTS];
    int    spotted, shots, hits;     /* counted from the events (the tests read them) */
    int    presses;                  /* FIRE and ALT presses */
} LabUnits;

/* Starts the lab: the turret and the drone placed, the target on its ring. */
static void lab_units_start(LabUnits *s, Uint64 seed);

/* One tick: the target walks, the units tick and their events become bolts, the bolts fly, FIRE and ALT. */
static void lab_units_update(LabUnits *s, const LabTick *t);

/* The scene through the labs' lit pass (nothing 3D without a GPU), then the HUD. */
static void lab_units_draw(const LabUnits *s, Renderer *r, float alpha, float time);

/* Lets them work: the target hides at 7 s and walks again at 12 s; a hit on both at 16 s. */
static void lab_units_bot(const LabUnits *s, Input *in, Uint64 tick);

/* Draws the scene at the state's moment (alpha between its last two ticks) into 'd', a pass in a frame;
 * 'eye' where the camera is (the bolts are turned to it). The lab's own drawing, and what a test counts
 * on a collecting pass. */
static void lab_units_stage(Depth3 *d, const LabUnits *s, float alpha, Vec3 eye);

/* The lab's numbers: metres, seconds and radians. */
static const float FLOOR_HALF   = 30.0f;
static const float PILLAR_HALF  = 1.2f;       /* the pillar's half width */
static const float PILLAR_TALL  = 5.0f;
static const float RING_RADIUS  = 5.0f;       /* the target's ring round the pillar */
static const float RING_SPEED   = 1.5f;       /* metres a second along it */
static const float HIDE_SPEED   = 4.0f;       /* ... and to its hiding place */
static const float TARGET_MID   = 1.0f;       /* the target's middle above its feet */
static const float BOLT_SPEED   = 26.0f;
static const float BOLT_LIFE    = 0.7f;
static const float BOLT_HIT     = 0.5f;       /* a bolt this near the target's middle finds it */
static const float REBUILD_AFTER = 4.0f;      /* seconds after both are destroyed */
static const int   HIT_DAMAGE   = 25;
static const float SHOT_TIME    = 0.4f;       /* seconds a shot's recoil lasts */
static const Vec3  TURRET_FOOT  = { 0.0f, 0.0f, 11.0f };
static const Vec3  DRONE_FOOT   = { 7.0f, 0.0f, -7.0f };
static const Vec3  HIDING_PLACE = { 0.0f, 0.0f, -3.4f };   /* behind the pillar, seen from the turret */
static const float SKY_HALF     = 800.0f;
static const float HUD_X        = 40.0f;
static const float HUD_Y        = 930.0f;
static const float HUD_SIZE     = 20.0f;
static const float HUD_STEP     = 34.0f;

enum { CONCRETE = 3 };   /* the shared surfaces' numbers (game/lab_surface.c) */
enum { TURRET_KIND = 0, DRONE_KIND = 1 };

static const Color TARGET_COLOR = { 0.4f, 1.0f, 0.5f, 1.0f };
static const Color HIT_COLOR    = { 1.0f, 0.4f, 0.3f, 1.0f };
static const Color PILLAR_COLOR = { 0.55f, 0.58f, 0.62f, 1.0f };
static const Color FLOOR_TINT   = { 0.5f, 0.5f, 0.52f, 1.0f };
static const Color LAMP_COLOR   = { 0.8f, 0.72f, 0.6f, 1.0f };
static const Color HUD_TEXT     = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM      = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- What the units ask of the world ----------------------------------------------------- */

static void trace_cb(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    const LabUnits *s = user;
    brush3_trace_begin(out);
    for (int i = 0; i < 2; i++) {
        if (brush3_trace_may_touch(&s->solids[i], start, end, half)) brush3_trace_clip(out, &s->solids[i], i, start, end, half);
    }
    brush3_trace_finish(out, start, end);
}

static bool sees_cb(void *user, Vec3 eye, Vec3 target)
{
    Trace3 t;
    trace_cb(user, eye, target, vec3(0.0f, 0.0f, 0.0f), &t);
    return !t.start_solid && t.fraction >= 0.999f;
}

/* Unit 'i''s rig posed from its state at 'alpha' (between its last two ticks), its frames into '*out' and
 * its root into '*root'. The one place a unit's look is worked out: the drawing and the muzzle both read it. */
static void unit_frames(const LabUnits *s, int i, float alpha, Mech3Frames *out, Frame3 *root)
{
    const Unit3 *u = &s->units.items[i];
    const float yaw = u->prev_yaw + angle_delta(u->prev_yaw, u->yaw) * alpha;
    const float back = (1.0f - alpha) * (1.0f / 60.0f);   /* seconds before the tick's end the frames are wanted for */
    const bool tracks = u->state == UNIT3_TRACK;
    const Vec3 mid = vec3_add(vec3_lerp(s->prev_target, s->target, alpha), vec3(0.0f, TARGET_MID, 0.0f));
    const float recoil = (u->shot_age - back) / SHOT_TIME;
    Mech3Pose p;
    if (u->kind == TURRET_KIND) {
        Mech3Turret rig = mech3_turret_default();
        *root = frame3_yaw(vec3_lerp(u->prev_pos, u->pos, alpha), 0.0f);   /* the base stands as it was set; the ring turns on it */
        p = (Mech3Pose){ .phase = u->age - back };
        if (tracks) mech3_turret_aim(root, &rig, &p, mid);   /* for the guns' pitch ... */
        p.aim_yaw = yaw;                                      /* ... the ring is where the rules have turned it */
        p = mech3_pose_fire(p, recoil);
        rig.look.hurt = u->hurt_flash;
        mech3_turret_frames(root, &rig, &p, out);
    } else {
        Mech3Drone rig = mech3_drone_default();
        *root = frame3_yaw(vec3_lerp(u->prev_pos, u->pos, alpha), yaw);
        const float top = SDL_max(s->units.kinds[DRONE_KIND].speed, 0.1f);
        p = mech3_pose_hover(u->age - back, SDL_clamp(vec3_dot(u->vel, root->x) / top, -1.0f, 1.0f),
                             SDL_clamp(vec3_dot(u->vel, root->z) / top, -1.0f, 1.0f));
        if (tracks) mech3_drone_aim(root, &rig, &p, mid);
        p = mech3_pose_fire(p, recoil);
        rig.look.hurt = u->hurt_flash;
        mech3_drone_frames(root, &rig, &p, out);
    }
    if (u->state == UNIT3_DEAD) p = mech3_pose_dead(p, 1.0f);
}

/* Where shot 'shot' of unit 'unit' leaves: the rig's real muzzle (a turret's barrels in turn). */
static Vec3 muzzle_cb(void *user, int unit, int shot)
{
    const LabUnits *s = user;
    Mech3Frames fr;   /* on the stack (about 2 KB): written whole by the rig's frames */
    Frame3 root;
    unit_frames(s, unit, 1.0f, &fr, &root);
    return fr.muzzle[shot % SDL_max(fr.muzzles, 1)];
}

static Unit3World world_of(LabUnits *s)
{
    return (Unit3World){ .move = { trace_cb, s }, .user = s, .sees = sees_cb, .muzzle = muzzle_cb };
}

/* ---- The rules ------------------------------------------------------------------------- */

static void place_units(LabUnits *s, Uint64 seed)
{
    units3_init(&s->units, NULL);
    s->units.kinds[TURRET_KIND] = unit3_config_default(UNIT3_STAND);
    s->units.kinds[DRONE_KIND] = unit3_config_default(UNIT3_HOVER);
    Unit3Config *t = &s->units.kinds[TURRET_KIND], *d = &s->units.kinds[DRONE_KIND];
    const Mech3Turret turret = mech3_turret_default();
    const Mech3Drone drone = mech3_drone_default();
    const Props3Solid tb = mech3_turret_box(&turret), db = mech3_drone_box(&drone);
    t->box_centre = tb.centre;
    t->box_half = tb.half;
    t->eye_height = tb.centre.y + tb.half.y;
    d->box_centre = db.centre;
    d->box_half = db.half;
    d->hover_height = 2.0f;
    (void)units3_spawn(&s->units, TURRET_KIND, TURRET_FOOT, SDL_PI_F, seed, 0);
    (void)units3_spawn(&s->units, DRONE_KIND, DRONE_FOOT, 0.0f, seed, 1);
}

static void lab_units_start(LabUnits *s, Uint64 seed)
{
    brush3_box(&s->solids[0], vec3(-FLOOR_HALF, -1.0f, -FLOOR_HALF), vec3(FLOOR_HALF, 0.0f, FLOOR_HALF), 0);
    brush3_box(&s->solids[1], vec3(-PILLAR_HALF, 0.0f, -PILLAR_HALF), vec3(PILLAR_HALF, PILLAR_TALL, PILLAR_HALF), 0);
    place_units(s, seed);
    s->target = s->prev_target = vec3(RING_RADIUS, 0.0f, 0.0f);
}

/* The target's walk: round the ring, or (hiding) to its place behind the pillar. */
static void walk_target(LabUnits *s, float dt)
{
    s->prev_target = s->target;
    if (s->hiding) {
        const Vec3 to = vec3_sub(HIDING_PLACE, s->target);
        const float far = vec3_length(to);
        const float step = SDL_min(far, HIDE_SPEED * dt);
        if (far > 1e-4f) s->target = vec3_add(s->target, vec3_scale(to, step / far));
        return;
    }
    s->ring += RING_SPEED * dt / RING_RADIUS;
    s->target = vec3(RING_RADIUS * SDL_cosf(s->ring), 0.0f, RING_RADIUS * SDL_sinf(s->ring));
}

static void add_bolt(LabUnits *s, const Unit3Event *ev)
{
    for (int i = 0; i < LAB_UNITS_BOLTS; i++) {
        LabUnitsBolt *b = &s->bolts[i];
        if (b->active) continue;
        *b = (LabUnitsBolt){ .active = true, .pos = ev->muzzle, .prev_pos = ev->muzzle, .dir = ev->aim, .from = ev->unit };
        return;
    }
}

/* Each event of the tick: SPOTTED pings, FIRE launches a bolt, DIED booms. */
static void read_events(LabUnits *s, const LabTick *t)
{
    for (int e = 0; e < s->units.event_count; e++) {
        const Unit3Event *ev = &s->units.events[e];
        if (ev->kind == UNIT3_EV_SPOTTED) {
            s->spotted++;
            lab_emit(t, EVT_LAB_PING, ev->type, (float)GAME_WIDTH * 0.5f);
        } else if (ev->kind == UNIT3_EV_FIRE) {
            s->shots++;
            add_bolt(s, ev);
        } else if (ev->kind == UNIT3_EV_DIED) {
            lab_emit(t, EVT_LAB_BOOM, ev->type, (float)GAME_WIDTH * 0.5f);
        }
    }
}

static void fly_bolts(LabUnits *s, float dt)
{
    const Vec3 mid = vec3_add(s->target, vec3(0.0f, TARGET_MID, 0.0f));
    for (int i = 0; i < LAB_UNITS_BOLTS; i++) {
        LabUnitsBolt *b = &s->bolts[i];
        if (!b->active) continue;
        b->prev_pos = b->pos;
        b->pos = vec3_add(b->pos, vec3_scale(b->dir, BOLT_SPEED * dt));
        b->age += dt;
        if (vec3_length(vec3_sub(b->pos, mid)) < BOLT_HIT) {
            s->hits++;
            s->target_flash = 1.0f;
            b->active = false;
        } else if (b->age > BOLT_LIFE || !sees_cb(s, b->prev_pos, b->pos)) {
            b->active = false;   /* spent, or struck the floor or the pillar */
        }
    }
}

/* FIRE: both units are hit; once both are destroyed they are rebuilt after a few seconds. */
static void hit_units(LabUnits *s)
{
    for (int i = 0; i < UNITS3_MAX; i++) {
        if (s->units.items[i].active) (void)units3_hurt(&s->units, i, HIT_DAMAGE, vec3(0.0f, 0.0f, 1.0f));
    }
    if (units3_alive_count(&s->units) == 0) s->rebuild = REBUILD_AFTER;
}

static void lab_units_update(LabUnits *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_clock = s->clock;
    s->clock += t->dt;
    if (input_pressed(in, ACTION_FIRE)) {
        s->presses++;
        hit_units(s);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->presses++;
        s->hiding = !s->hiding;
        lab_emit(t, EVT_LAB_PING, s->hiding ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    if (s->rebuild > 0.0f) {
        s->rebuild -= t->dt;
        if (s->rebuild <= 0.0f) {
            s->rebuild = 0.0f;
            place_units(s, 5u);
        }
    }
    walk_target(s, t->dt);
    s->target_flash = SDL_max(0.0f, s->target_flash - t->dt * 3.0f);
    const Unit3World uw = world_of(s);
    const Unit3Target tg = { .feet = s->target, .middle = vec3_add(s->target, vec3(0.0f, TARGET_MID, 0.0f)), .alive = true };
    units3_tick(&s->units, &uw, &tg, t->dt);
    read_events(s, t);
    fly_bolts(s, t->dt);
}

/* ---- The stage ----------------------------------------------------------------------------- */

static void draw_ground(Depth3 *d)
{
    const float x = FLOOR_HALF;
    const Vec3 ground[4] = { vec3(-x, 0, -x), vec3(x, 0, -x), vec3(x, 0, x), vec3(-x, 0, x) };
    depth3_set_surface(d, CONCRETE);
    depth3_polygon(d, ground, 4, vec3(0, 1, 0), FLOOR_TINT, 0.0f, DEPTH3_PATTERN_GRATING);
    depth3_set_surface(d, 0);
    shape_box(d, vec3(0.0f, PILLAR_TALL * 0.5f, 0.0f), vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1),
              vec3(PILLAR_HALF, PILLAR_TALL * 0.5f, PILLAR_HALF), (Paint){ PILLAR_COLOR, 0.0f });
}

static void lab_units_stage(Depth3 *d, const LabUnits *s, float alpha, Vec3 eye)
{
    draw_ground(d);
    const Vec3 feet = vec3_lerp(s->prev_target, s->target, alpha);
    const float turn = (s->prev_clock + (s->clock - s->prev_clock) * alpha) * 2.0f;
    const Frame3 gem = frame3_turn(frame3_yaw(vec3_add(feet, vec3(0.0f, TARGET_MID, 0.0f)), turn), 0.6f, 0.0f, 0.6f);
    shape_box_in(d, &gem, vec3(0, 0, 0), vec3(0.16f, 0.16f, 0.16f), (Paint){ s->target_flash > 0.0f ? HIT_COLOR : TARGET_COLOR, 1.3f });
    for (int i = 0; i < UNITS3_MAX; i++) {
        if (!s->units.items[i].active) continue;
        Mech3Frames fr;
        Frame3 root;
        unit_frames(s, i, alpha, &fr, &root);
        if (s->units.items[i].kind == TURRET_KIND) {
            const Mech3Turret rig = mech3_turret_default();
            mech3_turret_draw(d, &rig, &fr);
        } else {
            const Mech3Drone rig = mech3_drone_default();
            mech3_drone_draw(d, &rig, &fr);
        }
    }
    for (int i = 0; i < LAB_UNITS_BOLTS; i++) {
        const LabUnitsBolt *b = &s->bolts[i];
        if (!b->active) continue;
        const Vec3 head = vec3_lerp(b->prev_pos, b->pos, alpha);
        shape_streak(d, vec3_sub(head, vec3_scale(b->dir, 0.9f)), head, 0.015f, 0.04f, eye,
                     (Paint){ b->from == 0 ? (Color){ 1.0f, 0.7f, 0.3f, 1.0f } : (Color){ 0.5f, 0.8f, 1.0f, 1.0f }, 2.5f });
    }
}

/* ---- The draw side ---------------------------------------------------------------------- */

static void draw_world(const LabUnits *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    lab_surface_load(d, false);
    if (!depth3_begin(d, r)) return;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.sky_cube = 128;
    scene.fog_density = 0.004f;
    scene.fov_x = 1.1f;
    depth3_look_at(&scene, vec3(17.0f, 8.0f, 2.0f), vec3(0.0f, 1.0f, 2.0f), vec3(0, 1, 0));
    lab_units_stage(d, s, alpha, scene.eye);
    depth3_add_light(d, &(Depth3Lamp){ .light = { vec3(0.0f, 7.0f, 4.0f), 22.0f, LAMP_COLOR } });
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabUnits *s, Renderer *r, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    const Unit3 *t = &s->units.items[0], *dr = &s->units.items[1];
    const char *first = !drawn ? "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN"
                      : s->hiding ? "THE TARGET HIDES BEHIND THE PILLAR: THE UNITS LOSE IT AND IDLE"
                                  : "TURRET: BURSTS OF THREE - DRONE: KEEPS ITS DISTANCE AND HEIGHT, SINGLE SHOTS";
    font_draw_text(r, first, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    char line[160];
    SDL_snprintf(line, sizeof line, "TURRET %s  DRONE %s  SPOTTED %d  SHOTS %d  HITS %d   FIRE: HIT THEM  ALT: HIDE",
                 !t->active ? "-" : t->state == UNIT3_DEAD ? "DEAD" : t->state == UNIT3_TRACK ? "TRACKS" : "IDLE",
                 !dr->active ? "-" : dr->state == UNIT3_DEAD ? "DEAD" : dr->state == UNIT3_TRACK ? "TRACKS" : "IDLE",
                 s->spotted, s->shots, s->hits);
    font_draw_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_units_draw(const LabUnits *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_units_bot(const LabUnits *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 t = tick % 1500;   /* every 25 s */
    in->down[ACTION_ALT] = (t >= 420 && t < 423) || (t >= 720 && t < 723);   /* hides at 7 s, walks again at 12 s */
    in->down[ACTION_FIRE] = t >= 960 && t < 963;                            /* a hit on both at 16 s */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(units, LabUnits, "UNITS", "A TURRET AND A DRONE HUNT A TARGET THAT HIDES. FIRE: HIT THEM  ALT: HIDE", "world", NULL);
