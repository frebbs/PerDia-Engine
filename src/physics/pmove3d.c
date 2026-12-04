/* =============================================================================
 * physics/pmove3d.c: a walking body's movement (see pmove3d.h)
 *
 * The method follows the Quake engines' player movement ("pmove"): Quake's
 * acceleration, friction and air control, Quake III's slide move, Quake's
 * step-up that keeps whichever move went further. Positions inside are the
 * box's CENTRE; the body keeps the feet.
 *
 * Every function takes the tuning ('t', read only: const) and, when it
 * asks the world anything, the world ('w'): neither is kept between calls.
 * ============================================================================= */
#include "physics/pmove3d.h"

#include <SDL3/SDL.h>

/* Not design numbers, the method's own: */
enum { MAX_CLIP_PLANES = 5, MAX_BUMPS = 4 };
static const float OVERCLIP = 1.001f;       /* clip a hair more than needed, so a slide never sinks into a plane */
static const float GROUND_PROBE = 0.01f;    /* the ground is looked for at least this far below the feet, metres */
static const float LEAVING_GROUND = 0.3f;   /* moving away from the ground faster than this (m/s): just jumped */
static const float TINY_SPEED = 0.003f;     /* slower than this, m/s: at rest */

PmoveTuning pmove3_default_tuning(void)
{
    return (PmoveTuning){
        .half_width = 0.4f, .height = 1.8f, .crouch_height = 1.2f,
        .eye_height = 1.6f, .crouch_eye_height = 1.0f, .eye_ease_speed = 5.0f, .eye_near = 0.05f,
        .move_speed = 10.0f, .crouch_speed = 3.5f, .ground_accelerate = 10.0f, .friction = 4.0f, .stop_speed = 3.1f,
        .air_accelerate = 10.0f, .air_speed_cap = 0.94f, .gravity = 25.0f, .jump_speed = 8.4f, .jump_hold_repeats = true,
        .step_height = 0.55f, .max_slope_degrees = 45.0f, .fly_speed = 9.0f, .fly_response = 8.0f,
    };
}

Vec3 pmove3_half(const PmoveTuning *t, bool crouched)
{
    const float h = crouched ? t->crouch_height : t->height;
    return vec3(t->half_width, h * 0.5f, t->half_width);
}

Vec3 pmove3_centre(const PmoveTuning *t, Vec3 feet, bool crouched)
{
    return vec3_add(feet, vec3(0.0f, pmove3_half(t, crouched).y, 0.0f));
}

static Vec3 feet_of(const PmoveTuning *t, Vec3 centre, bool crouched)
{
    return vec3_sub(centre, vec3(0.0f, pmove3_half(t, crouched).y, 0.0f));
}

static float target_eye(const PmoveBody *p, const PmoveTuning *t)
{
    return p->crouched ? t->crouch_eye_height : t->eye_height;
}

/* The world's trace (the callback), for the box centred at start. */
static void trace(const PmoveWorld *w, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    w->trace(w->user, start, end, half, out);
}

bool pmove3_box_fits(const PmoveWorld *w, Vec3 centre, Vec3 half)
{
    Trace3 t;
    trace(w, centre, centre, half, &t);
    return !t.start_solid;
}

void pmove3_spawn(PmoveBody *p, const PmoveTuning *t, Vec3 feet, float yaw)
{
    const float speed_scale = p->speed_scale > 0.0f ? p->speed_scale : 1.0f;   /* the game's speed outlives a respawn */
    SDL_memset(p, 0, sizeof *p);   /* sizeof *p: the whole struct p points to, in bytes */
    p->pos = p->prev_pos = feet;
    p->yaw = p->prev_yaw = yaw;
    p->eye = p->prev_eye = t->eye_height;
    p->ground_normal = vec3(0, 1, 0);
    p->ground_hit = -1;
    p->speed_scale = speed_scale;
}

float pmove3_ground_speed(const PmoveBody *p)
{
    return SDL_sqrtf(p->vel.x * p->vel.x + p->vel.z * p->vel.z);
}

/* The part of 'v' along the plane of normal 'n' (pushed a hair out of it). */
static Vec3 clip_velocity(Vec3 v, Vec3 n)
{
    float back = vec3_dot(v, n);
    back = back < 0.0f ? back * OVERCLIP : back / OVERCLIP;
    return vec3_sub(v, vec3_scale(n, back));
}

static bool walkable(const PmoveTuning *t, Vec3 normal)
{
    return normal.y >= SDL_cosf(t->max_slope_degrees * SDL_PI_F / 180.0f);
}

/* Looks just below the feet for ground to stand on. 'may_leave': moving
 * away from the ground counts as leaving it (just after a jump; not while
 * walking over a ramp's crest). */
static void ground_check(PmoveBody *p, const PmoveTuning *tu, const PmoveWorld *w, bool may_leave)
{
    const Vec3 c = pmove3_centre(tu, p->pos, p->crouched);
    /* A box resting on a slope is a trace's EPSILON from it along the
     * slope's normal: further than that straight down on a steep one. */
    const float steepest = SDL_cosf(tu->max_slope_degrees * SDL_PI_F / 180.0f);
    const float probe = SDL_max(GROUND_PROBE, 2.0f * BRUSH3_TRACE_EPSILON / SDL_max(steepest, 0.05f));
    Trace3 t;
    trace(w, c, vec3_sub(c, vec3(0.0f, probe, 0.0f)), pmove3_half(tu, p->crouched), &t);
    const bool leaving = may_leave && p->vel.y > 0.0f && vec3_dot(p->vel, t.normal) > LEAVING_GROUND;
    p->on_ground = false;
    p->ground_hit = -1;
    if (t.all_solid) {           /* stuck inside something: stand, so the keys can walk out */
        p->on_ground = true;
        p->ground_normal = vec3(0, 1, 0);
        return;
    }
    if (t.fraction >= 1.0f || leaving || !walkable(tu, t.normal)) {
        p->ground_normal = vec3(0, 1, 0);
        return;
    }
    p->on_ground = true;
    p->ground_normal = t.normal;
    p->ground_hit = t.hit;
}

/* Quake's acceleration: add speed along 'dir' until the velocity's share
 * along it reaches 'cap', at most accel * wish_speed * dt a tick. On the
 * ground cap = wish_speed. In the air the cap is small, but the push is
 * still sized by the full wish speed: the share along a direction across
 * the velocity stays small however fast the body goes, so turning while
 * strafing keeps adding speed. */
static void accelerate(PmoveBody *p, Vec3 dir, float wish_speed, float cap, float accel, float dt)
{
    const float add = cap - vec3_dot(p->vel, dir);
    if (add <= 0.0f) return;
    const float push = SDL_min(accel * wish_speed * dt, add);
    p->vel = vec3_add(p->vel, vec3_scale(dir, push));
}

/* Quake's ground friction: slower by speed * friction per second, but by
 * at least stop_speed * friction, so a slow body stops soon. */
static void friction(PmoveBody *p, const PmoveTuning *t, float dt)
{
    const float speed = vec3_length(p->vel);
    if (speed < TINY_SPEED) {
        p->vel = vec3(0, 0, 0);
        return;
    }
    const float control = SDL_max(speed, t->stop_speed);
    const float scale = SDL_max(speed - control * t->friction * dt, 0.0f) / speed;
    p->vel = vec3_scale(p->vel, scale);
}

/* A velocity along every plane touched so far (Quake III's clipping).
 * False if it is caught in a corner of three: then it stops. */
static bool clip_to_planes(PmoveBody *p, const Vec3 *planes, int count)
{
    for (int i = 0; i < count; i++) {
        if (vec3_dot(p->vel, planes[i]) >= TINY_SPEED) continue;   /* not going into this one */
        Vec3 v = clip_velocity(p->vel, planes[i]);
        for (int j = 0; j < count; j++) {
            if (j == i || vec3_dot(v, planes[j]) >= TINY_SPEED) continue;
            v = clip_velocity(v, planes[j]);
            if (vec3_dot(v, planes[i]) >= 0.0f) continue;
            /* Into both: slide along the crease where they meet. */
            const Vec3 crease = vec3_normalise(vec3_cross(planes[i], planes[j]), vec3(0, 0, 0));
            v = vec3_scale(crease, vec3_dot(crease, p->vel));
            for (int k = 0; k < count; k++) {
                if (k != i && k != j && vec3_dot(v, planes[k]) < TINY_SPEED) {   /* a third: a corner, stop */
                    p->vel = vec3(0, 0, 0);
                    return false;
                }
            }
        }
        p->vel = v;
        break;
    }
    return true;
}

/* Moves the centre 'c' by the velocity for 'dt', sliding along whatever it
 * touches (Quake III's PM_SlideMove). Returns true if anything was touched. */
static bool slide_move(PmoveBody *p, const PmoveTuning *tu, const PmoveWorld *w, Vec3 *c, float dt)
{
    const Vec3 half = pmove3_half(tu, p->crouched);
    Vec3 planes[MAX_CLIP_PLANES];
    int count = 0;
    if (p->on_ground) planes[count++] = p->ground_normal;
    planes[count++] = vec3_normalise(p->vel, vec3(0, 1, 0));   /* never turn back against the way it came */
    float left = dt;
    int bump = 0;
    for (; bump < MAX_BUMPS; bump++) {
        Trace3 t;
        trace(w, *c, vec3_add(*c, vec3_scale(p->vel, left)), half, &t);
        if (t.all_solid) {
            p->vel.y = 0.0f;
            return true;
        }
        if (t.fraction > 0.0f) *c = t.end;
        if (t.fraction >= 1.0f) break;
        left -= left * t.fraction;
        if (count >= MAX_CLIP_PLANES) {
            p->vel = vec3(0, 0, 0);
            return true;
        }
        /* The same plane again (a hair's rounding): nudge out along it. */
        int i = 0;
        while (i < count && vec3_dot(t.normal, planes[i]) <= 0.99f) i++;
        if (i < count) {
            p->vel = vec3_add(p->vel, vec3_scale(t.normal, TINY_SPEED));
            continue;
        }
        planes[count++] = t.normal;
        if (!clip_to_planes(p, planes, count)) return true;
    }
    return bump > 0;
}

static float flat_distance(Vec3 a, Vec3 b)
{
    return SDL_sqrtf((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z));
}

/* A slide move that climbs steps (on the ground). Returns how far up it stepped. */
static float step_slide_move(PmoveBody *p, const PmoveTuning *tu, const PmoveWorld *w, Vec3 *c, float dt)
{
    const Vec3 half = pmove3_half(tu, p->crouched);
    const Vec3 start_c = *c, start_v = p->vel;
    if (!slide_move(p, tu, w, c, dt)) return 0.0f;   /* nothing in the way */
    const Vec3 down_c = *c, down_v = p->vel;
    /* The same move from a step higher. */
    Trace3 t;
    trace(w, start_c, vec3_add(start_c, vec3(0.0f, tu->step_height, 0.0f)), half, &t);
    if (t.all_solid) return 0.0f;
    const float raised = t.end.y - start_c.y;
    *c = t.end;
    p->vel = start_v;
    slide_move(p, tu, w, c, dt);
    /* Then down onto the step. */
    trace(w, *c, vec3_sub(*c, vec3(0.0f, raised, 0.0f)), half, &t);
    const bool landed = !t.all_solid && t.fraction < 1.0f && walkable(tu, t.normal);
    if (!landed || flat_distance(t.end, start_c) <= flat_distance(down_c, start_c) + TINY_SPEED * dt) {
        *c = down_c;            /* the step did not help: keep the plain move */
        p->vel = down_v;
        return 0.0f;
    }
    *c = t.end;
    p->vel = clip_velocity(p->vel, t.normal);
    return c->y - down_c.y;
}

/* Walking off a step down: pressed back onto the ground below, if it is
 * within a step. Returns how far down (negative), 0 if not. */
static float stay_on_ground(const PmoveBody *p, const PmoveTuning *tu, const PmoveWorld *w, Vec3 *c)
{
    Trace3 t;
    trace(w, *c, vec3_sub(*c, vec3(0.0f, tu->step_height, 0.0f)), pmove3_half(tu, p->crouched), &t);
    if (t.start_solid || t.fraction >= 1.0f || t.fraction <= 0.0f || !walkable(tu, t.normal)) return 0.0f;
    const float dy = t.end.y - c->y;
    *c = t.end;
    return dy;
}

/* Crouching: the box is shorter, its feet where they were. Standing up
 * only when the full box has room. */
static void crouch(PmoveBody *p, const PmoveTuning *t, const PmoveWorld *w, bool want)
{
    if (want) {
        p->crouched = true;
    } else if (p->crouched && pmove3_box_fits(w, pmove3_centre(t, p->pos, false), pmove3_half(t, false))) {
        p->crouched = false;
    }
}

/* Jumps if JUMP is down and the feet are on the ground (and it is a new
 * press, unless held jumps repeat). True if it jumped. */
static bool jump(PmoveBody *p, const PmoveTuning *t, const PmoveCmd *cmd)
{
    const bool held = p->jump_held;
    p->jump_held = cmd->jump;
    if (!cmd->jump || !p->on_ground || (held && !t->jump_hold_repeats)) return false;
    /* Added to the speed up a slope (QuakeWorld's way), never to a fall. */
    p->vel.y = SDL_max(p->vel.y, 0.0f) + t->jump_speed;
    p->on_ground = false;
    return true;
}

/* The way the keys ask to go (flat, along the yaw) and how fast. */
static float wish(const PmoveBody *p, const PmoveTuning *t, const PmoveCmd *cmd, Vec3 *dir)
{
    const Vec3 forward = vec3(SDL_sinf(p->yaw), 0.0f, SDL_cosf(p->yaw));
    const Vec3 right = vec3(SDL_cosf(p->yaw), 0.0f, -SDL_sinf(p->yaw));
    const Vec3 v = vec3_add(vec3_scale(forward, cmd->forward), vec3_scale(right, cmd->side));
    const float len = SDL_min(vec3_length(v), 1.0f);   /* diagonals are not faster */
    *dir = vec3_normalise(v, vec3(0, 0, 0));
    const float scale = p->speed_scale > 0.0f ? p->speed_scale : 1.0f;   /* a body never spawned: 0 */
    return len * scale * (p->crouched ? t->crouch_speed : t->move_speed);
}

/* The eye eases towards its height: a step leaves it behind (at most a
 * step), crouching lowers it. It never rises out of the top of the box. */
static void ease_eye(PmoveBody *p, const PmoveTuning *t, float stepped, float dt)
{
    const float target = target_eye(p, t);
    if (stepped != 0.0f) p->eye = SDL_clamp(p->eye - stepped, target - t->step_height, target + t->step_height);
    const float most = t->eye_ease_speed * dt;
    p->eye += SDL_clamp(target - p->eye, -most, most);
    p->eye = SDL_min(p->eye, pmove3_half(t, p->crouched).y * 2.0f - t->eye_near);
}

void pmove3_tick(PmoveBody *p, const PmoveTuning *t, const PmoveWorld *w, const PmoveCmd *cmd, float dt)
{
    crouch(p, t, w, cmd->crouch);
    ground_check(p, t, w, true);
    const bool was_on_ground = p->on_ground;
    const bool jumped = jump(p, t, cmd);
    Vec3 dir;
    const float wish_speed = wish(p, t, cmd, &dir);
    Vec3 c = pmove3_centre(t, p->pos, p->crouched);
    float stepped = 0.0f;
    if (p->on_ground) {
        friction(p, t, dt);
        /* Along the floor's slope, so walking up a ramp goes up it. */
        dir = vec3_normalise(clip_velocity(dir, p->ground_normal), vec3(0, 0, 0));
        accelerate(p, dir, wish_speed, wish_speed, t->ground_accelerate, dt);
        const float speed = vec3_length(p->vel);
        p->vel = vec3_scale(vec3_normalise(clip_velocity(p->vel, p->ground_normal), vec3(0, 0, 0)), speed);
        stepped = step_slide_move(p, t, w, &c, dt);
    } else {
        accelerate(p, dir, wish_speed, SDL_min(wish_speed, t->air_speed_cap), t->air_accelerate, dt);
        p->vel.y -= t->gravity * dt;
        slide_move(p, t, w, &c, dt);
    }
    /* Walking on (not jumping, rising no faster than over a ramp's crest):
     * it keeps to the ground, pressed down onto it within a step. */
    const bool keep_down = was_on_ground && !jumped && p->vel.y <= t->jump_speed * 0.5f;
    p->pos = feet_of(t, c, p->crouched);
    ground_check(p, t, w, !keep_down);
    if (keep_down && !p->on_ground) {
        stepped += stay_on_ground(p, t, w, &c);
        p->pos = feet_of(t, c, p->crouched);
        ground_check(p, t, w, false);
    }
    if (p->on_ground) p->vel = clip_velocity(p->vel, p->ground_normal);   /* landed: no more falling */
    ease_eye(p, t, stepped, dt);
}

void pmove3_fly(PmoveBody *p, const PmoveTuning *t, const PmoveCmd *cmd, float dt)
{
    /* The view's axes (as render3d/view3d.h's camera): yaw 0 looks north,
     * pitch tips the view DOWN. */
    const float sy = SDL_sinf(p->yaw), cy = SDL_cosf(p->yaw);
    const float sp = SDL_sinf(p->pitch), cp = SDL_cosf(p->pitch);
    const Vec3 forward = vec3(sy * cp, -sp, cy * cp);
    const Vec3 right = vec3(cy, 0.0f, -sy);
    const float up = (cmd->jump ? 1.0f : 0.0f) - (cmd->crouch ? 1.0f : 0.0f);
    Vec3 want = vec3_add(vec3_scale(forward, cmd->forward), vec3_scale(right, cmd->side));
    want = vec3_add(want, vec3(0.0f, up, 0.0f));
    const float len = vec3_length(want);
    if (len > 1.0f) want = vec3_scale(want, 1.0f / len);
    const float k = SDL_min(1.0f, t->fly_response * dt);
    p->vel = vec3_lerp(p->vel, vec3_scale(want, t->fly_speed), k);
    p->pos = vec3_add(p->pos, vec3_scale(p->vel, dt));
    p->on_ground = false;
    p->ground_hit = -1;
    ease_eye(p, t, 0.0f, dt);
}
