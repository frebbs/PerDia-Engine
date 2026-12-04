/* =============================================================================
 * systems/walker3d.c: the walkers' minds and bodies (see systems/walker3d.h)
 *
 * Each tick its MIND picks what the body asks for (a PmoveCmd, as a
 * player's keys would), then pmove3_tick moves the body as it moves a
 * player. Finding the way (CHASE, and WANDER on a map):
 *   1. where it stands and where it is going, as nav nodes;
 *   2. if a straight walk there is safe (nav3d_line: linked nodes all the
 *      way: no wall, no gap), it walks straight;
 *   3. otherwise, every cfg.repath seconds it asks for the flow field to the
 *      goal's node (shared by every walker going there), follows it downhill
 *      a few nodes and walks to the FURTHEST of them it can reach in a
 *      straight line, so the corners come off the grid's zigzag; with no way
 *      there it goes to the node nearest the goal it can reach, and waits.
 * The search has a budget of nodes a tick (nav3d_budget), so it may not have
 * reached the walker's node yet. find_way then answers "stand here" too, but
 * says so ('*unfinished'): "no way" and "not known yet" are different
 * answers, and a wanderer that took the second for "arrived" would idle
 * where it stands. The numbers of the chase are a config.
 * ============================================================================= */
#include "systems/walker3d.h"

#include <SDL3/SDL.h>

enum { LOOKAHEAD = 10 };                 /* flow nodes looked ahead for a straight walk */
static const float CHEST = 1.2f;         /* it looks at the target's chest above its feet */
static const float FIND_BELOW = 0.6f;    /* its node is at most this far under its feet */
static const float TARGET_BELOW = 3.0f;  /* the target may be in the air */
static const float NEAR_RADIUS = 3.0f;   /* else the goal's node is the nearest this near */
static const float ARRIVED = 0.3f;       /* nearer its aim than this: there, metres */
static const float CLOSE = 0.6f;         /* nearer the target than this share of its reach: it stops */
static const float WALK_WRAP = 128.0f * SDL_PI_F;
static const float RETREAT_STEP = 1.0f;   /* a retreat is tried as a step this long, metres, before the map's say */

Walker3Config walker3_config_default(void)
{
    return (Walker3Config){ .health = 60, .speed = 2.6f, .wander_speed = 1.2f, .turn_rate = 4.0f, .sight_range = 24.0f,
                            .lose_time = 8.0f, .reach = 1.5f, .reach_height = 1.2f, .damage = 10, .windup = 0.45f,
                            .recover = 0.5f, .cooldown = 1.3f, .hurt_time = 0.35f, .pain_chance = 0.6f, .idle_time = 2.0f,
                            .wander_time = 6.0f, .wander_radius = 6.0f, .repath = 0.4f, .eye_height = 1.55f,
                            .stride = 2.2f, .knockback = 0.08f, .muzzle_ahead = 0.4f };
}

void walkers3_init(Walkers3 *ws, const Walker3Config *cfg)
{
    SDL_memset(ws, 0, sizeof *ws);
    const Walker3Config c = cfg != NULL ? *cfg : walker3_config_default();
    for (int k = 0; k < WALKERS3_KINDS; k++) ws->kinds[k] = c;
}

static const Walker3Config *config(const Walkers3 *ws, const Walker3 *m)
{
    return &ws->kinds[SDL_clamp(m->kind, 0, WALKERS3_KINDS - 1)];
}

static const PmoveTuning *tuning_of(const Walker3World *w, PmoveTuning *fallback)
{
    if (w != NULL && w->tuning != NULL) return w->tuning;
    *fallback = pmove3_default_tuning();
    return fallback;
}

int walkers3_spawn(Walkers3 *ws, int kind, Vec3 feet, float yaw, Uint64 seed, const PmoveTuning *t)
{
    for (int i = 0; i < WALKERS3_MAX; i++) {
        Walker3 *m = &ws->items[i];
        if (m->active) continue;
        SDL_memset(m, 0, sizeof *m);
        m->active = true;
        m->kind = SDL_clamp(kind, 0, WALKERS3_KINDS - 1);
        m->health = ws->kinds[m->kind].health;
        m->node = m->goal = -1;
        m->home = m->aim = m->wander_to = feet;
        rng_seed(&m->rng, seed, (Uint64)i * 2u + 1u);
        const PmoveTuning fallback = pmove3_default_tuning();
        pmove3_spawn(&m->body, t != NULL ? t : &fallback, feet, yaw);
        m->state_time = -rng_float01(&m->rng);   /* each idles a different while */
        return i;
    }
    ws->dropped++;
    return -1;
}

bool walker3_alive(const Walker3 *m)
{
    return m->active && m->state != WALKER3_DEAD;
}

int walkers3_alive_count(const Walkers3 *ws)
{
    int n = 0;
    for (int i = 0; i < WALKERS3_MAX; i++) n += walker3_alive(&ws->items[i]) ? 1 : 0;
    return n;
}

void walkers3_box(const Walkers3 *ws, const Walker3World *w, int i, Vec3 *lo, Vec3 *hi)
{
    if (i < 0 || i >= WALKERS3_MAX) {   /* no such walker: an empty box at the origin */
        *lo = *hi = vec3(0.0f, 0.0f, 0.0f);
        return;
    }
    PmoveTuning fallback;
    const PmoveTuning *t = tuning_of(w, &fallback);
    const Walker3 *m = &ws->items[i];
    const Vec3 c = pmove3_centre(t, m->body.pos, false), h = pmove3_half(t, false);
    *lo = vec3_sub(c, h);
    *hi = vec3_add(c, h);
    /* Its kind's own size, where the config gives one: about the same middle, up from the same feet. */
    const Walker3Config *cfg = &ws->kinds[SDL_clamp(m->kind, 0, WALKERS3_KINDS - 1)];
    if (cfg->box_half_x > 0.0f || cfg->box_half_z > 0.0f) {
        const float hx = cfg->box_half_x > 0.0f ? cfg->box_half_x : h.x, hz = cfg->box_half_z > 0.0f ? cfg->box_half_z : h.z;
        /* The box is in the walker's frame; the answer is the axis-aligned box round it once turned. */
        const float s = SDL_sinf(m->body.yaw), co = SDL_cosf(m->body.yaw);
        const Vec3 mid = vec3(c.x + cfg->box_offset_x * co + cfg->box_offset_z * s, c.y, c.z - cfg->box_offset_x * s + cfg->box_offset_z * co);
        const float wx = SDL_fabsf(co) * hx + SDL_fabsf(s) * hz, wz = SDL_fabsf(s) * hx + SDL_fabsf(co) * hz;
        lo->x = mid.x - wx; hi->x = mid.x + wx;
        lo->z = mid.z - wz; hi->z = mid.z + wz;
    }
    if (cfg->box_height > 0.0f) hi->y = lo->y + cfg->box_height;
}

static void emit(Walkers3 *ws, Walker3EventKind kind, int i, int damage)
{
    if (ws->event_count >= WALKERS3_EVENTS) {
        ws->dropped++;
        return;
    }
    const Walker3 *m = &ws->items[i];
    ws->events[ws->event_count++] = (Walker3Event){ .kind = kind, .walker = i, .type = m->kind, .damage = damage, .pos = m->body.pos };
}

/* A ranged kind's shot: from its eye, a little ahead of its feet, at the target's chest. */
static void emit_fire(Walkers3 *ws, int i, int damage, Vec3 target)
{
    if (ws->event_count >= WALKERS3_EVENTS) {
        ws->dropped++;
        return;
    }
    const Walker3 *m = &ws->items[i];
    const Walker3Config *c = &ws->kinds[SDL_clamp(m->kind, 0, WALKERS3_KINDS - 1)];
    const Vec3 ahead = vec3(SDL_sinf(m->body.yaw), 0.0f, SDL_cosf(m->body.yaw));   /* yaw 0 faces +z */
    const Vec3 muzzle = vec3_add(m->body.pos, vec3_add(vec3(0.0f, c->eye_height, 0.0f), vec3_scale(ahead, c->muzzle_ahead)));
    const Vec3 aim = vec3_normalise(vec3_sub(vec3_add(target, vec3(0.0f, CHEST, 0.0f)), muzzle), ahead);
    ws->events[ws->event_count++] = (Walker3Event){ WALKER3_EV_FIRE, i, m->kind, damage, m->body.pos, muzzle, aim };
}

/* The walk cycle turned by the ground the feet moved from 'from' to the body's place now (flat): metres times the kind's
 * stride, FORWARD when it went the way it faces and BACK when it went the other way. In the air, or dead, it stands.
 * 'walk' and 'prev_walk' wrap together, so drawing between them sees no jump. */
static void walk_by(Walker3 *m, const Walker3Config *c, Vec3 from)
{
    if (!walker3_alive(m) || !m->body.on_ground) return;
    const float dx = m->body.pos.x - from.x, dz = m->body.pos.z - from.z;
    const float along = dx * SDL_sinf(m->body.yaw) + dz * SDL_cosf(m->body.yaw);   /* yaw 0 faces +z */
    m->walk += (along < 0.0f ? -1.0f : 1.0f) * SDL_sqrtf(dx * dx + dz * dz) * c->stride;
    if (SDL_fabsf(m->walk) > WALK_WRAP) {
        const float shift = m->walk > 0.0f ? WALK_WRAP : -WALK_WRAP;
        m->walk -= shift;
        m->prev_walk -= shift;
    }
}

static void set_state(Walker3 *m, Walker3State s)
{
    m->state = s;
    m->state_time = 0.0f;
}

static float flat_distance(Vec3 a, Vec3 b)
{
    return SDL_sqrtf((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z));
}

static float yaw_to(Vec3 from, Vec3 to)
{
    return SDL_atan2f(to.x - from.x, to.z - from.z);
}

static void turn_towards(Walker3 *m, const Walker3Config *c, float want, float dt)
{
    const float most = c->turn_rate * dt;
    m->body.yaw = angle_delta(0.0f, m->body.yaw + SDL_clamp(angle_delta(m->body.yaw, want), -most, most));
}

/* Walks towards 'aim' at 'speed': turns to face it, and asks to go there
 * (slower while it still faces away), split into ahead and sideways. */
static void walk_to(Walker3 *m, const Walker3Config *c, const PmoveTuning *t, Vec3 aim, float speed, float dt,
                    PmoveCmd *cmd)
{
    const float want = yaw_to(m->body.pos, aim);
    turn_towards(m, c, want, dt);
    const float diff = angle_delta(m->body.yaw, want);
    const float facing = 0.5f + 0.5f * SDL_max(0.0f, SDL_cosf(diff));
    const float pace = speed / SDL_max(t->move_speed, 0.01f) * facing;
    cmd->forward = pace * SDL_cosf(diff);
    cmd->side = pace * SDL_sinf(diff);
}

/* Where to walk now, on the way to 'goal' (see the file's comment). Its own
 * position means "stand": there is no way, it is as near as it can get, or
 * (then '*unfinished' is set true) the search has not come as far as its
 * node yet and goes on next tick. '*unfinished' is an OUT parameter: the
 * caller's variable, written through the pointer, because a C function
 * returns one value and this one has two things to say. */
static Vec3 find_way(Walker3 *m, const Walker3Config *c, Nav3d *nav, Vec3 goal, float dt, bool *unfinished)
{
    *unfinished = false;
    if (nav == NULL || !nav->built) return goal;
    const Vec3 pos = m->body.pos;
    const int here = nav3d_find(nav, pos, FIND_BELOW);
    if (here >= 0 && (m->body.on_ground || m->node < 0)) m->node = here;
    if (m->node < 0) return goal;   /* off the map: straight at it */
    int there = nav3d_find(nav, goal, TARGET_BELOW);
    if (there < 0) there = nav3d_nearest(nav, goal, NEAR_RADIUS);
    if (there >= 0 && nav3d_line(nav, m->node, pos, goal, there)) return goal;
    m->path_clock -= dt;
    if (m->path_clock <= 0.0f || m->goal < 0) {
        m->path_clock = c->repath;
        m->goal = there;
    }
    if (m->goal < 0) return pos;
    nav3d_select(nav, m->goal);
    nav3d_reach(nav, m->node);
    if (nav3d_known(nav, m->node) && nav3d_walk(nav, m->node) >= NAV3D_FAR) {   /* no way: as near as it can */
        m->goal = nav3d_nearest_reachable(nav, m->node, goal);
        if (m->goal < 0 || m->goal == m->node) return pos;
        nav3d_select(nav, m->goal);
        nav3d_reach(nav, m->node);
    }
    int u = m->node, best = -1;
    for (int k = 0; k < LOOKAHEAD; k++) {
        const int v = nav3d_downhill(nav, u);
        if (v < 0) break;
        if (nav3d_line(nav, m->node, pos, nav3d_pos(nav, v), v)) best = v;
        u = v;
    }
    if (best < 0) best = nav3d_downhill(nav, m->node);
    if (best >= 0) return nav3d_pos(nav, best);
    /* No next node. Final (the node is the goal's, or cut off from it), or
     * only for now: the budget ran out before the search settled this node. */
    *unfinished = !nav3d_known(nav, m->node);
    return pos;
}

static bool sees(const Walker3 *m, const Walker3Config *c, const Walker3World *w, Vec3 target)
{
    if (flat_distance(m->body.pos, target) > c->sight_range) return false;
    if (w == NULL || w->sees == NULL) return true;
    return w->sees(w->user, vec3_add(m->body.pos, vec3(0, c->eye_height, 0)), vec3_add(target, vec3(0, CHEST, 0)));
}

/* How far its attack goes: a ranged kind's range (up and down as far), else its blow's reach. */
static float attack_range(const Walker3Config *c)
{
    return c->fire_range > 0.0f ? c->fire_range : c->reach;
}

static bool in_reach(const Walker3 *m, const Walker3Config *c, Vec3 target)
{
    const float height = c->fire_range > 0.0f ? c->fire_range : c->reach_height;
    return flat_distance(m->body.pos, target) <= attack_range(c) && SDL_fabsf(target.y - m->body.pos.y) <= height;
}

/* Walks BACKWARDS from 'target' without turning from it, one step at a time on the map: the direction straight away from
 * it, else turned by about 35 or 70 degrees either way, the first whose step the map links (nav3d_line: no wall, no gap).
 * With no map the straight way is taken (the body's collision stops it at a wall). Cornered, it stands and faces the
 * target. The command is in the walker's own frame, so its body is not turned away from the target. */
static void retreat(Walker3 *m, const Walker3Config *c, const PmoveTuning *t, const Nav3d *nav, Vec3 target, float dt, PmoveCmd *cmd)
{
    turn_towards(m, c, yaw_to(m->body.pos, target), dt);
    const Vec3 pos = m->body.pos;
    const Vec3 away = vec3_normalise(vec3(pos.x - target.x, 0.0f, pos.z - target.z), vec3(-SDL_sinf(m->body.yaw), 0.0f, -SDL_cosf(m->body.yaw)));
    const bool mapped = nav != NULL && nav->built;
    if (mapped) {
        const int here = nav3d_find(nav, pos, FIND_BELOW);
        if (here >= 0 && (m->body.on_ground || m->node < 0)) m->node = here;
    }
    static const float TURNS[] = { 0.0f, 0.6f, -0.6f, 1.2f, -1.2f };   /* radians off the straight way */
    for (int k = 0; k < (int)SDL_arraysize(TURNS); k++) {
        const float s = SDL_sinf(TURNS[k]), co = SDL_cosf(TURNS[k]);
        const Vec3 dir = vec3(away.x * co - away.z * s, 0.0f, away.x * s + away.z * co);
        if (mapped && m->node >= 0) {
            const Vec3 spot = vec3_add(pos, vec3_scale(dir, RETREAT_STEP));
            const int node = nav3d_find(nav, spot, FIND_BELOW);
            if (node < 0 || !nav3d_line(nav, m->node, pos, spot, node)) continue;
        }
        const float pace = c->retreat_speed / SDL_max(t->move_speed, 0.01f);
        const Vec3 ahead = vec3(SDL_sinf(m->body.yaw), 0.0f, SDL_cosf(m->body.yaw)), right = vec3(ahead.z, 0.0f, -ahead.x);
        cmd->forward = pace * vec3_dot(dir, ahead);
        cmd->side = pace * vec3_dot(dir, right);
        return;
    }
}

/* A spot to wander to: near home, on the map when there is one. */
static void pick_wander(Walker3 *m, const Walker3Config *c, const Nav3d *nav)
{
    const float a = rng_float01(&m->rng) * 2.0f * SDL_PI_F, r = c->wander_radius * (0.3f + 0.7f * rng_float01(&m->rng));
    Vec3 spot = vec3_add(m->home, vec3(SDL_sinf(a) * r, 0.0f, SDL_cosf(a) * r));
    if (nav != NULL && nav->built) {
        const int node = nav3d_nearest(nav, spot, c->wander_radius);
        spot = node >= 0 ? nav3d_pos(nav, node) : m->home;
    }
    m->wander_to = spot;
}

/* The states' minds: what each does this tick and which comes next. */
static void think_calm(Walkers3 *ws, int i, const Walker3World *w, bool alive, float dt, PmoveCmd *cmd)
{
    Walker3 *m = &ws->items[i];
    const Walker3Config *c = config(ws, m);
    PmoveTuning fallback;
    const PmoveTuning *t = tuning_of(w, &fallback);
    if (alive && m->sees) {
        set_state(m, WALKER3_CHASE);
        m->unseen = 0.0f;
        m->goal = -1;
        emit(ws, WALKER3_EV_SPOTTED, i, 0);
        return;
    }
    if (m->state == WALKER3_IDLE) {
        if (m->state_time >= c->idle_time) {
            pick_wander(m, c, w != NULL ? w->nav : NULL);
            m->goal = -1;
            set_state(m, WALKER3_WANDER);
        }
        return;
    }
    bool unfinished = false;
    m->aim = find_way(m, c, w != NULL ? w->nav : NULL, m->wander_to, dt, &unfinished);
    /* An aim at its own feet means "there, or as near as it gets", unless
     * the search is unfinished: then it means nothing yet. */
    const bool there = flat_distance(m->body.pos, m->wander_to) < ARRIVED ||
                       (!unfinished && flat_distance(m->body.pos, m->aim) < ARRIVED * 0.5f);
    if (there || m->state_time >= c->wander_time) {
        set_state(m, WALKER3_IDLE);
        m->state_time = -c->idle_time * 0.5f * rng_float01(&m->rng);   /* idles 0.5 .. 1.5 times its idle time */
        return;
    }
    if (unfinished) return;   /* it stands this tick; the search goes on in the next (wander_time still ends it) */
    walk_to(m, c, t, m->aim, c->wander_speed, dt, cmd);
}

static void think_chase(Walkers3 *ws, int i, const Walker3World *w, Vec3 target, bool alive, float dt, PmoveCmd *cmd)
{
    Walker3 *m = &ws->items[i];
    const Walker3Config *c = config(ws, m);
    PmoveTuning fallback;
    const PmoveTuning *t = tuning_of(w, &fallback);
    m->unseen = m->sees ? 0.0f : m->unseen + dt;
    if (!alive || m->unseen >= c->lose_time) {   /* gone, or lost: back to wandering round here */
        m->home = m->body.pos;
        set_state(m, WALKER3_IDLE);
        return;
    }
    if (m->sees && in_reach(m, c, target) && m->attack_clock <= 0.0f) {
        set_state(m, WALKER3_ATTACK);
        m->struck = false;
        m->attack_clock = c->cooldown;
        emit(ws, WALKER3_EV_SWING, i, 0);
        return;
    }
    /* CHASE treats "no way" and "not known yet" alike: it stands, faces
     * the target and asks again next tick. */
    bool unfinished = false;
    m->aim = find_way(m, c, w != NULL ? w->nav : NULL, target, dt, &unfinished);
    if (c->keep_distance > 0.0f && m->sees && m->body.on_ground && flat_distance(m->body.pos, target) < c->keep_distance) {
        retreat(m, c, t, w != NULL ? w->nav : NULL, target, dt, cmd);   /* too near: it steps back and keeps its eyes on it */
        return;
    }
    const bool close = m->sees && flat_distance(m->body.pos, target) < attack_range(c) * CLOSE;
    if (close || flat_distance(m->aim, m->body.pos) < 0.05f) {
        turn_towards(m, c, yaw_to(m->body.pos, target), dt);   /* there: face it, wait for the swing */
        return;
    }
    walk_to(m, c, t, m->aim, c->speed, dt, cmd);
}

static void think(Walkers3 *ws, int i, const Walker3World *w, Vec3 target, bool alive, float dt, PmoveCmd *cmd)
{
    Walker3 *m = &ws->items[i];
    const Walker3Config *c = config(ws, m);
    switch (m->state) {
    case WALKER3_IDLE:
    case WALKER3_WANDER:
        think_calm(ws, i, w, alive, dt, cmd);
        break;
    case WALKER3_CHASE:
        think_chase(ws, i, w, target, alive, dt, cmd);
        break;
    case WALKER3_ATTACK:
        turn_towards(m, c, yaw_to(m->body.pos, target), dt);
        if (!m->struck && m->state_time >= c->windup) {
            m->struck = true;
            if (alive && in_reach(m, c, target) && m->sees) {
                if (c->fire_range > 0.0f) emit_fire(ws, i, c->damage, target);
                else emit(ws, WALKER3_EV_HIT, i, c->damage);
            }
        }
        if (m->state_time >= c->windup + c->recover) set_state(m, WALKER3_CHASE);
        break;
    case WALKER3_HURT:
        if (m->state_time >= c->hurt_time) set_state(m, WALKER3_CHASE);
        break;
    case WALKER3_DEAD:
        break;
    }
}

/* The tick before's events go; the ones added since (walkers3_hurt between
 * ticks) move to the front of the list and stay. memmove, not memcpy: the
 * two ranges may overlap. sizeof ws->events[0] is one event's bytes. */
static void drop_read_events(Walkers3 *ws)
{
    const int read = SDL_clamp(ws->ticked_events, 0, ws->event_count);
    const int kept = ws->event_count - read;
    if (read > 0 && kept > 0) SDL_memmove(ws->events, ws->events + read, (size_t)kept * sizeof ws->events[0]);
    ws->event_count = kept;
}

void walkers3_tick(Walkers3 *ws, const Walker3World *w, Vec3 target, bool target_alive, float dt)
{
    drop_read_events(ws);
    PmoveTuning fallback;
    const PmoveTuning *t = tuning_of(w, &fallback);
    for (int i = 0; i < WALKERS3_MAX; i++) {
        Walker3 *m = &ws->items[i];
        if (!m->active) continue;
        const Walker3Config *c = config(ws, m);
        PmoveBody *b = &m->body;
        b->prev_pos = b->pos;
        b->prev_yaw = b->yaw;
        b->prev_eye = b->eye;
        m->prev_walk = m->walk;
        m->state_time += dt;
        m->attack_clock = SDL_max(0.0f, m->attack_clock - dt);
        m->hurt_flash = SDL_max(0.0f, m->hurt_flash - 3.0f * dt);
        m->sees = walker3_alive(m) && target_alive && sees(m, c, w, target);
        PmoveCmd cmd = { 0 };
        think(ws, i, w, target, target_alive, dt, &cmd);
        if (w != NULL && w->move.trace != NULL) pmove3_tick(b, t, &w->move, &cmd, dt);   /* the dead too: a body falls */
        walk_by(m, c, b->prev_pos);
    }
    ws->ticked_events = ws->event_count;
}

bool walkers3_hurt(Walkers3 *ws, int i, int amount, Vec3 dir)
{
    if (i < 0 || i >= WALKERS3_MAX || amount <= 0) return false;
    Walker3 *m = &ws->items[i];
    if (!walker3_alive(m)) return false;
    const Walker3Config *c = config(ws, m);
    m->health -= amount;
    m->hurt_flash = 1.0f;
    m->body.vel = vec3_add(m->body.vel, vec3_scale(vec3(dir.x, 0.0f, dir.z), (float)amount * c->knockback));
    m->unseen = 0.0f;
    m->goal = -1;
    if (m->health <= 0) {
        set_state(m, WALKER3_DEAD);
        emit(ws, WALKER3_EV_DIED, i, amount);
        return true;
    }
    emit(ws, WALKER3_EV_HURT, i, amount);
    /* The dice are thrown on every hit, so its randomness moves on the same however it ends. */
    const bool staggers = rng_float01(&m->rng) < c->pain_chance;
    if (staggers && m->state != WALKER3_ATTACK) set_state(m, WALKER3_HURT);
    else if (m->state != WALKER3_ATTACK) set_state(m, WALKER3_CHASE);
    return false;
}

/* Moves a body sideways by 'push', as far as it goes before a wall. */
static void shove(PmoveBody *b, const Walker3World *w, const PmoveTuning *t, Vec3 push)
{
    Vec3 c = pmove3_centre(t, b->pos, b->crouched);
    const Vec3 h = pmove3_half(t, b->crouched);
    Trace3 tr;
    w->move.trace(w->move.user, c, vec3_add(c, push), h, &tr);
    if (tr.all_solid) {   /* resting exactly on the floor counts as in it: a hair above */
        c.y += 2.0f * BRUSH3_TRACE_EPSILON;
        w->move.trace(w->move.user, c, vec3_add(c, push), h, &tr);
    }
    if (!tr.all_solid && tr.fraction > 0.0f) b->pos = vec3_sub(tr.end, vec3(0.0f, h.y, 0.0f));
}

static void push_apart(PmoveBody *a, PmoveBody *b, const Walker3World *w, const PmoveTuning *t, float tie)
{
    const Vec3 ha = pmove3_half(t, a->crouched), hb = pmove3_half(t, b->crouched);
    if (a->pos.y >= b->pos.y + hb.y * 2.0f || b->pos.y >= a->pos.y + ha.y * 2.0f) return;   /* one above the other */
    const float dx = b->pos.x - a->pos.x, dz = b->pos.z - a->pos.z;
    const float ox = ha.x + hb.x - SDL_fabsf(dx), oz = ha.z + hb.z - SDL_fabsf(dz);
    if (ox <= 0.0f || oz <= 0.0f) return;
    Vec3 push;
    if (ox <= oz) {
        push = vec3((dx > 0.0f ? 1.0f : dx < 0.0f ? -1.0f : tie) * (ox * 0.5f + BRUSH3_TRACE_EPSILON), 0.0f, 0.0f);
    } else {
        push = vec3(0.0f, 0.0f, (dz > 0.0f ? 1.0f : dz < 0.0f ? -1.0f : tie) * (oz * 0.5f + BRUSH3_TRACE_EPSILON));
    }
    shove(a, w, t, vec3_scale(push, -1.0f));
    shove(b, w, t, push);
}

void walkers3_separate(Walkers3 *ws, const Walker3World *w, PmoveBody *other)
{
    if (w == NULL || w->move.trace == NULL) return;
    PmoveTuning fallback;
    const PmoveTuning *t = tuning_of(w, &fallback);
    Vec3 before[WALKERS3_MAX];   /* where each stood: a push is ground its feet moved too (the walk cycle) */
    for (int i = 0; i < WALKERS3_MAX; i++) before[i] = ws->items[i].body.pos;
    for (int i = 0; i < WALKERS3_MAX; i++) {
        if (!walker3_alive(&ws->items[i])) continue;
        for (int j = i + 1; j < WALKERS3_MAX; j++) {
            if (walker3_alive(&ws->items[j])) push_apart(&ws->items[i].body, &ws->items[j].body, w, t, 1.0f);
        }
        if (other != NULL) push_apart(&ws->items[i].body, other, w, t, -1.0f);
    }
    for (int i = 0; i < WALKERS3_MAX; i++) walk_by(&ws->items[i], config(ws, &ws->items[i]), before[i]);
}
