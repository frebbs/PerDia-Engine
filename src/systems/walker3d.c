/* =============================================================================
 * systems/walker3d.c: the walkers' minds (see systems/walker3d.h)
 *
 * The minds and the tick are here; the body's size, hit box, separation,
 * hold and wake are in walker3d_body.c, the pounce in walker3d_leap.c
 * (what they share: systems/walker3d_internal.h).
 * Each tick its MIND picks what the body asks for (a PmoveCmd, as a
 * player's keys would), then pmove3_tick moves the body as it moves a
 * player. Finding the way (CHASE, and WANDER on a map):
 *   1. where it stands and where it is going, as nav nodes;
 *   2. if a straight walk there is safe (nav3d_line: linked nodes all the
 *      way: no wall, no gap), it walks straight;
 *   3. otherwise it follows a flow field downhill a few nodes and walks to
 *      the FURTHEST of them it can reach in a straight line, so the corners
 *      come off the grid's zigzag. A CHASE reads the map's field of the
 *      FOLLOWED target (nav3d_follow, which walkers3_tick keeps on the
 *      target's node once a tick): one search shared by every chaser however
 *      the target moves. Any other goal asks for its own node's field every
 *      cfg.repath seconds. With no way there it goes to the node nearest the
 *      goal it can reach (asked again every cfg.repath seconds), and waits.
 * A WANDER on a map asks for no search at all (a search each, more than
 * the map keeps, starved the chasers' search before 0.142): it WALKS THE
 * LINKS. Its walk is laid a node at a time, a little ahead of it: each step
 * goes to the linked neighbour nearest its heading (in the open the heading
 * sways now and then), and every walker keeps a wall it meets on its RIGHT,
 * so it turns along the wall, round the corner, down the corridor and
 * through the doorway on its right (wander_step); it never steps beyond its
 * wander radius from home, and turns back only at a dead end. One heading
 * goes on from wander to wander. The walker walks straight at the newest
 * node of the walk, which is laid only where it can walk straight
 * (nav3d_line) and at most WANDER_LEAD metres ahead, so its path is smooth.
 * A wanderer's cost a tick is a node lookup and at most WANDER_ADVANCES
 * steps, each one nav3d_line of at most WANDER_LEAD metres: no search, no
 * flood, nothing that grows with the map.
 * The search has a budget of nodes a tick (nav3d_budget), so it may not have
 * reached the walker's node yet. find_way then answers "stand here" too, but
 * says so ('*unfinished'): "no way" and "not known yet" are different
 * answers. The numbers of the chase are a config.
 * ============================================================================= */
#include "systems/walker3d_internal.h"
#include "core/why.h"   /* why_note: the decisions, observed */

#include <SDL3/SDL.h>

enum { LOOKAHEAD = 10 };                 /* flow nodes looked ahead for a straight walk */
enum { WANDER_ADVANCES = 2 };            /* steps a wander's walk may be laid a tick (it walks under 0.1 m a tick) */
static const float CHEST = 1.2f;         /* it looks at the target's chest above its feet */
static const float FIND_BELOW = 0.6f;    /* its node is at most this far under its feet */
static const float TARGET_BELOW = 3.0f;  /* the target may be in the air */
static const float NEAR_RADIUS = 3.0f;   /* else the goal's node is the nearest this near */
static const float ARRIVED = 0.3f;       /* nearer its aim than this: there, metres */
static const float CLAW_LEAVE = 1.2f;    /* a claw kind leaves claw mode past this times its claw_reach (hysteresis) */
static const float CLOSE = 0.6f;         /* nearer the target than this share of its reach: it stops */
static const float WALK_WRAP = 128.0f * SDL_PI_F;
static const float WANDER_LEAD = 3.0f;    /* a wander's walk is laid at most this far ahead of the walker, metres */
static const float WANDER_SWAY = 0.15f;   /* the chance a step of the walk, in the open, turns its heading 45 degrees
                                           * (tuned: 0.05 and 0.3 find test_walker3d's L corridor about as fast) */
enum { WANDER_HAND = -1 };                /* the side a wander keeps a wall on, in eighths of a turn: -1 the right */
static const float WANDER_STUCK = 1.0f;   /* seconds a wanderer may make no headway (another body in its way) ... */
static const float HEADWAY = 0.2f;        /* ... of this many metres before it gives the wander up */
static const float WALK_MARGIN = 1.25f;   /* a pace friction holds back is raised to this times the slowest kept (walk_to) */
static const float RETREAT_STEP = 1.0f;   /* a retreat is tried as a step this long, metres, before the map's say */
enum { WANDER_FLOOR_UP = 3 };             /* in a block world a wander's spot's floor is looked for this many cells up (and down) */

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

const Walker3Config *walker3_kind_config(const Walkers3 *ws, const Walker3 *m)
{
    return &ws->kinds[SDL_clamp(m->kind, 0, WALKERS3_KINDS - 1)];
}

const PmoveTuning *walker3_world_tuning(const Walker3World *w, PmoveTuning *fallback)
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
        m->node = m->goal = m->wander_node = m->wander_next = -1;
        m->home = m->aim = m->wander_to = m->headway_at = feet;
        rng_seed(&m->rng, seed, (Uint64)i * 2u + 1u);
        m->wander_dir = rng_range(&m->rng, 0, NAV3D_DIRS);   /* the heading its wanders keep */
        const PmoveTuning fallback = pmove3_default_tuning();
        const PmoveTuning body = walker3_body_tuning(&ws->kinds[m->kind], t != NULL ? t : &fallback);   /* its kind's size */
        pmove3_spawn(&m->body, &body, feet, yaw);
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

void walker3_emit(Walkers3 *ws, Walker3EventKind kind, int i, int damage)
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
void walker3_walk_by(Walker3 *m, const Walker3Config *c, Vec3 from)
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

void walker3_set_state(Walkers3 *ws, int i, Walker3State s, Walker3Why why, float a, float b, float c)
{
    Walker3 *m = &ws->items[i];
    m->state = s;
    m->state_time = 0.0f;
    why_note(&walker3_mind_rule, i, (int)s, (int)why, a, b, c);   /* observed only: nothing here reads it */
}

float walker3_flat_distance(Vec3 a, Vec3 b)
{
    return SDL_sqrtf((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z));
}

float walker3_yaw_to(Vec3 from, Vec3 to)
{
    return SDL_atan2f(to.x - from.x, to.z - from.z);
}

void walker3_turn_towards(Walker3 *m, const Walker3Config *c, float want, float dt)
{
    const float most = c->turn_rate * dt;
    m->body.yaw = angle_delta(0.0f, m->body.yaw + SDL_clamp(angle_delta(m->body.yaw, want), -most, most));
}

/* Walks towards 'aim' at 'speed': turns to face it, and asks to go there
 * (slower while it still faces away), split into ahead and sideways.
 * THE SLOWEST PACE: the body's ground friction (Quake's) takes at least
 * stop_speed * friction metres a second from a slow body each second, and
 * its acceleration gives at most ground_accelerate * pace. Below their ratio
 * (1.24 m/s with pmove3_default_tuning) a body never gathers speed: it
 * creeps at about ground_accelerate * pace * dt a tick (0.2 m/s for a 1.2 m/s
 * wander at 60 ticks a second). So a pace under it is raised to WALK_MARGIN
 * times the ratio, which it reaches in about (1 + m) / (m * ground_accelerate
 * * dt) ticks for a margin m (half a second for 1.25). A pace at or above
 * the ratio is kept (it reaches it, the slower the nearer the ratio). */
static void walk_to(Walker3 *m, const Walker3Config *c, const PmoveTuning *t, Vec3 aim, float speed, float dt,
                    PmoveCmd *cmd)
{
    const float creep = t->ground_accelerate > 0.0f ? t->stop_speed * t->friction / t->ground_accelerate : 0.0f;
    if (speed < creep) speed = WALK_MARGIN * creep;
    const float want = walker3_yaw_to(m->body.pos, aim);
    walker3_turn_towards(m, c, want, dt);
    const float diff = angle_delta(m->body.yaw, want);
    const float facing = 0.5f + 0.5f * SDL_max(0.0f, SDL_cosf(diff));
    const float pace = speed / SDL_max(t->move_speed, 0.01f) * facing;
    cmd->forward = pace * SDL_cosf(diff);
    cmd->side = pace * SDL_sinf(diff);
}

/* A node number of the walker's, kept from before the map was rebuilt
 * smaller (a level reloaded) or a snapshot restored onto a map with fewer
 * nodes, may be past the map's arrays. Any number outside 0 .. node_count - 1
 * becomes -1 ("no node"): the walker finds its node again from where it
 * stands. Four compares a tick; nothing changes while the numbers are valid.
 * Called wherever a stored node is first used on a map. */
static void forget_stale_nodes(Walker3 *m, const Nav3d *nav)
{
    if (m->node < 0 || m->node >= nav->node_count) m->node = -1;
    if (m->goal < 0 || m->goal >= nav->node_count) m->goal = -1;
    if (m->wander_node < 0 || m->wander_node >= nav->node_count) m->wander_node = m->wander_next = -1;
    if (m->wander_next >= nav->node_count) m->wander_next = -1;
}

/* The node a body (or a target) with its feet at 'feet' is on, or the
 * nearest node round it; -1 none. */
static int goal_node(const Nav3d *nav, Vec3 feet)
{
    const int node = nav3d_find(nav, feet, TARGET_BELOW);
    return node >= 0 ? node : nav3d_nearest(nav, feet, NEAR_RADIUS);
}

/* Makes the map's current field the one 'm' walks by towards 'goal'
 * ('there' its node, -1 none); false: it is to stand ('*unfinished' true if
 * only for now). 'followed': the map's followed target's field (a chase).
 * m->goal is the node of the field it reads, asked again every cfg.repath
 * seconds: its goal's (not followed), or, when the goal cannot be walked
 * to, the node nearest it that can (-1: none yet). Finding that node floods
 * the map from the walker (nav3d_nearest_reachable), so the pool makes at
 * most WALKERS3_FLOODS a tick; a walker refused one waits a tick. */
static bool choose_field(Walkers3 *ws, Walker3 *m, const Walker3Config *c, Nav3d *nav, Vec3 goal, int there, bool followed, float dt,
                         bool *unfinished)
{
    m->path_clock -= dt;
    const bool ask = m->path_clock <= 0.0f || m->goal < 0;
    if (ask) m->path_clock = c->repath;
    if (followed) {
        nav3d_select_followed(nav, m->node);
    } else {
        if (ask) m->goal = there;
        if (m->goal < 0) return false;
        nav3d_select(nav, m->goal);
    }
    nav3d_reach(nav, m->node);
    if (!nav3d_known(nav, m->node) || nav3d_walk(nav, m->node) < NAV3D_FAR) {   /* a way, or not known yet */
        if (followed) m->goal = -1;
        return true;
    }
    if (!followed || ask) {   /* no way: as near as it can (a chase keeps the answer for cfg.repath seconds) */
        const int slot = (int)(m - ws->items);   /* its slot: a difference of two pointers counts elements, not bytes */
        if (ws->floods_left <= 0) {
            m->goal = -1;
            *unfinished = true;
            why_note(&walker3_path_rule, slot, WALKER3_PATH_WAIT, WALKER3_PATH_NO_FLOOD, (float)m->node, (float)there, -1.0f);
            return false;
        }
        ws->floods_left--;
        m->goal = nav3d_nearest_reachable(nav, m->node, goal);
        const bool stands = m->goal < 0 || m->goal == m->node;
        why_note(&walker3_path_rule, slot, stands ? WALKER3_PATH_STAND : WALKER3_PATH_NEAREST, stands ? WALKER3_PATH_AS_NEAR : WALKER3_PATH_NO_WAY,
                 (float)m->node, (float)there, (float)m->goal);
    }
    if (m->goal < 0 || m->goal == m->node) return false;
    nav3d_select(nav, m->goal);
    nav3d_reach(nav, m->node);
    return true;
}

/* Where to walk now, on the way to 'goal' (see the file's comment). Its own
 * position means "stand": there is no way, it is as near as it can get, or
 * (then '*unfinished' is set true) the search has not come as far as its
 * node yet and goes on next tick. 'followed': the goal is the map's followed
 * target (a chase), so its shared field is read (choose_field).
 * '*unfinished' is an OUT parameter: the caller's variable, written through
 * the pointer, because a C function returns one value and this one has two
 * things to say. */
static Vec3 find_way(Walkers3 *ws, Walker3 *m, const Walker3Config *c, Nav3d *nav, Vec3 goal, bool followed, float dt, bool *unfinished)
{
    *unfinished = false;
    if (nav == NULL || !nav->built) return goal;
    forget_stale_nodes(m, nav);
    const Vec3 pos = m->body.pos;
    const int here = nav3d_find(nav, pos, FIND_BELOW);
    if (here >= 0 && (m->body.on_ground || m->node < 0)) m->node = here;
    if (m->node < 0) return goal;   /* off the map: straight at it */
    const int there = goal_node(nav, goal);
    if (there >= 0 && nav3d_line(nav, m->node, pos, goal, there)) return goal;
    if (!choose_field(ws, m, c, nav, goal, there, followed, dt, unfinished)) return pos;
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
    if (walker3_flat_distance(m->body.pos, target) > c->sight_range) return false;
    if (w == NULL || w->sees == NULL) return true;
    return w->sees(w->user, vec3_add(m->body.pos, vec3(0, c->eye_height, 0)), vec3_add(target, vec3(0, CHEST, 0)));
}

/* How far its attack goes: a ranged kind's range (up and down as far), else its blow's reach. */
static float attack_range(const Walker3 *m, const Walker3Config *c)
{
    if (m->clawing) return c->claw_reach;
    return c->fire_range > 0.0f ? c->fire_range : c->reach;
}

/* Enters or leaves claw mode (a ranged kind with a claw_reach): in at 'claw_reach' (flat, and within reach_height up
 * or down), out only past CLAW_LEAVE times it, so a target on the edge does not flip the walker between claw and gun. */
static void update_claw(Walker3 *m, const Walker3Config *c, Vec3 target)
{
    if (c->fire_range <= 0.0f || c->claw_reach <= 0.0f) {
        m->clawing = false;
        return;
    }
    const float d = walker3_flat_distance(m->body.pos, target);
    const bool level = SDL_fabsf(target.y - m->body.pos.y) <= c->reach_height;
    m->clawing = m->clawing ? d <= c->claw_reach * CLAW_LEAVE : (d <= c->claw_reach && level);
}

static bool in_reach(const Walker3 *m, const Walker3Config *c, Vec3 target)
{
    const float height = m->clawing ? c->reach_height : (c->fire_range > 0.0f ? c->fire_range : c->reach_height);
    return walker3_flat_distance(m->body.pos, target) <= attack_range(m, c) && SDL_fabsf(target.y - m->body.pos.y) <= height;
}

/* Walks BACKWARDS from 'target' without turning from it, one step at a time on the map: the direction straight away from
 * it, else turned by about 35 or 70 degrees either way, the first whose step the map links (nav3d_line: no wall, no gap).
 * With no map the straight way is taken (the body's collision stops it at a wall). Cornered, it stands and faces the
 * target. The command is in the walker's own frame, so its body is not turned away from the target. */
static void retreat(Walker3 *m, const Walker3Config *c, const PmoveTuning *t, const Nav3d *nav, Vec3 target, float dt, PmoveCmd *cmd)
{
    walker3_turn_towards(m, c, walker3_yaw_to(m->body.pos, target), dt);
    const Vec3 pos = m->body.pos;
    const Vec3 away = vec3_normalise(vec3(pos.x - target.x, 0.0f, pos.z - target.z), vec3(-SDL_sinf(m->body.yaw), 0.0f, -SDL_cosf(m->body.yaw)));
    const bool mapped = nav != NULL && nav->built;
    if (mapped) {
        forget_stale_nodes(m, nav);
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

/* Begins a wander. On a map, standing on a node: the walk over the links
 * begins at that node, (0.3 .. 1) times the wander radius long, with the
 * heading the last wander ended with (drawn at the spawn), so one wander
 * goes on where the last stopped. On purpose: with a new heading drawn for
 * each wander a walker went to and fro in its room (in test_walker3d's L
 * corridor, 10 of 20 seeds left the room in a minute; with the heading
 * kept, all 20 did in under 2). Off a map, or not on it: a spot near home,
 * walked to straight. */
static void begin_wander(Walker3 *m, const Walker3Config *c, const Nav3d *nav)
{
    m->wander_node = m->wander_next = -1;
    m->wander_left = c->wander_radius * (0.3f + 0.7f * rng_float01(&m->rng));
    if (nav != NULL && nav->built) {
        const int here = nav3d_find(nav, m->body.pos, FIND_BELOW);
        if (here >= 0) m->node = m->wander_node = here;
    }
    if (m->wander_node >= 0) {
        m->wander_to = nav3d_pos(nav, m->wander_node);
        return;
    }
    const float a = rng_float01(&m->rng) * 2.0f * SDL_PI_F;
    m->wander_to = vec3_add(m->home, vec3(SDL_sinf(a) * m->wander_left, 0.0f, SDL_cosf(a) * m->wander_left));
}

/* Direction 'd' turned by 'eighths' of a turn (counter-clockwise, as
 * systems/nav3d.h numbers them; a negative turn is clockwise): 0 .. 7. */
static int turned(int d, int eighths)
{
    return (d + eighths + 2 * NAV3D_DIRS) % NAV3D_DIRS;   /* a turn is never under -2 * 8: the sum is never below 0 */
}

/* The next node of a wander's walk after node 'u', by the walk's heading
 * (m->wander_dir) and its HAND (WANDER_HAND: the side whose wall it keeps):
 *   - a WALL ON ITS HAND (no link that way): it goes on along the wall;
 *   - the wall just ENDED (no link to the hand's side behind, a link to the
 *     hand's side): it turns to the hand first, round the wall's end, into
 *     the doorway or the corridor (a wall follower's rule: it finds every
 *     way out of a room along that wall);
 *   - in the open: its heading sways 45 degrees with the chance WANDER_SWAY.
 * Then the first linked neighbour in the order straight on, 45 degrees away
 * from the hand, 45 towards it, 90 away, 90 towards, 135 away, 135 towards,
 * straight back (a dead end): where a wall stands across its way it turns
 * so that the wall is on its hand. A neighbour farther than the wander
 * radius from home, and farther than 'u' is, is skipped (a walk outside it
 * may come back in). The heading becomes the step's, and the step's length
 * is spent from m->wander_left. -1: none (no links, or hemmed in by the
 * radius): the walk ends.
 * On purpose: ONE hand for every walker. Walkers that keep a wall on the
 * same side pass each other by a wall like traffic keeping to its side;
 * with a hand drawn for each, two met head-on along walls and in doorways,
 * and chasers stood behind them (engine.crowd3d: 2.7 s, against 1.4). */
static int wander_step(Walker3 *m, const Walker3Config *c, const Nav3d *nav, int u)
{
    const Uint8 links = nav->nodes[u].links;
    const int h = WANDER_HAND;
    const bool wall = !(links & (1u << turned(m->wander_dir, 2 * h)));
    const bool wall_ended = !wall && !(links & (1u << turned(m->wander_dir, 3 * h)));
    if (!wall && !wall_ended && rng_float01(&m->rng) < WANDER_SWAY) m->wander_dir = turned(m->wander_dir, rng_float01(&m->rng) < 0.5f ? 1 : -1);
    const int order[NAV3D_DIRS + 1] = { wall_ended ? 2 * h : 0, 0, -h, h, -2 * h, 2 * h, -3 * h, 3 * h, 4 };   /* eighths */
    const float gap_u = walker3_flat_distance(nav3d_pos(nav, u), m->home);
    for (int k = 0; k <= NAV3D_DIRS; k++) {
        const int d = turned(m->wander_dir, order[k]);
        if (!(links & (1u << d))) continue;
        const int v = nav3d_link_target(nav, u, d);
        const float gap = walker3_flat_distance(nav3d_pos(nav, v), m->home);
        if (gap > c->wander_radius && gap > gap_u) continue;
        m->wander_dir = d;
        m->wander_left -= (d & 1) ? nav->cell * 1.41421356f : nav->cell;
        return v;
    }
    return -1;
}

/* True if node u links to node v. */
static bool links_to(const Nav3d *nav, int u, int v)
{
    for (int d = 0; d < NAV3D_DIRS; d++) {
        if ((nav->nodes[u].links & (1u << d)) && nav3d_link_target(nav, u, d) == v) return true;
    }
    return false;
}

/* Where a wanderer on a map walks now: the walk is laid on (wander_step)
 * while the walker can walk straight to the next node, at most WANDER_LEAD
 * metres away, or stands on the walk's newest node (within ARRIVED), at most
 * WANDER_ADVANCES steps a tick; it walks to the newest node. True once the
 * walk is all laid and the walker stands on its end. */
static bool follow_wander(Walker3 *m, const Walker3Config *c, const Nav3d *nav)
{
    forget_stale_nodes(m, nav);
    const Vec3 pos = m->body.pos;
    const int here = nav3d_find(nav, pos, FIND_BELOW);
    if (here >= 0 && (m->body.on_ground || m->node < 0)) m->node = here;
    /* A step chosen before a relink (systems/nav3d.h, nav3d_relink_box) cut
     * its link, a door shut since: chosen again, so no walk goes through it. */
    if (m->wander_next >= 0 && !links_to(nav, m->wander_node, m->wander_next)) m->wander_next = -1;
    for (int k = 0; k < WANDER_ADVANCES; k++) {
        if (m->wander_next < 0) {
            if (m->wander_left <= 0.0f) break;
            m->wander_next = wander_step(m, c, nav, m->wander_node);
            if (m->wander_next < 0) {
                m->wander_left = 0.0f;
                break;
            }
        }
        const Vec3 next = nav3d_pos(nav, m->wander_next);
        if (walker3_flat_distance(pos, next) > WANDER_LEAD) break;
        const bool on_it = walker3_flat_distance(pos, nav3d_pos(nav, m->wander_node)) < ARRIVED;
        if (!on_it && (m->node < 0 || !nav3d_line(nav, m->node, pos, next, m->wander_next))) break;
        m->wander_node = m->wander_next;
        m->wander_next = -1;
    }
    m->wander_to = nav3d_pos(nav, m->wander_node);
    return m->wander_next < 0 && m->wander_left <= 0.0f && walker3_flat_distance(pos, m->wander_to) < ARRIVED;
}

/* The states' minds: what each does this tick and which comes next. */
static void think_calm(Walkers3 *ws, int i, const Walker3World *w, Vec3 target, bool alive, float dt, PmoveCmd *cmd)
{
    Walker3 *m = &ws->items[i];
    const Walker3Config *c = walker3_kind_config(ws, m);
    PmoveTuning fallback;
    const PmoveTuning *t = walker3_world_tuning(w, &fallback);
    if (alive && m->sees) {
        walker3_set_state(ws, i, WALKER3_CHASE, WALKER3_WHY_SAW_TARGET, walker3_flat_distance(m->body.pos, target), c->sight_range, 0.0f);
        m->unseen = 0.0f;
        m->goal = -1;
        walker3_emit(ws, WALKER3_EV_SPOTTED, i, 0);
        return;
    }
    if (m->state == WALKER3_IDLE) {
        if (m->state_time >= c->idle_time) {
            begin_wander(m, c, walker3_blocks_on(w) ? NULL : walker3_nav(w, m->kind));
            m->headway_at = m->body.pos;
            m->no_headway = 0.0f;
            walker3_set_state(ws, i, WALKER3_WANDER, WALKER3_WHY_IDLED, m->state_time, c->idle_time, 0.0f);
        }
        return;
    }
    /* On a map it follows its walk over the links (no search: see the
     * file's comment); off it, or before it stood on the map, straight. */
    const bool blocks = walker3_blocks_on(w);
    const Nav3d *nav = blocks ? NULL : walker3_nav(w, m->kind);
    if (nav != NULL && nav->built) forget_stale_nodes(m, nav);
    const bool walk = m->wander_node >= 0 && nav != NULL && nav->built;
    const bool there = walk ? follow_wander(m, c, nav) : walker3_flat_distance(m->body.pos, m->wander_to) < ARRIVED;
    m->aim = m->wander_to;
    bool unfinished = false;   /* in a block world it walks there by a block path (its floor looked for 3 cells up and down) */
    if (blocks && !there) m->aim = walker3_block_way(ws, m, w, m->wander_to, WANDER_FLOOR_UP, dt, &unfinished);
    /* Headway: two wanderers walking into each other, or one into a body
     * that stands, would push for the whole wander; it is given up instead.
     * Headway is ground gained TOWARDS the aim: a wanderer pushed back or
     * aside (by chasers coming the other way through a doorway) makes none. */
    const Vec3 moved = vec3_sub(m->body.pos, m->headway_at), ahead = vec3_sub(m->aim, m->headway_at);
    const float ahead_length = SDL_sqrtf(ahead.x * ahead.x + ahead.z * ahead.z);
    const float gained = ahead_length > 0.01f ? (moved.x * ahead.x + moved.z * ahead.z) / ahead_length : walker3_flat_distance(m->body.pos, m->headway_at);
    if (gained > HEADWAY) {
        m->headway_at = m->body.pos;
        m->no_headway = 0.0f;
    } else {
        m->no_headway += dt;
    }
    if (there || m->state_time >= c->wander_time || m->no_headway >= WANDER_STUCK) {
        const bool held = !there && m->no_headway >= WANDER_STUCK && m->state_time < c->wander_time;
        if (held) m->wander_dir = turned(m->wander_dir, NAV3D_DIRS / 2);   /* the next wander turns back */
        const Walker3Why why = there ? WALKER3_WHY_ARRIVED : held ? WALKER3_WHY_NO_HEADWAY : WALKER3_WHY_WANDERED;
        walker3_set_state(ws, i, WALKER3_IDLE, why, held ? m->no_headway : m->state_time, held ? WANDER_STUCK : c->wander_time, 0.0f);
        m->state_time = -c->idle_time * 0.5f * rng_float01(&m->rng);   /* idles 0.5 .. 1.5 times its idle time */
        return;
    }
    walk_to(m, c, t, m->aim, c->wander_speed, dt, cmd);
}

static void think_chase(Walkers3 *ws, int i, const Walker3World *w, Vec3 target, bool alive, float dt, PmoveCmd *cmd)
{
    Walker3 *m = &ws->items[i];
    const Walker3Config *c = walker3_kind_config(ws, m);
    PmoveTuning fallback;
    const PmoveTuning *t = walker3_world_tuning(w, &fallback);
    m->unseen = m->sees ? 0.0f : m->unseen + dt;
    if (!alive || m->unseen >= c->lose_time) {   /* gone, or lost: back to wandering round here */
        m->home = m->body.pos;
        walker3_set_state(ws, i, WALKER3_IDLE, alive ? WALKER3_WHY_LOST_TARGET : WALKER3_WHY_TARGET_GONE, m->unseen, c->lose_time, 0.0f);
        return;
    }
    update_claw(m, c, target);
    if (m->sees && in_reach(m, c, target) && m->attack_clock <= 0.0f) {
        walker3_set_state(ws, i, WALKER3_ATTACK, WALKER3_WHY_IN_REACH, walker3_flat_distance(m->body.pos, target), attack_range(m, c), 0.0f);
        m->struck = false;
        m->attack_clock = c->cooldown;
        walker3_emit(ws, WALKER3_EV_SWING, i, 0);
        return;
    }
    if (walker3_leap_begin(ws, i, target)) return;   /* a leaping kind in its band: it crouches to spring */
    /* CHASE treats "no way" and "not known yet" alike: it stands, faces
     * the target and asks again next tick. */
    bool unfinished = false;
    const bool blocks = walker3_blocks_on(w);
    m->aim = blocks ? walker3_block_way(ws, m, w, target, 0, dt, &unfinished) : find_way(ws, m, c, walker3_nav(w, m->kind), target, true, dt, &unfinished);
    if (c->keep_distance > 0.0f && !m->clawing && m->sees && m->body.on_ground && walker3_flat_distance(m->body.pos, target) < c->keep_distance) {
        retreat(m, c, t, blocks ? NULL : walker3_nav(w, m->kind), target, dt, cmd);   /* too near: it steps back and keeps its eyes on it */
        return;
    }
    const bool close = m->sees && walker3_flat_distance(m->body.pos, target) < attack_range(m, c) * CLOSE;
    if (close || walker3_flat_distance(m->aim, m->body.pos) < 0.05f) {
        walker3_turn_towards(m, c, walker3_yaw_to(m->body.pos, target), dt);   /* there: face it, wait for the swing */
        return;
    }
    walk_to(m, c, t, m->aim, c->speed, dt, cmd);
}

static void think(Walkers3 *ws, int i, const Walker3World *w, Vec3 target, bool alive, float g, float dt, PmoveCmd *cmd)
{
    Walker3 *m = &ws->items[i];
    const Walker3Config *c = walker3_kind_config(ws, m);
    switch (m->state) {
    case WALKER3_IDLE:
    case WALKER3_WANDER:
        think_calm(ws, i, w, target, alive, dt, cmd);
        break;
    case WALKER3_CHASE:
        think_chase(ws, i, w, target, alive, dt, cmd);
        break;
    case WALKER3_ATTACK:
        walker3_turn_towards(m, c, walker3_yaw_to(m->body.pos, target), dt);
        update_claw(m, c, target);
        if (!m->struck && m->state_time >= c->windup) {
            m->struck = true;
            if (alive && in_reach(m, c, target) && m->sees) {
                if (m->clawing) walker3_emit(ws, WALKER3_EV_HIT, i, c->claw_damage > 0 ? c->claw_damage : c->damage);
                else if (c->fire_range > 0.0f) emit_fire(ws, i, c->damage, target);
                else walker3_emit(ws, WALKER3_EV_HIT, i, c->damage);
            }
        }
        if (m->state_time >= c->windup + c->recover) walker3_set_state(ws, i, WALKER3_CHASE, WALKER3_WHY_BLOW_DONE, m->state_time, 0.0f, 0.0f);
        break;
    case WALKER3_HURT:
        if (m->state_time >= c->hurt_time) walker3_set_state(ws, i, WALKER3_CHASE, WALKER3_WHY_STAGGER_DONE, m->state_time, 0.0f, 0.0f);
        break;
    case WALKER3_LEAP:
        walker3_leap_think(ws, i, target, alive, g, dt);   /* no keys: it stands, or flies */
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

/* Keeps each map's FOLLOWED target on the target's node (nav3d_follow), once
 * a tick, while any free walker that walks that map hunts it; the chasers
 * read its field. Each map (the shared one and the kinds' own) is followed
 * once, however many kinds walk it. */
static void follow_target(const Walkers3 *ws, const Walker3World *w, Vec3 target, bool target_alive)
{
    if (w == NULL || !target_alive) return;
    bool hunted[WALKERS3_KINDS] = { false };   /* a free walker of this kind hunts */
    for (int i = 0; i < WALKERS3_MAX; i++) {
        const Walker3 *m = &ws->items[i];
        const bool hunts = m->state == WALKER3_CHASE || m->state == WALKER3_ATTACK || m->state == WALKER3_HURT || m->state == WALKER3_LEAP;
        if (m->active && !m->held && hunts) hunted[SDL_clamp(m->kind, 0, WALKERS3_KINDS - 1)] = true;
    }
    for (int k = 0; k < WALKERS3_KINDS; k++) {
        Nav3d *nav = walker3_nav(w, k);
        if (!hunted[k] || nav == NULL || !nav->built) continue;
        bool done = false;   /* an earlier kind on the same map followed it already */
        for (int j = 0; j < k && !done; j++) done = hunted[j] && walker3_nav(w, j) == nav;
        if (!done) nav3d_follow(nav, goal_node(nav, target));
    }
}

void walkers3_tick(Walkers3 *ws, const Walker3World *w, Vec3 target, bool target_alive, float dt)
{
    drop_read_events(ws);
    PmoveTuning fallback;
    const PmoveTuning *t = walker3_world_tuning(w, &fallback);
    PmoveTuning bodies[WALKERS3_KINDS];   /* each kind's body (its size), made once a tick */
    for (int k = 0; k < WALKERS3_KINDS; k++) bodies[k] = walker3_body_tuning(&ws->kinds[k], t);
    if (walker3_blocks_on(w)) blockpath3_step(w->paths, w->blocks);   /* last tick's asks searched, edits mended */
    else follow_target(ws, w, target, target_alive);
    ws->floods_left = WALKERS3_FLOODS;
    for (int i = 0; i < WALKERS3_MAX; i++) {
        Walker3 *m = &ws->items[i];
        if (!m->active) continue;
        const Walker3Config *c = walker3_kind_config(ws, m);
        PmoveBody *b = &m->body;
        b->prev_pos = b->pos;
        b->prev_yaw = b->yaw;
        b->prev_eye = b->eye;
        m->prev_walk = m->walk;
        if (m->held) continue;   /* the game's: drawn standing where it is, nothing else */
        m->state_time += dt;
        m->leap_clock = SDL_max(0.0f, m->leap_clock - dt);
        m->attack_clock = SDL_max(0.0f, m->attack_clock - dt);
        m->hurt_flash = SDL_max(0.0f, m->hurt_flash - 3.0f * dt);
        m->sees = walker3_alive(m) && target_alive && sees(m, c, w, target);
        PmoveCmd cmd = { 0 };
        const PmoveTuning *body = &bodies[SDL_clamp(m->kind, 0, WALKERS3_KINDS - 1)];
        think(ws, i, w, target, target_alive, body->gravity, dt, &cmd);
        if (w != NULL && w->move.trace != NULL) pmove3_tick(b, body, &w->move, &cmd, dt);   /* the dead too: a body falls */
        walker3_walk_by(m, c, b->prev_pos);
    }
    ws->ticked_events = ws->event_count;
}

bool walkers3_hurt(Walkers3 *ws, int i, int amount, Vec3 dir)
{
    if (i < 0 || i >= WALKERS3_MAX || amount <= 0) return false;
    Walker3 *m = &ws->items[i];
    if (!walker3_alive(m)) return false;
    const Walker3Config *c = walker3_kind_config(ws, m);
    m->health -= amount;
    m->hurt_flash = 1.0f;
    m->body.vel = vec3_add(m->body.vel, vec3_scale(vec3(dir.x, 0.0f, dir.z), (float)amount * c->knockback));
    m->unseen = 0.0f;
    m->goal = -1;
    if (m->health <= 0) {
        walker3_set_state(ws, i, WALKER3_DEAD, WALKER3_WHY_KILLED, (float)amount, (float)m->health, 0.0f);
        walker3_emit(ws, WALKER3_EV_DIED, i, amount);
        return true;
    }
    walker3_emit(ws, WALKER3_EV_HURT, i, amount);
    /* The dice are thrown on every hit, so its randomness moves on the same however it ends. A blow
     * being dealt or a leap in the air goes on; otherwise it staggers (by its pain chance) or chases. */
    const bool staggers = rng_float01(&m->rng) < c->pain_chance;
    const bool committed = m->state == WALKER3_ATTACK || (m->state == WALKER3_LEAP && m->leap_phase == WALKER3_LEAP_AIR);
    if (!committed) walker3_set_state(ws, i, staggers ? WALKER3_HURT : WALKER3_CHASE, WALKER3_WHY_HIT, (float)amount, (float)m->health, c->pain_chance);
    return false;
}
