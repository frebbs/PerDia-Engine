/* =============================================================================
 * systems/units3d.c: the standing and the hovering units' minds and bodies (see systems/units3d.h)
 *
 * One tick of a unit, in this order:
 *   1. its clocks run (state_time, shot_age, the cooldown, the hurt flash);
 *   2. a DEAD one only falls (a hovering wreck) and is done;
 *   3. it SEES the target or not: in sight range, a clear line (the game's
 *      'sees' callback) from its eye to the target's middle;
 *   4. IDLE: a hovering unit slows to a halt, a standing one sweeps; seeing
 *      the target starts TRACK (SPOTTED, and a breath before the first shot);
 *   5. TRACK: it forgets the target lose_time seconds after it last saw it;
 *      otherwise it turns to it and a standing unit fires bursts while a
 *      hovering one flies to its stand-off spot and fires single shots.
 * A shot is an EVENT; the game makes the bolt (see units3d.h).
 * ============================================================================= */
#include "systems/units3d.h"

#include <SDL3/SDL.h>
#include "physics/collide3d.h"   /* collide3_slide */

/* A unit that touches down and no longer falls faster than this has landed, metres a second. */
static const float LANDED_SPEED = 0.5f;

Unit3Config unit3_config_default(Unit3Mode mode)
{
    Unit3Config c = { .mode = mode, .health = 90, .sight_range = 16.0f, .lose_time = 3.0f, .react_time = 0.6f, .turn_rate = 2.2f,
                      .eye_height = 1.0f, .box_centre = { 0.0f, 0.6f, 0.0f }, .box_half = { 0.4f, 0.6f, 0.4f }, .hurt_fade = 3.0f,
                      .damage = 6, .cooldown = 2.4f, .spread = 0.03f, .burst = 3, .burst_gap = 0.14f, .aim_ok = 0.12f,
                      .scan_arc = 0.8f, .scan_rate = 0.6f };
    if (mode == UNIT3_HOVER) {
        c.health = 45;
        c.sight_range = 18.0f;
        c.turn_rate = 4.0f;
        c.eye_height = 0.0f;
        c.box_centre = vec3(0.0f, 0.0f, 0.0f);
        c.box_half = vec3(0.4f, 0.25f, 0.4f);
        c.damage = 7;
        c.cooldown = 1.8f;
        c.speed = 3.2f;
        c.accel = 3.0f;
        c.hover_height = 2.3f;
        c.standoff = 6.5f;
        c.slow_range = 2.0f;
        c.orbit = 0.35f;
        c.knock = 2.5f;
    }
    return c;
}

void units3_init(Units3 *us, const Unit3Config *cfg)
{
    SDL_memset(us, 0, sizeof *us);   /* sizeof *us: the whole pool's bytes (every array is inside the struct) */
    const Unit3Config c = cfg != NULL ? *cfg : unit3_config_default(UNIT3_STAND);
    for (int k = 0; k < UNITS3_KINDS; k++) us->kinds[k] = c;
}

/* The config of unit 'u''s kind. The pointer points INTO the pool: borrowed, valid as long as it is. */
static const Unit3Config *config(const Units3 *us, const Unit3 *u)
{
    return &us->kinds[SDL_clamp(u->kind, 0, UNITS3_KINDS - 1)];
}

int units3_spawn(Units3 *us, int kind, Vec3 foot, float yaw, Uint64 seed, int tag)
{
    for (int i = 0; i < UNITS3_MAX; i++) {
        Unit3 *u = &us->items[i];
        if (u->active) continue;
        const int k = SDL_clamp(kind, 0, UNITS3_KINDS - 1);
        const Unit3Config *c = &us->kinds[k];
        *u = (Unit3){ .active = true, .kind = k, .state = UNIT3_IDLE, .yaw = yaw, .prev_yaw = yaw, .home_yaw = yaw, .tag = tag,
                      .health = c->health, .shot_age = 1e9f };   /* its last shot: long ago */
        u->pos = c->mode == UNIT3_HOVER ? vec3_add(foot, vec3(0.0f, c->hover_height, 0.0f)) : foot;
        u->prev_pos = u->pos;
        rng_seed(&u->rng, seed, 7u + (Uint64)i);
        return i;
    }
    us->dropped++;
    return -1;
}

bool unit3_alive(const Unit3 *u)
{
    return u->active && u->state != UNIT3_DEAD;
}

int units3_alive_count(const Units3 *us)
{
    int n = 0;
    for (int i = 0; i < UNITS3_MAX; i++) n += unit3_alive(&us->items[i]) ? 1 : 0;
    return n;
}

Vec3 units3_eye(const Units3 *us, const Unit3 *u)
{
    return vec3_add(u->pos, vec3(0.0f, config(us, u)->eye_height, 0.0f));
}

void units3_box(const Units3 *us, int i, Vec3 *lo, Vec3 *hi)
{
    if (i < 0 || i >= UNITS3_MAX) {   /* no such unit: an empty box at the origin */
        *lo = *hi = vec3(0.0f, 0.0f, 0.0f);
        return;
    }
    const Unit3 *u = &us->items[i];
    const Unit3Config *c = config(us, u);
    const Vec3 mid = vec3_add(u->pos, c->box_centre);
    *lo = vec3_sub(mid, c->box_half);
    *hi = vec3_add(mid, c->box_half);
}

/* ---- Events ---------------------------------------------------------------------------- */

static void emit(Units3 *us, Unit3Event ev)
{
    if (us->event_count >= UNITS3_EVENTS) {
        us->dropped++;
        return;
    }
    us->events[us->event_count++] = ev;
}

/* An event of 'kind' for unit 'i' with the fields every kind has; FIRE adds its own after. */
static Unit3Event event_of(const Units3 *us, Unit3EventKind kind, int i, int damage)
{
    const Unit3 *u = &us->items[i];
    return (Unit3Event){ .kind = kind, .unit = i, .type = u->kind, .damage = damage, .pos = u->pos };
}

/* Drops what the game read after the tick before and keeps the newer. */
static void drop_read_events(Units3 *us)
{
    const int read = SDL_clamp(us->ticked_events, 0, us->event_count);
    const int kept = us->event_count - read;
    if (read > 0 && kept > 0) SDL_memmove(us->events, us->events + read, (size_t)kept * sizeof us->events[0]);
    us->event_count = kept;
}

static void set_state(Unit3 *u, Unit3State s)
{
    u->state = s;
    u->state_time = 0.0f;
}

/* ---- Turning, flying, firing -------------------------------------------------------------- */

/* Turns 'u' towards the direction 'want' (radians) at 'rate' radians a second; returns how far off it still is. */
static float turn_to(Unit3 *u, float want, float rate, float dt)
{
    const float err = angle_delta(u->yaw, want);
    const float step = SDL_clamp(err, -rate * dt, rate * dt);
    u->yaw = angle_delta(0.0f, u->yaw + step);
    return SDL_fabsf(err - step);
}

static float turn_to_target(Unit3 *u, const Unit3Target *tg, float rate, float dt)
{
    const Vec3 d = vec3_sub(tg->feet, u->pos);
    return turn_to(u, SDL_atan2f(d.x, d.z), rate, dt);
}

/* Moves a hovering unit by its velocity for 'dt', its box stopped by whatever
 * is solid (it slides along what it touches). True if it touched something. */
static bool fly(Unit3 *u, const Unit3Config *c, const Unit3World *w, float dt)
{
    if (w->move.trace == NULL) return true;   /* no world to move through: it stays (and counts as touching) */
    Trace3 t;
    w->move.trace(w->move.user, u->pos, vec3_add(u->pos, vec3_scale(u->vel, dt)), c->box_half, &t);
    if (t.start_solid) return true;
    u->pos = t.end;
    if (t.fraction >= 1.0f) return false;
    u->vel = collide3_slide(u->vel, t.normal);
    return true;
}

/* A dead hovering unit falls until something stops it. */
static void fall(Unit3 *u, const Unit3Config *c, const Unit3World *w, float gravity, float dt)
{
    if (u->settled) return;
    u->vel.y -= gravity * dt;
    if (fly(u, c, w, dt) && SDL_fabsf(u->vel.y) < LANDED_SPEED) {   /* it touched and is no longer falling: the floor */
        u->vel = vec3(0.0f, 0.0f, 0.0f);
        u->settled = true;
    }
}

/* One shot from unit 'i' at the target's middle, a little off true: the
 * muzzle as the unit is posed now (the callback), moved to the eye if a wall
 * is between the two, the aim from there, thrown off by the spread. */
static void fire(Units3 *us, const Unit3World *w, int i, const Unit3Target *tg)
{
    Unit3 *u = &us->items[i];
    const Unit3Config *c = config(us, u);
    u->shot_age = 0.0f;   /* first: the recoil of THIS shot is part of the pose the muzzle is read from */
    const int shot = u->shots++;
    const Vec3 eye = units3_eye(us, u);
    Vec3 from = w->muzzle != NULL ? w->muzzle(w->user, i, shot) : eye;
    if (w->sees != NULL && !w->sees(w->user, eye, from)) from = eye;   /* no shot starts behind a wall */
    Vec3 dir = vec3_normalise(vec3_sub(tg->middle, from), vec3(0.0f, 0.0f, 1.0f));
    const float s = c->spread;
    dir = vec3_normalise(vec3_add(dir, vec3(rng_float_range(&u->rng, -s, s), rng_float_range(&u->rng, -s, s),
                                            rng_float_range(&u->rng, -s, s))), dir);
    Unit3Event ev = event_of(us, UNIT3_EV_FIRE, i, c->damage);
    ev.muzzle = from;
    ev.aim = dir;
    ev.shot = shot;
    emit(us, ev);
}

/* ---- The minds ------------------------------------------------------------------------------ */

/* An idle standing unit sweeps slowly from side to side of the way it was set facing: its clock is its own age, so the sweep is the same in every replay. */
static void stand_scan(Unit3 *u, const Unit3Config *c, float dt)
{
    (void)turn_to(u, u->home_yaw + c->scan_arc * SDL_sinf(u->age * c->scan_rate), c->turn_rate, dt);
}

/* A standing unit that tracks: it turns; aimed and rested it starts a burst; a burst's shots go one by one. */
static void stand_track(Units3 *us, const Unit3World *w, int i, const Unit3Target *tg, bool sees, float dt)
{
    Unit3 *u = &us->items[i];
    const Unit3Config *c = config(us, u);
    const float off = turn_to_target(u, tg, c->turn_rate, dt);
    if (u->burst_left > 0) {
        u->burst_clock -= dt;
        if (u->burst_clock > 0.0f) return;
        if (sees) fire(us, w, i, tg);
        u->burst_left--;
        u->burst_clock = c->burst_gap;
        if (u->burst_left == 0) u->cooldown = c->cooldown;
        return;
    }
    if (sees && u->cooldown <= 0.0f && off < c->aim_ok) {
        u->burst_left = c->burst;
        u->burst_clock = 0.0f;
    }
}

/* A hovering unit that tracks: to a spot at its stand-off distance from the
 * target, at its hover height over the target's feet, drifting round it; single shots. */
static void hover_track(Units3 *us, const Unit3World *w, int i, const Unit3Target *tg, bool sees, float dt)
{
    Unit3 *u = &us->items[i];
    const Unit3Config *c = config(us, u);
    (void)turn_to_target(u, tg, c->turn_rate, dt);
    const Vec3 feet = tg->feet;
    const Vec3 away = vec3_normalise(vec3(u->pos.x - feet.x, 0.0f, u->pos.z - feet.z), vec3(0.0f, 0.0f, 1.0f));
    Vec3 spot = vec3_add(feet, vec3_scale(away, c->standoff));
    spot.y = feet.y + c->hover_height;
    const Vec3 to = vec3_sub(spot, u->pos);
    const float far = vec3_length(to);
    /* Full speed when far from its spot, slower as it comes to it; plus a drift across, the way it circles. */
    Vec3 want = vec3_scale(vec3_normalise(to, vec3(0.0f, 0.0f, 0.0f)), c->speed * SDL_min(1.0f, far / c->slow_range));
    want = vec3_add(want, vec3_scale(vec3(away.z, 0.0f, -away.x), c->speed * c->orbit));
    u->vel = vec3_lerp(u->vel, want, SDL_min(1.0f, c->accel * dt));
    (void)fly(u, c, w, dt);
    if (sees && u->cooldown <= 0.0f) {
        fire(us, w, i, tg);
        u->cooldown = c->cooldown;
    }
}

/* One unit's whole tick after its clocks (steps 3 to 5 of the list at the top). */
static void think(Units3 *us, const Unit3World *w, int i, const Unit3Target *tg, float dt)
{
    Unit3 *u = &us->items[i];
    const Unit3Config *c = config(us, u);
    const bool hover = c->mode == UNIT3_HOVER;
    u->age += dt;
    const Vec3 eye = units3_eye(us, u);
    const bool sees = tg->alive && vec3_length(vec3_sub(tg->middle, eye)) <= c->sight_range
                      && (w->sees == NULL || w->sees(w->user, eye, tg->middle));
    if (u->state == UNIT3_IDLE) {
        if (hover) {   /* hangs where it is, slowing */
            u->vel = vec3_scale(u->vel, SDL_max(0.0f, 1.0f - c->accel * dt));
            (void)fly(u, c, w, dt);
        }
        if (!sees) {
            if (!hover) stand_scan(u, c, dt);
            return;
        }
        set_state(u, UNIT3_TRACK);
        u->cooldown = SDL_max(u->cooldown, c->react_time);   /* a breath between seeing and firing */
        emit(us, event_of(us, UNIT3_EV_SPOTTED, i, 0));
    }
    if (sees) u->state_time = 0.0f;   /* TRACK's clock counts the seconds since it last saw the target */
    if (!tg->alive || u->state_time > c->lose_time) {
        set_state(u, UNIT3_IDLE);
        u->burst_left = 0;
        return;
    }
    if (hover) hover_track(us, w, i, tg, sees, dt);
    else stand_track(us, w, i, tg, sees, dt);
}

void units3_tick(Units3 *us, const Unit3World *w, const Unit3Target *target, float dt)
{
    drop_read_events(us);
    PmoveTuning fallback = pmove3_default_tuning();
    const float gravity = (w->tuning != NULL ? w->tuning : &fallback)->gravity;
    for (int i = 0; i < UNITS3_MAX; i++) {
        Unit3 *u = &us->items[i];
        if (!u->active) continue;
        const Unit3Config *c = config(us, u);
        u->prev_pos = u->pos;
        u->prev_yaw = u->yaw;
        u->state_time += dt;
        u->shot_age += dt;
        u->cooldown = SDL_max(0.0f, u->cooldown - dt);
        u->hurt_flash = SDL_max(0.0f, u->hurt_flash - dt * c->hurt_fade);
        if (u->state == UNIT3_DEAD) {
            if (c->mode == UNIT3_HOVER) fall(u, c, w, gravity, dt);
            continue;
        }
        think(us, w, i, target, dt);
    }
    us->ticked_events = us->event_count;
}

bool units3_hurt(Units3 *us, int i, int amount, Vec3 dir)
{
    if (i < 0 || i >= UNITS3_MAX || amount <= 0) return false;
    Unit3 *u = &us->items[i];
    if (!unit3_alive(u)) return false;
    const Unit3Config *c = config(us, u);
    u->health -= amount;
    u->hurt_flash = 1.0f;
    if (u->state == UNIT3_IDLE) {   /* struck from out of sight: it wakes and turns */
        set_state(u, UNIT3_TRACK);
        u->cooldown = SDL_max(u->cooldown, c->react_time);
    }
    if (c->mode == UNIT3_HOVER) u->vel = vec3_add(u->vel, vec3_scale(dir, c->knock));
    if (u->health > 0) {
        emit(us, event_of(us, UNIT3_EV_HURT, i, amount));
        return false;
    }
    set_state(u, UNIT3_DEAD);
    u->burst_left = 0;
    emit(us, event_of(us, UNIT3_EV_DIED, i, amount));
    return true;
}
