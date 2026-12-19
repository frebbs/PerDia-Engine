/* =============================================================================
 * game/lab_walkers.c: the WALKERS lab, ground units that shoot, keep their distance and strike
 *
 * The lab of systems/walker3d.h (and of the strike pose, render3d/mech3d.h). On a flat floor a SENTRY (a
 * ranged kind: it fires from 11 m, an event with the muzzle and the aim, and walks BACKWARDS, still
 * facing you, when you come nearer than 5 m; its legs step back with it; but within 1.8 m it closes and
 * CLAWS you instead, its arm thrown forward, and does not back off) and a CRAWLER (a melee kind: it
 * runs at you and strikes from close, its hull thrown forward; from 3 to 7 m away it CROUCHES and LEAPS
 * at you, a pounce that bites as it comes down; its body, the box it walks and is pushed with, is its
 * own low one) hunt a small green marker you move.
 * Both show their HIT BOX as glass: the crawler's is longer than it is wide and TURNS with it.
 *
 * MOVE: the marker. FIRE: hurts the nearest machine (a stagger, then it goes down). ALT: new machines.
 *
 * The state is the pool (systems/walker3d.h), the marker, the shots in flight and a clock; the rules
 * are the engine's, so the lab only feeds the marker in and reads the events out.
 *
 * Three parts:
 *   the RULES (start, update): the engine's walkers hunt a marker that the player moves; the events
 *     come out (a shot leaves the sentry, a blow lands on the marker).
 *   the STAGE: each walker's rig posed from its state (the phase from its walk cycle, the recoil of a
 *     shot, the strike of a blow, a stagger, a fall), its hit box as glass, the shots in flight.
 *   the DRAW: the stage through the labs' lit pass, a camera, the HUD.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "physics/brush3d.h"
#include "render/renderer.h"
#include "systems/walker3d.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d_lights.h"
#include "render3d/mech3d.h"
#include "game/labs_gpu.h"

enum { LAB_WALKERS_BOLTS = 8 };

/* A shot in flight: from where it left, along 'dir', 'age' seconds old. */
typedef struct LabWalkersBolt {
    bool  active;
    Vec3  from, dir;
    float age;
} LabWalkersBolt;

typedef struct LabWalkers {
    Walkers3       walkers;                      /* the pool: kind 0 a sentry, kind 1 a crawler */
    Brush3         floor;                        /* the ground the bodies stand on */
    Vec3           marker, prev_marker;          /* the target's feet (prev_: last tick's, for a smooth draw) */
    LabWalkersBolt bolts[LAB_WALKERS_BOLTS];
    float          clock;
    float          marker_hit;                   /* 1 just after a blow landed on the marker, fading */
    int            fires, strikes, backsteps;    /* shots fired, blows landed, ticks a machine stepped back (the tests read them) */
    int            leaps;                        /* pounces sprung */
} LabWalkers;

/* Starts the lab: the floor, a sentry and a crawler a few metres off, the marker in the middle. */
static void lab_walkers_start(LabWalkers *s, Uint64 seed);

/* One tick: the marker moves, the machines hunt it, the events are read (a shot leaves the sentry, a blow lands). */
static void lab_walkers_update(LabWalkers *s, const LabTick *t);

/* The floor, the marker, the machines and their boxes through the labs' lit pass (nothing 3D without a GPU), then the HUD. */
static void lab_walkers_draw(const LabWalkers *s, Renderer *r, float alpha, float time);

/* Walks the marker about the floor, towards the sentry and away, and hurts a machine now and then. */
static void lab_walkers_bot(const LabWalkers *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
enum { SENTRY, CRAWLER };                  /* the two kinds */
static const float FLOOR_HALF   = 30.0f;
static const float MARKER_HALF  = 12.0f;   /* the marker stays this near the middle */
static const float MARKER_SPEED = 4.0f;    /* metres a second */
static const float HURT_AMOUNT  = 25.0f;
static const float BOLT_SPEED   = 24.0f;
static const float BOLT_LIFE    = 0.5f;
static const float BOLT_LENGTH  = 1.2f;
static const float RECOIL_TIME  = 0.4f;    /* seconds a shot's recoil lasts */
static const float FALL_TIME    = 0.8f;
static const float SKY_HALF     = 800.0f;
static const float HUD_X        = 40.0f;
static const float HUD_Y        = 930.0f;
static const float HUD_SIZE     = 20.0f;
static const float HUD_STEP     = 34.0f;

static const Color WHITE      = { 1.0f, 1.0f, 1.0f, 1.0f };
static const Color MARKER     = { 0.4f, 1.0f, 0.5f, 1.0f };
static const Color MARKER_HIT = { 1.0f, 0.3f, 0.2f, 1.0f };
static const Color GLASS      = { 0.3f, 0.9f, 1.0f, 1.0f };
static const Color BOLT_COLOR = { 1.0f, 0.7f, 0.3f, 1.0f };
static const Color FLOOR_TINT = { 0.30f, 0.31f, 0.34f, 1.0f };
static const Color LAMP_COLOR = { 0.8f, 0.72f, 0.6f, 1.0f };
static const Color HUD_TEXT   = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

/* The bodies' trace: the one floor brush ('user' is the lab's state). */
static void floor_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    const LabWalkers *s = user;
    brush3_trace_begin(out);
    if (brush3_trace_may_touch(&s->floor, start, end, half)) brush3_trace_clip(out, &s->floor, 0, start, end, half);
    brush3_trace_finish(out, start, end);
}

/* The kinds' numbers. A rig's own sizes set the box, the stride (the phase turns once a cycle of its legs, so
 * planted feet do not slide) and the eye. */
static void make_kinds(Walkers3 *ws)
{
    const Mech3Walker sentry = mech3_walker_default();
    const Mech3Crawler crawler = mech3_crawler_default();
    const Props3Solid sbox = mech3_walker_box(&sentry), cbox = mech3_crawler_box(&crawler);
    Walker3Config *s = &ws->kinds[SENTRY], *c = &ws->kinds[CRAWLER];
    s->health = 60;
    s->speed = 2.2f;
    s->damage = 10;
    s->fire_range = 11.0f;       /* it shoots from here ... */
    s->keep_distance = 5.0f;     /* ... and backs away from anyone nearer */
    s->retreat_speed = 1.8f;
    s->claw_reach = 1.8f;        /* ... but close in and claw what comes within this, never backing off from it */
    s->claw_damage = 14;
    s->windup = 0.5f;
    s->cooldown = 2.0f;
    s->sight_range = 30.0f;
    s->stride = 2.0f * SDL_PI_F / sentry.cycle;
    s->box_half_x = sbox.half.x;
    s->box_half_z = sbox.half.z;
    s->box_offset_x = sbox.centre.x;
    s->box_offset_z = sbox.centre.z;
    s->box_height = sbox.centre.y + sbox.half.y;
    c->health = 40;
    c->speed = 4.0f;
    c->damage = 8;
    c->reach = 1.3f;
    c->windup = 0.3f;
    c->recover = 0.4f;
    c->cooldown = 1.2f;
    c->sight_range = 30.0f;
    c->eye_height = 0.7f;
    c->stride = 2.0f * SDL_PI_F / crawler.cycle;
    c->box_half_x = cbox.half.x;   /* a crawler's box is longer than it is wide: it turns with it */
    c->box_half_z = cbox.half.z;
    c->box_offset_x = cbox.centre.x;
    c->box_offset_z = cbox.centre.z;
    c->box_height = cbox.centre.y + cbox.half.y;
    c->body_half_width = cbox.half.x;   /* its body: as wide as its hull (the body does not turn), as tall */
    c->body_height = c->box_height;
    c->leap_min = 3.0f;                 /* THE POUNCE: from 3 to 7 m away ... */
    c->leap_max = 7.0f;
    c->leap_rise = 1.0f;
    c->leap_crouch = 0.35f;             /* ... a crouch (the warning), a spring ... */
    c->leap_height = 0.9f;
    c->leap_speed = 12.0f;
    c->leap_time = 1.5f;
    c->leap_reach = 1.2f;               /* ... a bite as it comes down ... */
    c->leap_below = 0.6f;
    c->leap_above = 1.6f;
    c->leap_damage = 8;
    c->leap_recover = 0.5f;             /* ... and a pause; the next not before 2.5 s, give or take a third */
    c->leap_cooldown = 2.5f;
    c->leap_jitter = 0.35f;
}

static void spawn_machines(LabWalkers *s, Uint64 seed)
{
    for (int i = 0; i < WALKERS3_MAX; i++) s->walkers.items[i].active = false;
    (void)walkers3_spawn(&s->walkers, SENTRY, vec3(-5.0f, 0.0f, 8.0f), SDL_PI_F, seed, NULL);
    (void)walkers3_spawn(&s->walkers, CRAWLER, vec3(6.0f, 0.0f, 9.0f), SDL_PI_F, seed + 1u, NULL);
}

static void lab_walkers_start(LabWalkers *s, Uint64 seed)
{
    brush3_box(&s->floor, vec3(-FLOOR_HALF, -1.0f, -FLOOR_HALF), vec3(FLOOR_HALF, 0.0f, FLOOR_HALF), 0);
    walkers3_init(&s->walkers, NULL);
    make_kinds(&s->walkers);
    spawn_machines(s, seed);
    s->marker = s->prev_marker = vec3(0.0f, 0.0f, 0.0f);
}

/* An axis of the controls: the held key's number or the stick's, whichever is not 0. */
static float axis_of(float key, float stick)
{
    return key != 0.0f ? key : stick;
}

/* The nearest living machine to the marker, -1 when all are down. */
static int nearest_alive(const LabWalkers *s)
{
    int best = -1;
    float best_d = 1e30f;
    for (int i = 0; i < WALKERS3_MAX; i++) {
        const Walker3 *m = &s->walkers.items[i];
        if (!walker3_alive(m)) continue;
        const float dx = m->body.pos.x - s->marker.x, dz = m->body.pos.z - s->marker.z;
        if (dx * dx + dz * dz < best_d) {
            best_d = dx * dx + dz * dz;
            best = i;
        }
    }
    return best;
}

static void add_bolt(LabWalkers *s, const Walker3Event *ev)
{
    for (int i = 0; i < LAB_WALKERS_BOLTS; i++) {
        LabWalkersBolt *b = &s->bolts[i];
        if (b->active) continue;
        *b = (LabWalkersBolt){ true, ev->muzzle, ev->aim, 0.0f };   /* the engine's muzzle and aim, as they came */
        return;
    }
}

static void lab_walkers_update(LabWalkers *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_marker = s->marker;
    s->clock += t->dt;
    s->marker_hit = SDL_max(0.0f, s->marker_hit - 3.0f * t->dt);
    const float mx = axis_of(in->move_x, in->axis[AXIS_MOVE_X]), my = axis_of(in->move_y, in->axis[AXIS_MOVE_Y]);
    s->marker.x = SDL_clamp(s->marker.x + mx * MARKER_SPEED * t->dt, -MARKER_HALF, MARKER_HALF);
    s->marker.z = SDL_clamp(s->marker.z - my * MARKER_SPEED * t->dt, -MARKER_HALF, MARKER_HALF);   /* MOVE UP goes away from the camera */
    if (input_pressed(in, ACTION_ALT)) spawn_machines(s, (Uint64)(s->clock * 1000.0f) + 1u);
    if (input_pressed(in, ACTION_FIRE)) {
        const int i = nearest_alive(s);
        if (i >= 0) {
            const Vec3 away = vec3_normalise(vec3_sub(s->walkers.items[i].body.pos, s->marker), vec3(0, 0, 1));
            (void)walkers3_hurt(&s->walkers, i, (int)HURT_AMOUNT, away);
            lab_emit(t, EVT_LAB_BOOM, i, (float)GAME_WIDTH * 0.5f);
        }
    }
    const Walker3World w = { .move = { floor_trace, s } };   /* the floor's trace; no map: they walk straight, backwards too */
    walkers3_tick(&s->walkers, &w, s->marker, true, t->dt);
    walkers3_separate(&s->walkers, &w, NULL);
    for (int e = 0; e < s->walkers.event_count; e++) {
        const Walker3Event *ev = &s->walkers.events[e];
        if (ev->kind == WALKER3_EV_FIRE) {
            add_bolt(s, ev);
            s->fires++;
            lab_emit(t, EVT_LAB_PING, 1, (float)GAME_WIDTH * 0.5f);
        } else if (ev->kind == WALKER3_EV_HIT || ev->kind == WALKER3_EV_BITE) {   /* a blow, or a pounce's bite */
            s->strikes++;
            s->marker_hit = 1.0f;
        } else if (ev->kind == WALKER3_EV_LEAP) {
            s->leaps++;
        }
    }
    for (int i = 0; i < WALKERS3_MAX; i++) {   /* a machine that went back this tick: the cycle ran back too */
        const Walker3 *m = &s->walkers.items[i];
        s->backsteps += (m->active && m->walk < m->prev_walk) ? 1 : 0;
    }
    for (int i = 0; i < LAB_WALKERS_BOLTS; i++) {
        LabWalkersBolt *b = &s->bolts[i];
        b->age += t->dt;
        if (b->age > BOLT_LIFE) b->active = false;
    }
}

/* ---- The stage ------------------------------------------------------------------- */

/* Walker 'i' at 'alpha' between its last tick and this one: its root frame and its pose. */
static Mech3Pose pose_of(const LabWalkers *s, int i, float alpha, Frame3 *root, Vec3 *chest)
{
    const Walker3 *m = &s->walkers.items[i];
    const Walker3Config *c = &s->walkers.kinds[m->kind];
    const Vec3 pos = vec3_lerp(m->body.prev_pos, m->body.pos, alpha);
    const float yaw = m->body.prev_yaw + angle_delta(m->body.prev_yaw, m->body.yaw) * alpha;
    const float phase = m->prev_walk + (m->walk - m->prev_walk) * alpha;   /* turns back while it steps back */
    const float back = (1.0f - alpha) * GAME_TICK_DT;
    const float t = m->state_time - back;
    const bool dead = m->state == WALKER3_DEAD;
    const bool hunts = m->state == WALKER3_CHASE || m->state == WALKER3_ATTACK || m->state == WALKER3_HURT || m->state == WALKER3_LEAP;
    const float stride = dead ? 0.0f : SDL_clamp(pmove3_ground_speed(&m->body) / 1.5f, 0.0f, 1.0f);
    Mech3Pose p = mech3_pose_walk(phase, stride);
    if (m->state == WALKER3_ATTACK) {
        if (c->fire_range > 0.0f && !m->clawing && m->struck) p = mech3_pose_fire(p, SDL_max(t - c->windup, 0.0f) / RECOIL_TIME);   /* a shot: the recoil */
        if (c->fire_range <= 0.0f || m->clawing) p = mech3_pose_strike(p, SDL_clamp(t / SDL_max(c->windup + c->recover, 0.01f), 0.0f, 1.0f));   /* a blow */
    }
    if (m->state == WALKER3_LEAP) {   /* the pounce as a blow: drawn back in the crouch, thrown forward in the air */
        const float crouch = SDL_clamp(t / SDL_max(c->leap_crouch, 0.01f), 0.0f, 1.0f);
        const float k = m->leap_phase == WALKER3_LEAP_CROUCH ? 0.4f * crouch : m->leap_phase == WALKER3_LEAP_AIR ? 0.6f : 0.6f + 0.4f * SDL_clamp(t / SDL_max(c->leap_recover, 0.01f), 0.0f, 1.0f);
        p = mech3_pose_strike(p, k);
    }
    if (m->state == WALKER3_HURT) p = mech3_pose_hurt(p, SDL_clamp(t / SDL_max(c->hurt_time, 0.01f), 0.0f, 1.0f));
    if (dead) p = mech3_pose_dead(p, SDL_clamp(t / FALL_TIME, 0.0f, 1.0f));
    *root = frame3_yaw(pos, yaw);
    *chest = hunts ? vec3_lerp(s->prev_marker, s->marker, alpha) : vec3(0, 0, 0);
    chest->y += 1.0f;
    if (!hunts) chest->x = chest->z = 0.0f;
    return p;
}

/* A hit box as glass, so the box turned with the walker can be seen. */
static void draw_box(Depth3 *d, const LabWalkers *s, int i)
{
    Vec3 lo, hi;
    walkers3_box(&s->walkers, &(Walker3World){ 0 }, i, &lo, &hi);
    depth3_set_see_through(d, 0.8f);
    shape_box(d, vec3_lerp(lo, hi, 0.5f), vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), vec3_scale(vec3_sub(hi, lo), 0.5f), (Paint){ GLASS, 0.1f });
    depth3_set_see_through(d, 0.0f);
}

static void draw_machine(Depth3 *d, const LabWalkers *s, int i, float alpha)
{
    const Walker3 *m = &s->walkers.items[i];
    Frame3 root;
    Vec3 target;
    Mech3Pose p = pose_of(s, i, alpha, &root, &target);
    const bool aims = target.x != 0.0f || target.z != 0.0f;
    Mech3Frames fr;
    if (m->kind == SENTRY) {
        const Mech3Walker rig = mech3_walker_default();
        if (aims) mech3_walker_aim(&root, &rig, &p, target);
        mech3_walker_frames(&root, &rig, &p, &fr);
        mech3_walker_draw(d, &rig, &fr);
    } else {
        Mech3Crawler rig = mech3_crawler_default();
        rig.look.hurt = m->hurt_flash;
        if (aims) mech3_crawler_aim(&root, &rig, &p, target);
        mech3_crawler_frames(&root, &rig, &p, &fr);
        mech3_crawler_draw(d, &rig, &fr);
    }
    draw_box(d, s, i);
}

static void draw_stage(const LabWalkers *s, Depth3 *d, float alpha, Vec3 eye)
{
    const float x = FLOOR_HALF;
    const Vec3 ground[4] = { vec3(-x, 0, -x), vec3(x, 0, -x), vec3(x, 0, x), vec3(-x, 0, x) };
    depth3_polygon(d, ground, 4, vec3(0, 1, 0), FLOOR_TINT, 0.0f, DEPTH3_PATTERN_GRATING);
    const Vec3 at = vec3_lerp(s->prev_marker, s->marker, alpha);
    const Frame3 gem = frame3_turn(frame3_yaw(vec3_add(at, vec3(0, 0.3f, 0)), s->clock * 2.0f), 0.6f, 0.0f, 0.6f);
    shape_box_in(d, &gem, vec3(0, 0, 0), vec3(0.12f, 0.12f, 0.12f), (Paint){ color_mix(MARKER, MARKER_HIT, s->marker_hit), 1.3f });
    for (int i = 0; i < WALKERS3_MAX; i++) {
        if (s->walkers.items[i].active) draw_machine(d, s, i, alpha);
    }
    for (int i = 0; i < LAB_WALKERS_BOLTS; i++) {   /* the shots, flying along the aim the engine gave */
        const LabWalkersBolt *b = &s->bolts[i];
        if (!b->active) continue;
        const Vec3 a = vec3_add(b->from, vec3_scale(b->dir, BOLT_SPEED * b->age));
        shape_streak(d, a, vec3_add(a, vec3_scale(b->dir, BOLT_LENGTH)), 0.02f, 0.04f, eye, (Paint){ BOLT_COLOR, 2.5f });
    }
    (void)WHITE;
}

/* ---- The draw side ----------------------------------------------------------- */

static void draw_world(const LabWalkers *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.sky_cube = 128;
    scene.fog_density = 0.004f;
    scene.fov_x = 1.2f;
    depth3_look_at(&scene, vec3(0.0f, 9.0f, -15.0f), vec3(0.0f, 0.6f, 3.0f), vec3(0, 1, 0));
    draw_stage(s, d, alpha, scene.eye);
    depth3_add_light(d, &(Depth3Lamp){ .light = { vec3(0.0f, 8.0f, 4.0f), 30.0f, LAMP_COLOR } });
    depth3_end(d, r, &scene);
}

static void draw_hud(Renderer *r, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    lab_text(r, drawn ? "SENTRY: SHOOTS, STEPS BACK FACING YOU   CRAWLER: STRIKES, ITS BOX TURNS"
                            : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN",
                   vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    lab_text(r, "MOVE: THE GREEN MARKER   FIRE: HURT THE NEAREST   ALT: NEW MACHINES",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_walkers_draw(const LabWalkers *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_hud(r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_walkers_bot(const LabWalkers *s, Input *in, Uint64 tick)
{
    (void)s;
    const float t = (float)tick / 60.0f;
    in->axis[AXIS_MOVE_X] = SDL_sinf(t * 0.4f);            /* sweeps about; now and then close to the sentry, which backs off */
    in->axis[AXIS_MOVE_Y] = SDL_cosf(t * 0.23f);
    in->down[ACTION_FIRE] = (tick % 900) >= 600 && (tick % 900) < 603;   /* a hit every 15 s, 10 s in */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
/* WALKERS: in ten seconds of the bot's play the crawler (its own low body) has pounced at least once, and a
 * blow or a bite has landed on the marker. */
static void lab_walkers_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("walkers"), 1, LAB_TEST_TICKS);
    const LabWalkers *s = LAB_AS(LabWalkers, &run.state);
    CHECK(s->leaps >= 1 && s->strikes >= 1 && s->walkers.dropped == 0);
}

LAB_DEFINE(walkers, LabWalkers, "WALKERS", "A SENTRY SHOOTS, STEPS BACK AND CLAWS WHEN CLOSE, A CRAWLER LEAPS AND STRIKES. FIRE: HURT  ALT: NEW", "world", lab_walkers_check);
