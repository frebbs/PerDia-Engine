/* =============================================================================
 * game/world.c: the rules of this game (see world.h)
 *
 * Every tick runs the same steps in the same order, so a seed and the
 * inputs always replay the same game. For now there is one step: the player
 * looks and moves (pmove3), and the room's walls and props stop him.
 * The rules never play a sound or draw: they EMIT events (core/events.h);
 * the engine's listeners (sounds, stats, data/achievements.txt) and
 * world_draw.c do the rest.
 * ============================================================================= */

#include "game/world.h"

#include <SDL3/SDL.h>
#include "core/tuning.h"   /* tune.*: the numbers in data/tuning.cfg */
#include "systems/run.h"   /* run_speed_percent, run_cheat_switch */
#include "audio/audio3d.h"        /* AudioScene: where the World is heard from */
#include "render3d/orient3d.h"    /* basis3_from_yaw_pitch_roll: the ears face the view */

/* Adds an event to this tick's queue, with the snapshot every event carries
 * (wave, lives, score...), so a listener never has to look back into the World. */
static void emit(World *w, EventType type, int value, Vec3 at)
{
    GameEvent e = {
        .type = type, .value = value, .place = EVENT_PLACE_WORLD, .at = at,
        .wave = w->wave, .difficulty = (int)w->difficulty, .mode = (int)w->mode,
        .flawless = true, .perfect = true,
        .cheated = w->cheated || w->demo,
    };
    events_push(&w->events, &e);
}

void world_trace(const World *w, Vec3 start, Vec3 end, Vec3 half, Trace3 *t)
{
    level_trace(&w->level, start, end, half, t);
}

/* The callback pmove3 asks the world through: 'user' is the World handed over
 * with it (a void pointer, because the engine knows no game's types). */
static void trace_cb(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    world_trace(user, start, end, half, out);
}

void world_place_player(World *w, Vec3 feet, float yaw)
{
    pmove3_spawn(&w->player.body, &w->move, feet, yaw);
}

void world_start(World *w, const GameSetup *setup)
{
    /* Copy the setup FIRST: 'setup' may point at w->setup itself ("play
     * again"), which the memset below would wipe. */
    const GameSetup s = *setup;
    SDL_memset(w, 0, sizeof *w);   /* 'sizeof *w': the World's bytes, not the pointer's */
    w->setup         = s;
    w->mode          = s.mode;
    w->difficulty    = s.difficulty;
    w->seed          = s.seed;
    w->demo          = s.demo;
    w->speed_percent = s.speed_percent > 0 ? s.speed_percent : 100;
    w->cheated       = s.infinite_lives || s.cheat_ship;
    w->wave          = 1;
    w->shake_strength = 1.0f;
    rng_seed(&w->rng, s.seed, 1u);
    w->move = pmove3_default_tuning();
    w->move.move_speed = tune.player_speed;
    level_build(&w->level);
    world_place_player(w, w->level.spawn, w->level.spawn_yaw);
    w->phase = PHASE_PLAYING;
    emit(w, EVT_GAME_STARTED, 0, w->level.spawn);
}

/* The player looks (the mouse, or the LOOK keys and stick), then walks and jumps. */
static void look_and_move(World *w, const Input *in, float dt)
{
    PmoveBody *b = &w->player.body;
    /* What was true last tick, kept for drawing between ticks (alpha). */
    b->prev_pos = b->pos;
    b->prev_yaw = b->yaw;
    b->prev_pitch = b->pitch;
    b->prev_eye = b->eye;
    b->yaw = angle_delta(0.0f, b->yaw + in->mouse_dx * tune.mouse_turn + in->axis[AXIS_LOOK_X] * tune.turn_rate * dt);
    b->pitch = SDL_clamp(b->pitch + in->mouse_dy * tune.mouse_turn + in->axis[AXIS_LOOK_Y] * tune.turn_rate * dt,
                         -tune.pitch_limit, tune.pitch_limit);
    /* move_y is -1 for forward; pmove's 'forward' is +1. */
    const PmoveCmd cmd = { .forward = -in->move_y, .side = in->move_x, .jump = input_down(in, ACTION_JUMP) };
    const PmoveWorld pw = { trace_cb, w };
    pmove3_tick(b, &w->move, &pw, &cmd, dt);
}

void world_update(World *w, const Input *in, int players, float dt)
{
    (void)players;   /* one player: 'in' is in[0]. A game of more reads in[1], in[2]... */
    events_clear(&w->events);
    w->time       += dt;
    w->phase_time += dt;
    if (w->phase == PHASE_PLAYING) look_and_move(w, in, dt);
}

/* ---- Where the World is heard from (GAME_AUDIO_SCENE) ---------------------------- */

/* The occluder: a wall between the ears and a sound (its point lifted half a
 * metre off the floor) muffles it. 'user' is the World, only read. */
static float occlusion_cb(void *user, Vec3 ear, Vec3 at)
{
    const Vec3 to = vec3_add(at, vec3(0.0f, 0.5f, 0.0f));
    Trace3 t;
    world_trace(user, ear, to, vec3(0.0f, 0.0f, 0.0f), &t);
    return (t.start_solid || t.fraction < 0.999f) ? 1.0f : 0.0f;
}

bool starter_audio_scene(const World *w, AudioScene *out)
{
    const Basis3 b = basis3_from_yaw_pitch_roll(world_yaw(w, 1.0f), world_pitch(w, 1.0f), 0.0f);
    out->listener = (AudioListener){ .pos = world_eye(w, 1.0f), .forward = b.forward, .up = b.up };
    out->occluder = occlusion_cb;
    out->user = (void *)w;   /* the occluder only reads it; the cast drops 'const' for the callback's pointer */
    return true;             /* no reverb zones: a game adds its rooms' (audio/sound3d.h, AudioRoomZone) */
}

/* ---- The view between ticks ----------------------------------------------------- */

Vec3 world_eye(const World *w, float alpha)
{
    const PmoveBody *b = &w->player.body;
    const Vec3 feet = vec3_lerp(b->prev_pos, b->pos, alpha);
    return vec3_add(feet, vec3(0.0f, b->prev_eye + (b->eye - b->prev_eye) * alpha, 0.0f));
}

float world_yaw(const World *w, float alpha)
{
    const PmoveBody *b = &w->player.body;
    return b->prev_yaw + angle_delta(b->prev_yaw, b->yaw) * alpha;   /* the short way round the circle */
}

float world_pitch(const World *w, float alpha)
{
    const PmoveBody *b = &w->player.body;
    return b->prev_pitch + (b->pitch - b->prev_pitch) * alpha;
}

/* ---- The engine's other questions ----------------------------------------------- */

bool world_hiscore_counts(const World *w)
{
    return !w->cheated && !w->demo && w->speed_percent >= 100;
}

void world_set_speed(World *w, int percent)
{
    w->speed_percent = run_speed_percent(w->speed_percent, percent);   /* once slowed, the run stays marked */
}

float world_music_intensity(const World *w)
{
    (void)w;   /* "(void)x": unused on purpose */
    return 0.5f;
}

void world_apply_autofire(const World *w, Input *in)
{
    if (w->phase == PHASE_GAME_OVER) return;   /* there FIRE means "play again": never pressed for you */
    input_autofire(in, ACTION_FIRE, false);
}

/* ---- Dev cheats ----------------------------------------------------------------- */

void world_cheat_set_immortal(World *w, bool on)
{
    run_cheat_switch(&w->cheat_immortal, &w->cheated, on);   /* switching it off doesn't un-cheat the run */
}

int world_cheat_skip_wave(World *w)
{
    w->cheated = true;
    return w->wave;   /* the wave it is at now (app_skip_to_wave) */
}

void world_cheat_clear_wave(World *w)
{
    w->cheated = true;
}
