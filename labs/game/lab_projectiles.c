/* =============================================================================
 * game/lab_projectiles.c: the PROJECTILES lab (systems/projectiles3d.h)
 *
 * What it shows: a launcher on the left fires slow bolts across a field seen
 * from above (the field is the x-z plane of a 3D world; the bolts fly in 3D).
 * A short wall stands in the middle; four boxes stand on the right. A bolt
 * that meets the wall bursts there (a ring), one that meets a box hits it
 * (the box lights up), and one that flies past ends when its life runs out.
 * MOVE up and down turns the aim; FIRE launches a bolt.
 *
 * The lab is the GAME's side of systems/projectiles3d.h: it supplies the
 * three callbacks. The level is one wall (a box, so the trace is a ray
 * against it), the bodies are four boxes, and each event is counted and
 * leaves a ring. The engine's pool does the flying.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "systems/projectiles3d.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "physics/collide3d.h"
#include "render/font.h"
#include "render/neon.h"

enum { LAB_PROJECTILES_TARGETS = 4, LAB_PROJECTILES_MARKS = 16 };

/* A ring left where a bolt ended (drawn while it fades). */
typedef struct LabProjectilesMark {
    bool  active;
    int   type;        /* a Projectile3EventKind */
    float x, z;        /* metres */
    float age;         /* seconds */
} LabProjectilesMark;

typedef struct LabProjectiles {
    Projectiles3       shots;                              /* the engine's pool, flying */
    float              aim, prev_aim;                      /* radians from straight right (towards +z positive) */
    float              cooldown;                           /* seconds until the launcher may fire again */
    float              target_flash[LAB_PROJECTILES_TARGETS];   /* 1 just after a hit, fading to 0 */
    LabProjectilesMark marks[LAB_PROJECTILES_MARKS];
    int                fired, hits, bursts, expired;       /* counted from the events (the tests read them) */
    int                next_mark;                          /* the mark slot to reuse next */
} LabProjectiles;

/* Starts the lab: aim straight, nothing flying. */
static void lab_projectiles_start(LabProjectiles *s, Uint64 seed);

/* One tick: the aim turns, FIRE launches, the pool steps and its events are counted. */
static void lab_projectiles_update(LabProjectiles *s, const LabTick *t);

/* The field from above: launcher, wall, boxes, bolts, rings, and a line of help. */
static void lab_projectiles_draw(const LabProjectiles *s, Renderer *r, float alpha, float time);

/* Sweeps the aim across the field and fires every second or so. */
static void lab_projectiles_bot(const LabProjectiles *s, Input *in, Uint64 tick);

/* The lab's numbers: metres in the field (x right, z down the screen), seconds, screen units. */
enum { KIND_BOLT = 0 };
static const Projectiles3Config CFG = { { { 9.0f, 3.2f, 0.15f, 0.0f } }, 1 };   /* slow: 9 m/s, 3.2 s, 15 cm */
static const Vec3  MUZZLE      = { -12.0f, 0.0f, 0.0f };
static const float AIM_LIMIT   = 0.55f;    /* radians either side of straight */
static const float AIM_RATE    = 0.9f;     /* radians a second at a full push */
static const float RELOAD      = 0.45f;    /* seconds between shots */
static const Vec3  WALL_MIN    = { -0.2f, -1.0f, -2.2f };   /* the wall: a box */
static const Vec3  WALL_MAX    = { 0.2f, 1.0f, 2.2f };
static const float TARGET_X    = 11.0f;
static const float TARGET_Z[LAB_PROJECTILES_TARGETS] = { -5.0f, -1.6f, 1.6f, 5.0f };
static const float TARGET_HALF = 0.9f;
static const float FLASH_TIME  = 0.5f;
static const float MARK_TIME   = 0.6f;
static const float PIXELS      = 55.0f;    /* screen units to a metre */
static const float FIELD_X     = 960.0f;   /* where the field's middle is on the screen */
static const float FIELD_Y     = 540.0f;
static const float LINE_WIDTH  = 3.0f;
static const float HELP_Y      = 985.0f;
static const float HELP_SIZE   = 24.0f;
static const Color WALL_COLOR  = { 0.5f, 0.6f, 0.8f, 1.0f };
static const Color BOLT_COLOR  = { 1.0f, 0.85f, 0.3f, 1.0f };
static const Color BODY_COLOR  = { 0.3f, 0.9f, 1.0f, 1.0f };
static const Color RING_COLOR[3] = { { 1.0f, 0.4f, 0.8f, 1.0f }, { 1.0f, 0.55f, 0.15f, 1.0f }, { 0.5f, 0.5f, 0.5f, 1.0f } };   /* by Projectile3EventKind */
static const Color HELP_COLOR  = { 0.55f, 0.7f, 0.85f, 1.0f };

/* The wall as a box in 3D. */
static Aabb3 wall_box(void)
{
    return (Aabb3){ WALL_MIN, WALL_MAX };
}

/* A target's box, grown by 'grow' on every side. */
static Aabb3 target_box(int i, float grow)
{
    const Vec3 c = vec3(TARGET_X, 0.0f, TARGET_Z[i]);
    const Vec3 h = vec3(TARGET_HALF + grow, 1.0f + grow, TARGET_HALF + grow);
    return aabb3_from_center(c, h);
}

/* The engine's trace callback: the line's first meeting with the wall. */
static void lab_trace(void *user, Vec3 a, Vec3 b, Trace3 *out)
{
    (void)user;   /* the wall is a constant */
    const float len = vec3_length(vec3_sub(b, a));
    Hit3 hit;
    if (len > 0.0f && ray3_aabb((Ray3){ a, vec3_scale(vec3_sub(b, a), 1.0f / len) }, wall_box(), &hit) && hit.t <= len) {
        out->fraction = hit.t / len;
        out->normal = hit.normal;
        out->hit = 0;
    }
}

/* The engine's target callback: the nearest box on the line, the bolt's own size added to the box. */
static int lab_target(void *user, int kind, Vec3 a, Vec3 dir, float len, float radius, float *dist)
{
    (void)user;
    (void)kind;
    int best = -1;
    for (int i = 0; i < LAB_PROJECTILES_TARGETS; i++) {
        Hit3 hit;
        if (ray3_aabb((Ray3){ a, dir }, target_box(i, radius), &hit) && hit.t <= len) {
            len = hit.t;
            *dist = hit.t;
            best = i;
        }
    }
    return best;
}

/* Leaves a ring where something ended. */
static void add_mark(LabProjectiles *s, int type, Vec3 at)
{
    s->marks[s->next_mark] = (LabProjectilesMark){ true, type, at.x, at.z, 0.0f };
    s->next_mark = (s->next_mark + 1) % LAB_PROJECTILES_MARKS;
}

/* The engine's event callback: count the ending, light a box, leave a ring. */
static void lab_event(void *user, const Projectile3Event *ev)
{
    LabProjectiles *s = user;
    if (ev->type == PROJECTILE3_EV_HIT) {
        s->hits++;
        s->target_flash[ev->target] = 1.0f;
    } else if (ev->type == PROJECTILE3_EV_BURST) {
        s->bursts++;
    } else {
        s->expired++;
    }
    add_mark(s, (int)ev->type, ev->pos);
}

static void lab_projectiles_start(LabProjectiles *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    projectiles3_clear(&s->shots);
    s->aim = s->prev_aim = 0.0f;
}

static void lab_projectiles_update(LabProjectiles *s, const LabTick *t)
{
    s->prev_aim = s->aim;
    s->aim = clampf(s->aim + t->in->move_y * AIM_RATE * t->dt, -AIM_LIMIT, AIM_LIMIT);
    s->cooldown = SDL_max(0.0f, s->cooldown - t->dt);
    if (input_down(t->in, ACTION_FIRE) && s->cooldown <= 0.0f) {
        const Vec3 dir = vec3(SDL_cosf(s->aim), 0.0f, SDL_sinf(s->aim));
        if (projectiles3_spawn(&s->shots, &CFG, KIND_BOLT, MUZZLE, dir, 1) >= 0) {
            s->fired++;
            s->cooldown = RELOAD;
            lab_emit(t, EVT_LAB_PING, 0, FIELD_X + MUZZLE.x * PIXELS);
        }
    }
    for (int i = 0; i < LAB_PROJECTILES_TARGETS; i++) s->target_flash[i] = SDL_max(0.0f, s->target_flash[i] - t->dt / FLASH_TIME);
    for (int i = 0; i < LAB_PROJECTILES_MARKS; i++) {
        LabProjectilesMark *m = &s->marks[i];
        m->age += t->dt;
        if (m->age > MARK_TIME) m->active = false;
    }
    const int hits = s->hits;
    const Projectiles3World pw = { s, lab_trace, lab_target, lab_event };
    projectiles3_tick(&s->shots, &CFG, &pw, t->dt);
    if (s->hits > hits) lab_emit(t, EVT_LAB_BOOM, s->hits, FIELD_X + TARGET_X * PIXELS);   /* a body was hit */
}

/* A field point (x, z metres) as a screen point. */
static Vec2 screen_of(float x, float z)
{
    return vec2(FIELD_X + x * PIXELS, FIELD_Y + z * PIXELS);
}

/* The outline of a box seen from above (its x-z extent). */
static void draw_box_top(Renderer *r, Aabb3 b, Color c)
{
    const Vec2 p0 = screen_of(b.min.x, b.min.z), p1 = screen_of(b.max.x, b.max.z);
    const Vec2 corners[4] = { p0, vec2(p1.x, p0.y), p1, vec2(p0.x, p1.y) };
    neon_poly(r, corners, 4, vec2(0, 0), LINE_WIDTH, c);
}

static void lab_projectiles_draw(const LabProjectiles *s, Renderer *r, float alpha, float time)
{
    (void)time;
    draw_box_top(r, wall_box(), WALL_COLOR);
    for (int i = 0; i < LAB_PROJECTILES_TARGETS; i++) {
        draw_box_top(r, target_box(i, 0.0f), color_scale(BODY_COLOR, 1.0f + 1.5f * s->target_flash[i]));
    }
    /* The launcher and its aim line (blended between ticks). */
    const float aim = s->prev_aim + (s->aim - s->prev_aim) * alpha;
    const Vec2 gun = screen_of(MUZZLE.x, MUZZLE.z);
    neon_ngon(r, gun, 16.0f, 4, SDL_PI_F * 0.25f, LINE_WIDTH, BODY_COLOR);
    neon_dashed_line(r, gun, vec2(gun.x + SDL_cosf(aim) * 120.0f, gun.y + SDL_sinf(aim) * 120.0f), 2.0f, color_scale(HELP_COLOR, 0.7f), 10.0f, 8.0f);
    for (int i = 0; i < PROJECTILES3_MAX; i++) {
        const Projectile3 *p = &s->shots.items[i];
        if (!p->active) continue;
        const Vec3 at = vec3_add(p->prev_pos, vec3_scale(vec3_sub(p->pos, p->prev_pos), alpha));
        const Vec3 tail = vec3_sub(at, vec3_scale(p->vel, 0.06f));
        neon_line(r, screen_of(tail.x, tail.z), screen_of(at.x, at.z), LINE_WIDTH * 1.5f, BOLT_COLOR);
    }
    for (int i = 0; i < LAB_PROJECTILES_MARKS; i++) {
        const LabProjectilesMark *m = &s->marks[i];
        if (!m->active) continue;
        const float f = m->age / MARK_TIME;   /* 0 new .. 1 gone */
        neon_ring(r, screen_of(m->x, m->z), 8.0f + 30.0f * f, 24, LINE_WIDTH, color_scale(RING_COLOR[SDL_clamp(m->type, 0, 2)], 1.0f - f));
    }
    char text[96];   /* snprintf never writes past 'sizeof text' bytes */
    snprintf(text, sizeof text, "FIRED %d  HIT %d  BURST %d  EXPIRED %d", s->fired, s->hits, s->bursts, s->expired);
    font_draw_text(r, text, vec2(FIELD_X, HELP_Y - 40.0f), HELP_SIZE, FONT_ALIGN_CENTER, HELP_COLOR);
    font_draw_text(r, "W / S: AIM   FIRE: A SLOW BOLT", vec2(FIELD_X, HELP_Y), HELP_SIZE, FONT_ALIGN_CENTER, HELP_COLOR);
}

static void lab_projectiles_bot(const LabProjectiles *s, Input *in, Uint64 tick)
{
    (void)s;
    /* Sweep up and down across the field; hold FIRE (the launcher paces itself). */
    in->axis[AXIS_MOVE_Y] = ((tick / 120) % 2 == 0) ? 0.5f : -0.5f;
    in->down[ACTION_FIRE] = true;
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(projectiles, LabProjectiles, "PROJECTILES", "SLOW BOLTS: A WALL BURSTS THEM, A BOX IS HIT, A MISS EXPIRES. W/S: AIM  FIRE", "world", NULL);
