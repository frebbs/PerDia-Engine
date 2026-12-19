/* =============================================================================
 * game/combat.c: the gun and the engine's systems in play (see combat.h)
 *
 * Every system keeps its own pool and hands back this tick's events; this
 * file reads them through one table (systems/events3d.h) and does the game's part: the score, the HUD's message,
 * the player's health, a blast's light, the game's events for the sounds,
 * stats and achievements (game/events.def).
 * ============================================================================= */
#include "game/combat.h"

#include <SDL3/SDL.h>
#include "core/tuning.h"
#include "physics/collide3d.h"   /* Ray3, Aabb3, ray3_aabb */
#include "systems/events3d.h"     /* the systems' events through a table (below) */

void combat_add_score(World *w, int points, Vec3 at)
{
    const int gained = run_points(points, difficulty_profile(w->difficulty)->score_multiplier);
    if (gained <= 0) return;
    w->score += gained;
    world_emit(w, EVT_SCORE_CHANGED, gained, at);
    for (int due = run_lives_due(w->score, &w->next_extra_life, tune.extra_life_every); due > 0; due--) {
        if (run_life_won(&w->lives, tune.lives_max)) world_emit_centred(w, EVT_EXTRA_LIFE, 0);
    }
}

static void walker_killed(World *w, int i)
{
    w->kills++;
    combat_add_score(w, tune.score_walker, w->walkers.items[i].body.pos);
    world_emit(w, EVT_WALKER_DOWN, w->walkers.items[i].kind, w->walkers.items[i].body.pos);
}

/* ---- The systems' events: a table (systems/events3d.h) ----------------------------------- */

/* The rules an engine event brings beside its game event. Each returns the value to emit. */
static int act_score_pickup(void *user, const Events3Event *ev, int value)
{
    combat_add_score(user, tune.score_pickup, ev->pos);
    return value;
}

static int act_locked(void *user, const Events3Event *ev, int value)
{
    World *w = user;
    (void)ev;
    w->message = MSG_NEED_KEY;
    w->message_age = 0.0f;
    return value;
}

static int act_blow(void *user, const Events3Event *ev, int value)
{
    combat_hurt_player(user, value, ev->pos);   /* the row's value is the blow's damage */
    return value;
}

/* A blast: its light, the score and the shake; the game event's value is its distance in metres. */
static int act_blast(void *user, const Events3Event *ev, int value)
{
    World *w = user;
    const Blast3 *b = &ev->hazard->blast;   /* borrowed: points into the hazards' event list */
    (void)value;
    w->flashes[w->next_flash] = (BlastFlash){ true, b->pos, b->radius, 0.0f };
    w->next_flash = (w->next_flash + 1) % FLASH_MAX;
    combat_add_score(w, tune.score_barrel, b->pos);
    const float dist = vec3_length(vec3_sub(b->pos, w->player.body.pos));
    shake_add(&w->shake, tune.trauma_blast * SDL_clamp(1.0f - dist / 25.0f, 0.0f, 1.0f), 1.0f);
    return (int)dist;
}

/* engine event -> game event (the value of a pickup's is its kind). */
static const Events3Row ENGINE_EVENTS[] = {
    { EVENTS3_PICKUPS, PICKUP3_EV_TAKEN,     EVENTS3_ANY,   EVENTS3_NONE,       EVENTS3_VALUE_ZERO,   act_score_pickup },
    { EVENTS3_PICKUPS, PICKUP3_EV_TAKEN,     PICKUP_KEY,    EVT_KEY_TAKEN,      EVENTS3_VALUE_TYPE,   NULL },
    { EVENTS3_PICKUPS, PICKUP3_EV_TAKEN,     PICKUP_HEALTH, EVT_PICKUP_TAKEN,   EVENTS3_VALUE_TYPE,   NULL },
    { EVENTS3_PICKUPS, PICKUP3_EV_TAKEN,     PICKUP_AMMO,   EVT_PICKUP_TAKEN,   EVENTS3_VALUE_TYPE,   NULL },
    { EVENTS3_DOORS,   DOOR3_EV_OPENED,      EVENTS3_ANY,   EVT_DOOR_OPENED,    EVENTS3_VALUE_TYPE,   NULL },
    { EVENTS3_DOORS,   DOOR3_EV_LOCKED_BUMP, EVENTS3_ANY,   EVT_DOOR_LOCKED,    EVENTS3_VALUE_TYPE,   act_locked },
    { EVENTS3_WALKERS, WALKER3_EV_HIT,       EVENTS3_ANY,   EVENTS3_NONE,       EVENTS3_VALUE_AMOUNT, act_blow },
    { EVENTS3_WALKERS, WALKER3_EV_SPOTTED,   EVENTS3_ANY,   EVT_WALKER_SPOTTED, EVENTS3_VALUE_TYPE,   NULL },
    { EVENTS3_WALKERS, WALKER3_EV_SWING,     EVENTS3_ANY,   EVT_WALKER_SWING,   EVENTS3_VALUE_TYPE,   NULL },
    { EVENTS3_HAZARDS, HAZARD3_EV_BLAST,     EVENTS3_ANY,   EVT_BARREL_BLAST,   EVENTS3_VALUE_ZERO,   act_blast },
};

static void emit_cb(void *user, int event, int value, Vec3 at) { world_emit(user, (EventType)event, value, at); }

static Events3Map engine_events(World *w)
{
    return (Events3Map){ ENGINE_EVENTS, (int)SDL_arraysize(ENGINE_EVENTS), emit_cb, w };
}

/* ---- The gun ---------------------------------------------------------------------------- */

/* The nearest walker the shot's line a -> a + dir * len meets: its index and distance, -1 none. */
static int walker_on_line(const World *w, Vec3 a, Vec3 dir, float len, float *dist)
{
    const Walker3World ww = world_walker_world(w);
    int best = -1;
    for (int i = 0; i < WALKERS3_MAX; i++) {
        if (!walker3_alive(&w->walkers.items[i])) continue;
        Aabb3 box;
        walkers3_box(&w->walkers, &ww, i, &box.min, &box.max);
        if (w->walkers.items[i].kind == 1) box.max.y = box.min.y + 0.9f;   /* a hound is low */
        Hit3 hit;
        if (ray3_aabb((Ray3){ a, dir }, box, &hit) && hit.t >= 0.0f && hit.t < len) {
            len = hit.t;
            best = i;
        }
    }
    *dist = len;
    return best;
}

/* Notes where a shot landed (a place, the way debris leaves, the tick) for the drawing's particles. */
static void record_impact(World *w, ImpactKind kind, Vec3 pos, Vec3 dir)
{
    w->impacts[w->next_impact] = (ShotImpact){ true, kind, pos, dir, w->ticks };
    w->next_impact = (w->next_impact + 1) % IMPACT_MAX;
}

void combat_fire(World *w, const Input *in, float dt)
{
    Player *p = &w->player;
    p->fire_cooldown = SDL_max(0.0f, p->fire_cooldown - dt);
    if (!input_down(in, ACTION_FIRE) || p->fire_cooldown > 0.0f || p->ammo <= 0) return;
    p->fire_cooldown = tune.fire_cooldown;
    p->ammo--;
    /* Along the view: yaw 0 north, a quarter turn east; pitch down from level. */
    const float cp = SDL_cosf(p->body.pitch);
    const Vec3 dir = vec3(SDL_sinf(p->body.yaw) * cp, -SDL_sinf(p->body.pitch), SDL_cosf(p->body.yaw) * cp);
    const Vec3 eye = vec3_add(p->body.pos, vec3(0, p->body.eye, 0));
    const Vec3 far = vec3_add(eye, vec3_scale(dir, tune.shot_range));
    Trace3 t;
    world_trace(w, eye, far, vec3(0, 0, 0), &t);   /* walls, doors and barrels */
    float wall = t.fraction * tune.shot_range, walker_dist = wall;
    const int walker = walker_on_line(w, eye, dir, wall, &walker_dist);
    const int barrel = (walker < 0 && t.hit >= HIT_BARRELS) ? t.hit - HIT_BARRELS : -1;
    const float reach = walker >= 0 ? walker_dist : wall;
    w->shot_from = vec3_add(eye, vec3_add(vec3_scale(dir, 0.6f), vec3(0, -0.15f, 0)));
    w->shot_to = vec3_add(eye, vec3_scale(dir, reach));
    w->shot_age = 0.0f;
    w->shot_tick = w->ticks;
    if (walker >= 0) {
        record_impact(w, IMPACT_WALKER, w->shot_to, vec3_scale(dir, -1.0f));
    } else if (t.fraction < 1.0f) {   /* a wall, door, floor or barrel: debris leaves along its normal */
        const bool has_normal = vec3_length(t.normal) > 0.5f;
        record_impact(w, IMPACT_SURFACE, w->shot_to, has_normal ? t.normal : vec3_scale(dir, -1.0f));
    }
    world_emit(w, EVT_SHOT_FIRED, 0, eye);
    if (walker >= 0) {
        if (walkers3_hurt(&w->walkers, walker, tune.shot_damage, vec3(dir.x, 0, dir.z))) walker_killed(w, walker);
    } else if (barrel >= 0) {
        hazards3_hurt(&w->hazards, barrel, tune.shot_damage);
    } else {
        w->wave_misses++;
    }
}

/* ---- Pickups ---------------------------------------------------------------------------- */

/* The pool asks: does the player take it? Yes when it does something. */
static bool want_pickup(void *user, int body, int pickup, int kind, int amount)
{
    World *w = user;
    Player *p = &w->player;
    (void)body;
    (void)pickup;   /* (a game that keeps a note for each pickup reads it here) */
    const int health_max = (int)((float)tune.player_health * ship_def(w->ship)->health);
    switch (kind) {
    case PICKUP_HEALTH:
        if (p->health >= health_max) return false;
        p->health = SDL_min(health_max, p->health + amount);
        break;
    case PICKUP_AMMO:
        if (p->ammo >= tune.ammo_max) return false;
        p->ammo = SDL_min(tune.ammo_max, p->ammo + amount);
        break;
    case PICKUP_KEY:
        p->keys = keys3_with(p->keys, amount);
        w->message = MSG_GOT_KEY;
        w->message_age = 0.0f;
        break;
    default: return false;
    }
    p->pickup_flash = 1.0f;
    return true;
}

void combat_pickups(World *w, float dt)
{
    pickups3_tick(&w->pickups, dt);
    const Player *p = &w->player;
    if (!p->alive) return;
    const Vec3 c = pmove3_centre(&w->move, p->body.pos, p->body.crouched), h = pmove3_half(&w->move, p->body.crouched);
    (void)pickups3_collect(&w->pickups, 0, c, h, want_pickup, w);
    const Events3Map map = engine_events(w);
    (void)events3_pickups(&map, &w->pickups);
}

/* ---- Doors ---------------------------------------------------------------------------------- */

void combat_doors(World *w, float dt)
{
    Door3Body bodies[1 + WALKERS3_MAX];   /* the player and every walker: on the stack, rebuilt each tick */
    int n = 0;
    const Player *p = &w->player;
    if (p->alive) {
        const Vec3 c = pmove3_centre(&w->move, p->body.pos, p->body.crouched), h = pmove3_half(&w->move, p->body.crouched);
        bodies[n++] = (Door3Body){ vec3_sub(c, h), vec3_add(c, h), p->keys, DOOR3_BODY_OPENS | DOOR3_BODY_TOLD, -1 };
    }
    const Walker3World ww = world_walker_world(w);
    for (int i = 0; i < WALKERS3_MAX; i++) {
        const Walker3 *m = &w->walkers.items[i];
        if (!m->active) continue;
        Door3Body *b = &bodies[n++];
        walkers3_box(&w->walkers, &ww, i, &b->lo, &b->hi);
        b->keys = 0;
        b->flags = walker3_alive(m) ? DOOR3_BODY_OPENS : 0;   /* a body lying in a doorway only holds it open */
        b->id = i;
    }
    doors3_tick(&w->doors, bodies, n, dt);
    const Events3Map map = engine_events(w);
    (void)events3_doors(&map, &w->doors);
}

/* ---- Walkers ---------------------------------------------------------------------------------- */

void combat_walkers(World *w, float dt)
{
    const Walker3World ww = world_walker_world(w);
    nav3d_budget(&w->nav, tune.nav_budget);
    walkers3_tick(&w->walkers, &ww, w->player.body.pos, w->player.alive, dt);
    walkers3_separate(&w->walkers, &ww, w->player.alive ? &w->player.body : NULL);
    const Events3Map map = engine_events(w);
    (void)events3_walkers(&map, &w->walkers);
}

/* ---- Barrels ------------------------------------------------------------------------------------ */

static bool open_cb(void *user, Vec3 a, Vec3 b)
{
    return world_open_line(user, a, b);
}

/* A blast's damage: every walker and the player in reach, sheltered by walls. */
static void blast_cb(void *user, const Blast3 *b)
{
    World *w = user;
    const Hazards3World hw = { w, open_cb, NULL };
    const Walker3World ww = world_walker_world(w);
    for (int i = 0; i < WALKERS3_MAX; i++) {
        if (!walker3_alive(&w->walkers.items[i])) continue;
        Vec3 lo, hi;
        walkers3_box(&w->walkers, &ww, i, &lo, &hi);
        const int amount = hazards3_damage_to_box(b, lo, hi);
        if (amount <= 0 || !hazards3_reaches(&hw, b->pos, lo, hi)) continue;
        const Vec3 away = vec3_normalise(vec3(lo.x + hi.x - 2.0f * b->pos.x, 0, lo.z + hi.z - 2.0f * b->pos.z), vec3(0, 0, 1));
        if (walkers3_hurt(&w->walkers, i, amount, away)) walker_killed(w, i);
    }
    Player *p = &w->player;
    if (!p->alive) return;
    const Vec3 c = pmove3_centre(&w->move, p->body.pos, p->body.crouched), h = pmove3_half(&w->move, p->body.crouched);
    const int amount = hazards3_damage_to_box(b, vec3_sub(c, h), vec3_add(c, h));
    if (amount <= 0 || !hazards3_reaches(&hw, b->pos, vec3_sub(c, h), vec3_add(c, h))) return;
    const Vec3 dir = vec3_normalise(vec3_add(vec3_sub(c, b->pos), vec3(0, 0.5f, 0)), vec3(0, 1, 0));
    p->body.vel = vec3_add(p->body.vel, vec3_scale(dir, tune.blast_push * (float)amount / SDL_max(b->damage, 1.0f)));
    combat_hurt_player(w, amount, b->pos);
}

void combat_hazards(World *w, float dt)
{
    const Hazards3World hw = { w, open_cb, blast_cb };
    hazards3_tick(&w->hazards, &hw, dt);
    const Events3Map map = engine_events(w);
    (void)events3_hazards(&map, &w->hazards);
}
