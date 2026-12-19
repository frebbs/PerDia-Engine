/* =============================================================================
 * game/world.c: the rules of PerDia Halls (see world.h)
 *
 * Every tick runs the same steps in the same order, so a seed and the
 * inputs always replay the same game:
 *   the player looks, moves (pmove3) and fires -> the pickups and the key
 *   are collected -> the doors open for whoever may pass -> the walkers
 *   think and walk, and their blows land -> the barrels' fuses burn and
 *   blasts go off -> the exit, a death, the game over.
 * The engine's systems do the work; this file wires them to the level and
 * turns their events into the game's (core/events.h, game/events.def).
 * The gun and the blasts' damage are in game/combat.c.
 * ============================================================================= */
#include "game/world.h"
#include "game/game_info.h"   /* world_score_run, world_score_best: the score hooks */

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/tuning.h"
#include "game/combat.h"
#include "game/level_text.h"
#include "audio/audio3d.h"          /* AudioScene: where the World is heard from */
#include "render3d/orient3d.h"     /* basis3_from_yaw_pitch_roll: the ears face the view */

/* ---- Events, traces --------------------------------------------------------------- */

void world_emit(World *w, EventType type, int value, Vec3 at)
{
    GameEvent e = {
        .type = type, .value = value, .place = EVENT_PLACE_WORLD, .at = at,
        .wave = w->wave, .lives = w->lives, .score = w->score,
        .difficulty = (int)w->difficulty, .mode = (int)w->mode,
        .flawless = !w->wave_life_lost, .perfect = w->wave_misses == 0,
        .cheated = w->cheated || w->demo,
    };
    events_push(&w->events, &e);
}

void world_emit_centred(World *w, EventType type, int value)
{
    const int before = w->events.count;
    world_emit(w, type, value, vec3(0.0f, 0.0f, 0.0f));
    if (w->events.count > before) w->events.items[before].place = EVENT_PLACE_NONE;   /* pushed: take its place away */
}

void world_trace(const World *w, Vec3 start, Vec3 end, Vec3 half, Trace3 *t)
{
    brush3_trace_begin(t);
    level_trace_brushes(&w->level, start, end, half, t);
    doors3_trace(&w->doors, t, HIT_DOORS, start, end, half);
    lifts3_trace(&w->lifts, t, HIT_LIFTS, start, end, half);
    hazards3_trace_box(&w->hazards, t, HIT_BARRELS, start, end, half);
    brush3_trace_finish(t, start, end);
}

bool world_open_line(const World *w, Vec3 a, Vec3 b)
{
    Trace3 t;
    brush3_trace_begin(&t);
    level_trace_brushes(&w->level, a, b, vec3(0, 0, 0), &t);
    doors3_trace(&w->doors, &t, HIT_DOORS, a, b, vec3(0, 0, 0));
    lifts3_trace(&w->lifts, &t, HIT_LIFTS, a, b, vec3(0, 0, 0));
    brush3_trace_finish(&t, a, b);
    return !t.start_solid && t.fraction >= 0.999f;
}

/* The callbacks the engine's systems ask through ('user' is the World). */
static void trace_cb(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    world_trace(user, start, end, half, out);
}

static bool sees_cb(void *user, Vec3 eye, Vec3 target)
{
    return world_open_line(user, eye, target);
}

Walker3World world_walker_world(const World *w)
{
    /* The callbacks only read the World; the cast drops 'const' for the user pointer the engine hands back. */
    World *u = (World *)w;
    return (Walker3World){ .move = { trace_cb, u }, .tuning = &w->move, .nav = &u->nav, .user = u, .sees = sees_cb };
}

/* The walking map's questions, answered from the level's brushes and the lifts at every stop (doors open;
 * a locked door, and a lift's stop it is away from, are barriers). */
static void nav_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Nav3dTrace *out)
{
    const World *w = user;
    Trace3 t;
    brush3_trace_begin(&t);
    level_trace_brushes(&w->level, start, end, half, &t);
    lifts3_trace_stops(&w->lifts, &t, HIT_LIFTS, start, end, half);   /* every stop's top is a floor of the map */
    brush3_trace_finish(&t, start, end);
    *out = (Nav3dTrace){ t.fraction, t.start_solid, t.end, t.normal };
}

static int nav_floors(void *user, float x, float z, float min_normal_y, float *tops, int max)
{
    const World *w = user;
    const int n = level_floors(&w->level, x, z, min_normal_y, tops, max);
    return n + lifts3_floors(&w->lifts, x, z, tops + n, max - n);   /* a lift's top at every stop: a node at each */
}

static bool nav_barrier(void *user, int i, Vec3 *lo, Vec3 *hi)
{
    const World *w = user;
    if (i < w->doors.count) return doors3_barrier(&w->doors, i, lo, hi);
    return lifts3_barrier(&w->lifts, i - w->doors.count, lo, hi);   /* a lift's stop it is away from */
}

Nav3dWorld world_nav_world(const World *w)
{
    /* The callbacks only read the World; the cast drops 'const' for the user pointer handed back. */
    return (Nav3dWorld){ .user = (World *)w, .trace = nav_trace, .floors = nav_floors, .barrier = nav_barrier,
                         .barrier_count = w->doors.count + lifts3_barrier_count() };
}

/* ---- Starting ---------------------------------------------------------------------- */

void world_place_player(World *w, Vec3 feet, float yaw)
{
    pmove3_spawn(&w->player.body, &w->move, feet, yaw);
}

static void spawn_player(World *w)
{
    Player *p = &w->player;
    const Keys3 keys = p->keys;   /* a death keeps the keys */
    SDL_memset(p, 0, sizeof *p);
    p->keys = keys;
    p->alive = true;
    p->health = (int)((float)tune.player_health * ship_def(w->ship)->health);
    p->ammo = tune.player_start_ammo + ship_def(w->ship)->ammo;
    p->body.speed_scale = ship_def(w->ship)->speed;
    world_place_player(w, w->level.spawn, w->level.spawn_yaw);
}

/* The walkers' numbers by kind, from the tuning file (0 a shambler, 1 a hound). */
static void walker_kinds(Walkers3 *ws)
{
    for (int k = 0; k < 2; k++) {
        Walker3Config c = walker3_config_default();
        c.health = tune.walker_health[k];
        c.speed = tune.walker_speed[k];
        c.damage = tune.walker_damage[k];
        c.reach = tune.walker_reach[k];
        c.windup = tune.walker_windup[k];
        c.sight_range = tune.walker_sight[k];
        c.eye_height = k == 0 ? 1.55f : 0.7f;
        ws->kinds[k] = c;
    }
}

/* The halls fresh: the level, its doors, pickups, barrels, walkers and map. */
static void start_level(World *w)
{
    level_build(&w->level, &w->doors);
    char error[256];   /* a level mistake's message (systems/level3d_text.h: LEVEL3_ERROR_SIZE) */
    if (!level_text_load(w, error, sizeof error)) SDL_Log("halls: %s", error);   /* the halls' tests catch it */
    w->doors.cfg = (Doors3Config){ tune.door_speed, tune.door_hold_time, tune.door_trigger_range, tune.door_lock_range };
    Pickups3Config pc = pickups3_config_default();
    pc.radius = tune.pickup_radius;
    pickups3_init(&w->pickups, &pc);
    Hazards3Config hc = hazards3_config_default();
    hc.health = tune.barrel_health;
    hc.blast_radius = tune.blast_radius;
    hc.blast_damage = tune.blast_damage;
    hc.chain_delay = tune.chain_delay;
    hazards3_init(&w->hazards, &hc);
    walkers3_init(&w->walkers, NULL);
    walker_kinds(&w->walkers);
    for (int i = 0; i < w->level.thing_count; i++) {
        const LevelThing *t = &w->level.things[i];
        switch (t->type) {
        case THING_HEALTH: (void)pickups3_add(&w->pickups, PICKUP_HEALTH, tune.health_pickup, t->pos, 0.0f); break;
        case THING_AMMO:   (void)pickups3_add(&w->pickups, PICKUP_AMMO, tune.ammo_pickup, t->pos, 0.0f); break;
        case THING_KEY:    (void)pickups3_add(&w->pickups, PICKUP_KEY, t->kind, t->pos, 0.0f); break;
        case THING_BARREL: (void)hazards3_add(&w->hazards, t->pos, t->kind); break;
        case THING_WALKER:
            (void)walkers3_spawn(&w->walkers, t->kind, t->pos, t->yaw, w->seed ^ ((Uint64)t->seed * 7919u), &w->move);
            break;
        default: break;
        }
    }
    Nav3dConfig nc = nav3d_config_default();
    nc.lo_x = -17.0f;
    nc.lo_z = -29.0f;
    nc.hi_x = 17.0f;
    nc.hi_z = 29.0f;
    nc.half = pmove3_half(&w->move, false);
    nc.step_height = w->move.step_height;
    const Nav3dWorld nw = world_nav_world(w);
    nav3d_build(&w->nav, &nc, &nw);
    w->player.keys = 0;
    spawn_player(w);
    w->wave_life_lost = false;
    w->wave_misses = 0;
    w->message = MSG_NONE;
    world_emit_centred(w, EVT_WAVE_STARTED, 0);
}

void world_start(World *w, const GameSetup *setup)
{
    GameSetup s = *setup;   /* copied FIRST: 'setup' may be w->setup itself */
    SDL_memset(w, 0, sizeof *w);
    w->setup = s;
    w->mode = s.mode;
    w->difficulty = s.difficulty;
    w->seed = s.seed;
    w->demo = s.demo;
    w->speed_percent = s.speed_percent > 0 ? s.speed_percent : 100;
    w->cheat_infinite_lives = s.infinite_lives;
    w->cheated = s.infinite_lives || s.cheat_ship;
    w->ship = (s.ship >= 0 && s.ship < SHIP_COUNT) ? s.ship : SHIP_BALANCED;
    w->lives = difficulty_profile(w->difficulty)->lives;
    w->next_extra_life = tune.extra_life_every;
    w->shake_strength = 1.0f;
    w->move = pmove3_default_tuning();
    w->move.move_speed = tune.player_speed;
    rng_seed(&w->rng, s.seed, 1u);
    w->wave = 1;
    world_emit_centred(w, EVT_GAME_STARTED, 0);
    start_level(w);
}

/* ---- The player ------------------------------------------------------------------------ */

static void look_and_move(World *w, const Input *in, float dt)
{
    PmoveBody *b = &w->player.body;
    b->prev_pos = b->pos;
    b->prev_yaw = b->yaw;
    b->prev_pitch = b->pitch;
    b->prev_eye = b->eye;
    b->pos = vec3_add(b->pos, w->carry);   /* the lift under the feet moved this tick: after prev_, so drawing glides */
    b->yaw = angle_delta(0.0f, b->yaw + in->mouse_dx * tune.mouse_turn + in->axis[AXIS_LOOK_X] * tune.turn_rate * dt);
    b->pitch = SDL_clamp(b->pitch + in->mouse_dy * tune.mouse_turn + in->axis[AXIS_LOOK_Y] * tune.turn_rate * dt,
                         -tune.pitch_limit, tune.pitch_limit);
    const PmoveCmd cmd = { .forward = -in->move_y, .side = in->move_x, .jump = input_down(in, ACTION_JUMP),
                           .crouch = input_down(in, ACTION_CROUCH) };
    const PmoveWorld pw = { trace_cb, w };
    pmove3_tick(b, &w->move, &pw, &cmd, dt);
}

void combat_hurt_player(World *w, int amount, Vec3 from)
{
    (void)from;   /* where the blow came from: the sound of being hit is the player's own, centred */
    Player *p = &w->player;
    if (!p->alive || amount <= 0 || w->cheat_immortal) return;
    p->health -= amount;
    p->hurt_flash = 1.0f;
    shake_add(&w->shake, tune.trauma_hurt, 1.0f);
    if (p->health > 0) return;
    p->health = 0;
    p->alive = false;
    p->dead_time = 0.0f;
    w->wave_life_lost = true;
    if (!w->cheat_infinite_lives) w->lives--;
    world_emit_centred(w, EVT_PLAYER_HIT, 0);
}

/* After a death: the next life at the start, or the game over. */
static void update_dead(World *w, float dt)
{
    Player *p = &w->player;
    p->dead_time += dt;
    p->body.prev_pos = p->body.pos;
    p->body.prev_eye = p->body.eye;
    p->body.eye = SDL_max(0.3f, p->body.eye - dt * 2.0f);   /* the view sinks to the floor */
    if (p->dead_time < tune.respawn_time) return;
    if (w->lives <= 0) {
        w->phase = PHASE_GAME_OVER;
        w->phase_time = 0.0f;
        world_emit_centred(w, EVT_GAME_OVER, 0);
        return;
    }
    spawn_player(w);
}

static bool on_exit(const World *w)
{
    const Vec3 f = w->player.body.pos, lo = w->level.exit_lo, hi = w->level.exit_hi;
    return f.x >= lo.x && f.x <= hi.x && f.z >= lo.z && f.z <= hi.z && f.y >= lo.y && f.y <= hi.y;
}

static void update_playing(World *w, const Input *in, float dt)
{
    Player *p = &w->player;
    combat_lifts(w, dt);   /* first: the lifts move, and carry who stands on them */
    if (p->alive) {
        look_and_move(w, in, dt);
        combat_fire(w, in, dt);
    } else {
        update_dead(w, dt);
        if (w->phase != PHASE_PLAYING) return;
    }
    combat_use(w, in, dt);
    combat_pickups(w, dt);
    combat_doors(w, dt);
    combat_walkers(w, dt);
    combat_hazards(w, dt);
    combat_links(w, dt);   /* last: what this tick's events set off */
    if (p->alive && on_exit(w)) {
        combat_add_score(w, tune.exit_bonus * w->wave, p->body.pos);
        w->message = MSG_EXIT;
        w->message_age = 0.0f;
        w->phase = PHASE_WAVE_CLEAR;
        w->phase_time = 0.0f;
        world_emit_centred(w, EVT_WAVE_CLEARED, 0);
    }
}

void world_update(World *w, const Input *in, int players, float dt)
{
    (void)players;   /* one player (GAME_PLAYERS is not set): 'in' is player 0's Input, in[0] */
    events_clear(&w->events);
    w->time += dt;
    w->ticks++;
    w->phase_time += dt;
    w->message_age += dt;
    w->shot_age += dt;
    shake_decay(&w->shake, tune.trauma_decay, dt);
    Player *p = &w->player;
    p->hurt_flash = SDL_max(0.0f, p->hurt_flash - dt * 2.0f);
    p->pickup_flash = SDL_max(0.0f, p->pickup_flash - dt * 3.0f);
    for (int i = 0; i < FLASH_MAX; i++) {
        w->flashes[i].age += dt;
        if (w->flashes[i].age > tune.blast_light_time) w->flashes[i].active = false;
    }
    switch (w->phase) {
    case PHASE_PLAYING:
        update_playing(w, in, dt);
        break;
    case PHASE_WAVE_CLEAR:
        if (w->phase_time >= tune.level_clear_time) {
            w->wave++;
            w->phase = PHASE_PLAYING;
            w->phase_time = 0.0f;
            start_level(w);
        }
        break;
    case PHASE_GAME_OVER:
        if (w->phase_time >= tune.game_over_input_delay && input_pressed(in, ACTION_FIRE)) {
            GameSetup again = w->setup;
            const int hi = w->hi_score;
            const float shake = w->shake_strength;
            if (w->mode != MODE_DAILY) again.seed = w->seed * 6364136223846793005ull + 1442695040888963407ull;
            world_start(w, &again);
            w->hi_score = hi;
            w->shake_strength = shake;
        }
        break;
    }
}

/* ---- The view between ticks ----------------------------------------------------------------- */

Vec3 world_eye(const World *w, float alpha)
{
    const PmoveBody *b = &w->player.body;
    const Vec3 feet = vec3_lerp(b->prev_pos, b->pos, alpha);
    return vec3_add(feet, vec3(0.0f, b->prev_eye + (b->eye - b->prev_eye) * alpha, 0.0f));
}

float world_yaw(const World *w, float alpha)
{
    const PmoveBody *b = &w->player.body;
    return b->prev_yaw + angle_delta(b->prev_yaw, b->yaw) * alpha;
}

float world_pitch(const World *w, float alpha)
{
    const PmoveBody *b = &w->player.body;
    return b->prev_pitch + (b->pitch - b->prev_pitch) * alpha;
}

/* ---- Where the World is heard from (GAME_AUDIO_SCENE) ------------------------------------------ */

/* A sound's point is lifted this far before the line to it is traced: a
 * walker's point is its feet, on the floor, which a line would graze. */
static const float SOUND_LIFT = 0.5f;

/* The occluder: a wall or a shut door between the ears and the sound
 * muffles it fully; the mixer glides the change, so a door opening fades
 * the sound in. 'user' is the World (read only). */
static float occlusion_cb(void *user, Vec3 ear, Vec3 at)
{
    return world_open_line(user, ear, vec3_add(at, vec3(0.0f, SOUND_LIFT, 0.0f))) ? 0.0f : 1.0f;
}

bool halls_audio_scene(const World *w, AudioScene *out)
{
    const Basis3 b = basis3_from_yaw_pitch_roll(world_yaw(w, 1.0f), world_pitch(w, 1.0f), 0.0f);
    out->listener = (AudioListener){ .pos = world_eye(w, 1.0f), .forward = b.forward, .up = b.up, .rear = 1.0f };
    out->occluder = occlusion_cb;
    out->user = (void *)w;   /* the occluder only reads it; the cast drops 'const' for the callback's pointer */
    out->zones = w->level.zones;
    out->zone_count = w->level.zone_count;
    out->zone_fade = 1.0f;   /* a metre either side of a doorway */
    out->outside = LEVEL_OUTSIDE_ROOM;
    return true;
}

/* ---- The engine's other questions ---------------------------------------------------------------- */

bool world_hiscore_counts(const World *w)
{
    return !w->cheated && !w->demo && w->speed_percent >= 100;
}

bool world_score_run(const World *w, ScoreEntry *entry)
{
    entry->score = w->score;
    entry->wave  = w->wave;
    entry->ship  = (int)w->ship;
    return world_hiscore_counts(w);
}

void world_score_best(World *w, int best)
{
    w->hi_score = best;   /* shown in the HUD, never raised by the rules */
}

void world_set_speed(World *w, int percent)
{
    w->speed_percent = run_speed_percent(w->speed_percent, percent);
}

float world_music_intensity(const World *w)
{
    if (w->phase != PHASE_PLAYING) return 0.3f;
    int chasing = 0;
    for (int i = 0; i < WALKERS3_MAX; i++) chasing += w->walkers.items[i].state == WALKER3_CHASE ? 1 : 0;
    return SDL_min(1.0f, 0.4f + 0.2f * (float)chasing);
}

void world_apply_autofire(const World *w, Input *in)
{
    if (w->phase == PHASE_GAME_OVER) return;
    input_autofire(in, ACTION_FIRE, false);
}

void world_cheat_set_infinite_lives(World *w, bool on)
{
    run_cheat_switch(&w->cheat_infinite_lives, &w->cheated, on);
}

void world_cheat_set_immortal(World *w, bool on)
{
    run_cheat_switch(&w->cheat_immortal, &w->cheated, on);
}

void world_cheat_clear_wave(World *w)
{
    if (w->phase != PHASE_PLAYING) return;
    w->cheated = true;
    world_place_player(w, vec3_scale(vec3_add(w->level.exit_lo, w->level.exit_hi), 0.5f), 0.0f);
    w->player.body.pos.y = 0.0f;
}

int world_cheat_skip_wave(World *w)
{
    if (w->phase == PHASE_GAME_OVER) return w->wave;
    w->cheated = true;
    w->wave++;
    w->phase = PHASE_PLAYING;
    w->phase_time = 0.0f;
    start_level(w);
    return w->wave;   /* the wave it is at now (app_skip_to_wave) */
}
