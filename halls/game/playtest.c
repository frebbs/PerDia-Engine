/* =============================================================================
 * game/playtest.c: the halls' playtest (core/playtest.h): its levels, its
 * goals, its seeker, and what a report reads of a World
 *
 *   levels  halls      the halls from the spawn, as a game begins
 *           courtyard  at the red door, the key in hand: the last stretch
 *   goals   exit       reach the exit pad (the red key opens the way)
 *           key        take the red key from the store's alcove
 *           clear      defeat every walker
 *           survive    stay alive for a minute
 *   agent   seeker     systems/seeker3d.h on the player's walking map
 *
 * The halls' small choices for the seeker (its Seeker3Sees): where each goal
 * sends it (the key, then the exit; the nearest walker; a health pack when
 * hurt), and what it shoots (the nearest walker in sight within 14 m, while
 * it has ammo).
 *
 * TWO MAPS of the player's own, both built from the halls' answers with the
 * PLAYER'S barriers (a door locked to the player; the red door is not once
 * the key is held), never the walkers' map (w->nav), which a search would
 * change: one for the seeker, one for the report's walk to the goal and its
 * reasons. The report's is used in a replay too, where no seeker plays, so
 * the two must not be one. Each is a static here (about 4.3 MB): one run at
 * a time.
 * ============================================================================= */

#include "game/world.h"
#include "game/game_info.h"

#include <SDL3/SDL.h>
#include "core/playtest.h"
#include "core/tuning.h"
#include "systems/seeker3d.h"

enum { GOAL_EXIT, GOAL_KEY, GOAL_CLEAR, GOAL_SURVIVE };

/* Metres: a walker in range to shoot, near enough to a place, to a foe; a
 * minute; health under this share of the most sends it for a health pack. */
static const float FIGHT_RANGE = 14.0f, ARRIVE = 0.3f, ARRIVE_FOE = 3.0f, SURVIVE_SECONDS = 60.0f, HURT = 0.5f;

/* ---- The player's walking map ------------------------------------------------------- */

/* Barrier i for the PLAYER: a door it cannot open (held shut, or locked by
 * a key it does not hold), then the lifts' stops as the walkers' map has
 * them. 'user' is the World, only read. */
static bool player_barrier(void *user, int i, Vec3 *lo, Vec3 *hi)
{
    const World *w = user;
    if (i < w->doors.count) {
        const Door3 *d = &w->doors.doors[i];
        const bool locked = d->held == DOOR3_HELD_SHUT || (d->held == DOOR3_FREE && d->key != 0 && !keys3_has(w->player.keys, d->key));
        if (!d->active || !locked) return false;
        *lo = d->mover.shape.mins;
        *hi = d->mover.shape.maxs;
        return true;
    }
    return lifts3_barrier(&w->lifts, i - w->doors.count, lo, hi);
}

/* The halls' answers to a walking map, with the player's barriers. */
static Nav3dWorld player_nav_world(const World *w)
{
    Nav3dWorld nw = world_nav_world(w);
    nw.barrier = player_barrier;
    return nw;
}

/* ---- Where a goal sends the player ------------------------------------------------------- */

static float flat_dist(Vec3 a, Vec3 b)
{
    return SDL_sqrtf((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z));
}

/* The nearest pickup of 'kind' lying there now, to 'from'. */
static bool nearest_pickup(const World *w, int kind, Vec3 from, Vec3 *out)
{
    float best = 1e30f;
    for (int i = 0; i < w->pickups.count; i++) {
        const Pickup3 *k = &w->pickups.items[i];
        if (!k->active || k->wait > 0.0f || k->kind != kind || flat_dist(k->pos, from) >= best) continue;
        best = flat_dist(k->pos, from);
        *out = k->pos;
    }
    return best < 1e30f;
}

/* The live walker nearest the player BY WALK on 'map' (one search, from the
 * player's node: a walk there is a walk back, near enough to choose by);
 * false when no walker can be walked to. */
static bool nearest_walker(const World *w, Seeker3Map *map, Vec3 *out)
{
    const int from = seeker3_map_node(map, w->player.body.pos);
    if (from < 0) return false;
    nav3d_flow(&map->nav, from);
    float best = NAV3D_FAR;
    for (int i = 0; i < WALKERS3_MAX; i++) {
        const Walker3 *m = &w->walkers.items[i];
        const int node = walker3_alive(m) ? seeker3_map_node(map, m->body.pos) : -1;
        if (node < 0 || nav3d_walk(&map->nav, node) >= best) continue;
        best = nav3d_walk(&map->nav, node);
        *out = m->body.pos;
    }
    return best < NAV3D_FAR;
}

static bool any_walker(const World *w)
{
    for (int i = 0; i < WALKERS3_MAX; i++) {
        if (walker3_alive(&w->walkers.items[i])) return true;
    }
    return false;
}

static int health_max(const World *w)
{
    return (int)((float)tune.player_health * ship_def(w->ship)->health);
}

/* Where goal 'goal' wants the player now, the ways judged on 'map', and
 * how near counts as there ('*arrive', metres: a walker is fought from a
 * few metres off); false: nowhere (hold and fight). A walker no way leads
 * to sends it for the key. */
static bool goal_target(const World *w, int goal, Seeker3Map *map, Vec3 *out, float *arrive)
{
    *arrive = ARRIVE;
    const Vec3 at = w->player.body.pos;
    const bool keyed = keys3_has(w->player.keys, LEVEL_RED_KEY);
    switch (goal) {
    case GOAL_EXIT:
        if (!keyed && nearest_pickup(w, PICKUP_KEY, at, out)) return true;
        *out = vec3_scale(vec3_add(w->level.exit_lo, w->level.exit_hi), 0.5f);
        out->y = 0.0f;
        return true;
    case GOAL_KEY:     return nearest_pickup(w, PICKUP_KEY, at, out);
    case GOAL_CLEAR:
        if (nearest_walker(w, map, out)) {
            *arrive = ARRIVE_FOE;
            return true;
        }
        return !keyed && any_walker(w) && nearest_pickup(w, PICKUP_KEY, at, out);
    case GOAL_SURVIVE: return w->player.health < (int)((float)health_max(w) * HURT) && nearest_pickup(w, PICKUP_HEALTH, at, out);
    default:           return false;
    }
}

/* What to shoot: the nearest live walker in sight within range, its chest. */
static bool pick_aim(const World *w, Vec3 eye, Vec3 *out)
{
    float best = FIGHT_RANGE;
    for (int i = 0; i < WALKERS3_MAX; i++) {
        const Walker3 *m = &w->walkers.items[i];
        if (!walker3_alive(m)) continue;
        const Vec3 chest = vec3_add(m->body.pos, vec3(0.0f, m->kind == 1 ? 0.5f : 1.2f, 0.0f));
        const float d = vec3_length(vec3_sub(chest, eye));
        if (d >= best || !world_open_line(w, eye, chest)) continue;
        best = d;
        *out = chest;
    }
    return best < FIGHT_RANGE;
}

/* ---- The seeker ------------------------------------------------------------------------------ */

typedef struct HallsSeeker {
    Seeker3    seeker;
    Seeker3Map map;
    int        goal;
} HallsSeeker;

static HallsSeeker g_agent;      /* the seeker's state and map: one run at a time */
static Seeker3Map  g_watch_map;  /* the report's map (playtest_begin builds it) */

static void seeker_act(void *self, const AgentView *view, Input *out)
{
    HallsSeeker *a = self;
    const World *w = view->observation;
    const Player *p = &w->player;
    const PmoveBody *b = &p->body;
    Seeker3Sees v;
    SDL_zero(v);
    v.active = p->alive && w->phase == PHASE_PLAYING;
    v.feet = b->pos;
    v.yaw = b->yaw;
    v.pitch = b->pitch;
    v.eye = b->eye;
    v.ground_speed = pmove3_ground_speed(b);
    const Nav3dWorld nw = player_nav_world(w);
    if (!a->map.built) seeker3_map_build(&a->map, &w->nav.cfg, &nw);
    seeker3_map_follow(&a->map, &nw);
    v.has_goal = goal_target(w, a->goal, &a->map, &v.goal, &v.arrive);
    v.has_aim = p->ammo > 0 && pick_aim(w, vec3_add(b->pos, vec3(0.0f, b->eye, 0.0f)), &v.aim);
    v.turn_per_mouse = tune.mouse_turn;
    v.fire = ACTION_FIRE;
    v.jump = ACTION_JUMP;
    seeker3_act(&a->seeker, &a->map, &v, view->tick, out);
}

static Agent make_seeker(int goal, Uint64 seed)
{
    (void)seed;   /* the seeker draws no random numbers: its run is the World's */
    seeker3_init(&g_agent.seeker);
    g_agent.map.built = false;   /* built from the World on its first tick */
    g_agent.goal = goal;
    return (Agent){ .name = "seeker", .sees = AGENT_SEES_OBSERVATION, .act = seeker_act, .self = &g_agent };
}

/* ---- The goals and levels ------------------------------------------------------------------------ */

static PlaytestGoalState check_exit(const World *w, float seconds)
{
    (void)seconds;
    if (w->phase == PHASE_WAVE_CLEAR) return PLAYTEST_MET;
    return w->phase == PHASE_GAME_OVER ? PLAYTEST_FAILED : PLAYTEST_GOING;
}

static PlaytestGoalState check_key(const World *w, float seconds)
{
    (void)seconds;
    if (keys3_has(w->player.keys, LEVEL_RED_KEY)) return PLAYTEST_MET;
    return w->phase == PHASE_GAME_OVER ? PLAYTEST_FAILED : PLAYTEST_GOING;
}

static PlaytestGoalState check_clear(const World *w, float seconds)
{
    (void)seconds;
    if (w->phase == PHASE_GAME_OVER) return PLAYTEST_FAILED;
    return any_walker(w) ? PLAYTEST_GOING : PLAYTEST_MET;
}

static PlaytestGoalState check_survive(const World *w, float seconds)
{
    if (w->phase == PHASE_GAME_OVER) return PLAYTEST_FAILED;
    return seconds >= SURVIVE_SECONDS ? PLAYTEST_MET : PLAYTEST_GOING;
}

static void start_halls(World *w, const GameSetup *setup)
{
    world_start(w, setup);
}

/* At the red door with its key: the courtyard and the exit are what is left. */
static void start_courtyard(World *w, const GameSetup *setup)
{
    world_start(w, setup);
    w->player.keys = keys3_with(w->player.keys, LEVEL_RED_KEY);
    world_place_player(w, vec3(0.0f, 0.0f, -1.0f), 0.0f);
}

/* ---- What a report reads ------------------------------------------------------------------------------ */

/* The name of the place at 'p' (the rooms of game/level.c). */
static const char *place_name(Vec3 p)
{
    if (p.z >= 2.0f) return "courtyard";
    if (p.x > 8.0f) return "alcove";
    if (p.x < -8.0f) return "closet";
    return p.z < -12.0f ? "entry hall" : "store room";
}

static void halls_begin(const World *w)
{
    const Nav3dWorld nw = player_nav_world(w);
    seeker3_map_build(&g_watch_map, &w->nav.cfg, &nw);
}

static void halls_read(const World *w, int goal, PlaytestState *out)
{
    const Player *p = &w->player;
    out->playing = w->phase != PHASE_GAME_OVER;
    out->alive = p->alive;
    out->at = p->body.pos;
    out->health = p->health;
    out->foes_health = 0;
    for (int i = 0; i < WALKERS3_MAX; i++) {
        if (walker3_alive(&w->walkers.items[i])) out->foes_health += w->walkers.items[i].health;
    }
    out->place = place_name(p->body.pos);
    const Nav3dWorld nw = player_nav_world(w);
    seeker3_map_follow(&g_watch_map, &nw);
    Vec3 target;
    float arrive;
    out->remaining = goal_target(w, goal, &g_watch_map, &target, &arrive) ? seeker3_map_walk(&g_watch_map, p->body.pos, target) : -1.0f;
    if (out->remaining >= NAV3D_FAR) out->remaining = PLAYTEST_FAR;
}

static PlaytestCount halls_event(const GameEvent *e, const char **label)
{
    switch (e->type) {
    case EVT_WALKER_DOWN:  return PLAYTEST_COUNT_KILL;
    case EVT_PICKUP_TAKEN:
    case EVT_KEY_TAKEN:    return PLAYTEST_COUNT_PICKUP;
    case EVT_WALKER_SWING: *label = e->value == 1 ? "a hound's bite" : "a shambler's blow"; return PLAYTEST_COUNT_HARM;
    case EVT_BARREL_BLAST: *label = "a barrel's blast"; return PLAYTEST_COUNT_HARM;
    default:               return PLAYTEST_COUNT_NONE;
    }
}

static void halls_why(const World *w, int goal, char *text, size_t size)
{
    Vec3 target;
    const Nav3dWorld nw = player_nav_world(w);
    seeker3_map_follow(&g_watch_map, &nw);
    float arrive;
    if (!goal_target(w, goal, &g_watch_map, &target, &arrive)) return;
    seeker3_map_why(&g_watch_map, &nw, w->player.body.pos, target, text, size);
}

static const PlaytestLevel LEVELS[] = {
    { "halls", "the halls from the spawn, as a game begins", start_halls },
    { "courtyard", "at the red door with its key: the courtyard and the exit are left", start_courtyard },
};
static const PlaytestGoal GOALS[] = {
    [GOAL_EXIT] = { "exit", "reach the exit pad (the red key opens the way)", 180.0f, check_exit },
    [GOAL_KEY] = { "key", "take the red key from the store's alcove", 120.0f, check_key },
    [GOAL_CLEAR] = { "clear", "defeat every walker", 300.0f, check_clear },
    [GOAL_SURVIVE] = { "survive", "stay alive for a minute", SURVIVE_SECONDS + 1.0f, check_survive },
};
static const PlaytestAgentKind AGENTS[] = {
    { "seeker", "walks the player's map to the goal and shoots walkers in sight (systems/seeker3d.h)", make_seeker },
};

const PlaytestGame *halls_playtest(void)
{
    static const PlaytestGame GAME = {
        .levels = LEVELS, .level_count = (int)SDL_arraysize(LEVELS),
        .goals = GOALS,   .goal_count = (int)SDL_arraysize(GOALS),
        .agents = AGENTS, .agent_count = (int)SDL_arraysize(AGENTS),
        .begin = halls_begin, .read = halls_read, .event = halls_event, .why = halls_why,
    };
    return &GAME;
}
