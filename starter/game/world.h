/* =============================================================================
 * game/world.h: one play session of this game (all the state of a game in
 * progress)
 *
 * A blank start: the player walks and jumps about one lit room (game/level.h)
 * seen from his own eyes. Nothing else happens yet; DESIGN.md says what will.
 * The player moves by the engine's physics/pmove3d.h (the Quake way) through
 * the level's brushes; the picture is the lit pass of render3d/depth3d.h
 * (game/world_draw.c). The example of a bigger game built the same way is
 * halls/ in the engine's folder.
 *
 * The World is plain data plus the rules that change it (world.c). It never
 * draws and never touches the window, so the tests run whole games headless,
 * fast and repeatably (same seed + same inputs = same game).
 *
 * THE CONTRACT WITH THE ENGINE. The engine's screens (src/states) and the
 * App (src/core/app.c) use only what is marked "engine" below. Everything else
 * is this game's own business. ARCHITECTURE.md has the whole contract.
 *
 * Ownership: the World holds no pointers it owns. Everything is embedded
 * (fixed-size fields, no malloc), so a World can be copied, reset with
 * world_start, or thrown away without any clean-up.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/difficulty.h"
#include "core/events.h"
#include "core/game_mode.h"
#include "core/rng.h"
#include "input/input.h"
#include "physics/pmove3d.h"
#include "render/art.h"
#include "render/renderer.h"
#include "render3d/math3d.h"
#include "game/level.h"
#include "game/ship.h"   /* ShipType: the engine's own one-craft default (src/defaults/game/ship.h) */

/* engine: the screens ask for PHASE_PLAYING (play time counts) and
 * PHASE_GAME_OVER (the score tables, "play again"). This game never ends
 * yet: it stays in PHASE_PLAYING. */
typedef enum WorldPhase {
    PHASE_PLAYING,
    PHASE_GAME_OVER,
} WorldPhase;

/* engine: everything needed to start a game. Filled in by the App (or a test). */
typedef struct GameSetup {
    GameMode   mode;
    Difficulty difficulty;
    Uint64     seed;            /* the same seed always plays the same game */
    bool       infinite_lives;  /* dev cheat: the run is marked cheated */
    bool       demo;            /* attract mode: nothing counts */
    int        speed_percent;   /* the game speed setting (100 / 85 / 70); 0 = 100 */
    ShipType   ship;            /* the craft chosen on the launch screen (none here) */
    bool       cheat_ship;      /* that craft is only open thanks to the dev cheat */
} GameSetup;

typedef struct Player {
    PmoveBody body;   /* where, how it moves, where it looks (physics/pmove3d.h) */
} Player;

typedef struct World {
    GameSetup  setup;           /* engine: how this game was started ("play again" reuses it) */
    GameMode   mode;            /* engine */
    Difficulty difficulty;      /* engine */
    Uint64     seed;
    Rng        rng;             /* the rules' randomness (seeded from 'seed') */

    WorldPhase phase;           /* engine */
    float      phase_time;      /* engine: seconds in the current phase */
    float      time;            /* seconds since the game started (for animation) */

    int        wave;            /* what the events say (core/events.h); there is one level */

    bool       cheated;         /* engine: a dev cheat was used: nothing counts */
    bool       cheat_immortal;  /* engine: nothing can hurt the player (dev cheat) */
    bool       demo;            /* engine */
    int        speed_percent;   /* engine: < 100: a slowed game (accessibility) */
    float      shake_strength;  /* engine: 0..1 from the settings (accessibility) */

    Player      player;
    Level       level;
    PmoveTuning move;           /* the body's numbers (pmove3_default_tuning, with this game's speed) */
    EventQueue  events;         /* engine: this tick's events; the App dispatches them */
} World;

/* ---- engine: the functions the engine calls -------------------------------- */

/* Starts a fresh game. Emits EVT_GAME_STARTED. 'setup' is only read (and
 * copied): it may even point at w->setup itself. */
void world_start(World *w, const GameSetup *setup);

/* One fixed tick (dt is always GAME_TICK_DT). The events queue is cleared
 * at the start of every update, so it holds only this tick's events. 'in'
 * points at 'players' Inputs, one for each player (in[0] is player 0's;
 * core/players.h): the same kind of value whoever played, a person, a
 * replay or the bot. The starter has one player (GAME_PLAYERS is not set),
 * so 'players' is 1 and only in[0] is read. */
void world_update(World *w, const Input *in, int players, float dt);

/* Draws the lit room and the HUD (world_draw.c). 'alpha' (0..1) interpolates
 * between the last two ticks. 'art' may be NULL (vector shapes only). */
void world_draw(const World *w, Renderer *r, const Art *art, Uint64 ui_tick, float alpha);

/* Whether this run may count (no cheat, full speed, not the demo). */
bool world_hiscore_counts(const World *w);

/* The accessibility game speed (100 / 85 / 70 %): below 100 marks the run. */
void world_set_speed(World *w, int percent);

/* How intense the adaptive music should be, 0 (calm) .. 1 (full). */
float world_music_intensity(const World *w);

/* Auto-fire (accessibility): holds FIRE in the given input copy. */
void world_apply_autofire(const World *w, Input *in);

/* Dev cheats (Debug builds bind keys to them; the tests call them directly).
 * Each marks the run cheated. With no waves yet, skipping or clearing one only marks it. */
void world_cheat_set_immortal(World *w, bool on);
int  world_cheat_skip_wave(World *w);
void world_cheat_clear_wave(World *w);

/* ---- the game's own ----------------------------------------------------------- */

/* Sweeps a box through everything solid (the level's brushes). */
void world_trace(const World *w, Vec3 start, Vec3 end, Vec3 half, Trace3 *t);
/* The player's eye between the last tick and this ('alpha' 0..1), and the view. */
Vec3  world_eye(const World *w, float alpha);
float world_yaw(const World *w, float alpha);
float world_pitch(const World *w, float alpha);
/* Puts the player standing at 'feet' looking along 'yaw' (the tests). */
void world_place_player(World *w, Vec3 feet, float yaw);
