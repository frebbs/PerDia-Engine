/* =============================================================================
 * game/world.h: one play session of PERDIA HALLS (all the state of a game in
 * progress)
 *
 * A short first-person walk: through an ENTRY HALL and a STORE ROOM to a
 * COURTYARD under the sky, past a door locked with a red key that lies in
 * the store's side alcove, among walkers who give chase, explosive barrels,
 * health and ammo. Reaching the EXIT pad in the courtyard clears the level
 * (the next wave is the same halls again, with points carried over).
 *
 * It is the engine's example of the 3D WORLD TOOLSET, and nearly all of it is
 * the engine's: the player moves by physics/pmove3d.h through the level's
 * brushes (physics/brush3d.h), the doors (systems/doors3d.h) and the
 * barrels (systems/hazards3d.h); the pickups and the key are a
 * systems/pickups3d.h pool; the walkers are systems/walker3d.h's, finding
 * their way on a systems/nav3d.h map; everything is drawn by
 * render3d/props3d.h into the lit pass of render3d/depth3d.h. The game's own
 * part is the level (game/level.c), the gun, the score and the HUD.
 *
 * THE CONTRACT WITH THE ENGINE is the sample game's (the fields marked "engine"
 * and the world_* functions). The World is plain data plus the rules that
 * change it: it never draws or plays a sound, so the tests run it headless
 * (same seed + same inputs = same game). It is big (the walking map is
 * about 4 MB): the App and the tests keep it in static memory.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/difficulty.h"
#include "core/events.h"
#include "core/game_mode.h"
#include "systems/scores.h"   /* ScoreEntry: the run's entry for the tables */
#include "core/rng.h"
#include "input/input.h"
#include "physics/pmove3d.h"
#include "render/art.h"
#include "render/renderer.h"
#include "render/shake.h"
#include "render3d/math3d.h"
#include "systems/doors3d.h"
#include "systems/hazards3d.h"
#include "systems/nav3d.h"
#include "systems/pickups3d.h"
#include "systems/run.h"
#include "systems/walker3d.h"
#include "game/level.h"
#include "game/ship.h"

/* engine: the screens ask for PHASE_PLAYING and PHASE_GAME_OVER. */
typedef enum WorldPhase {
    PHASE_PLAYING,
    PHASE_WAVE_CLEAR,   /* the exit was reached: a breath before the halls again */
    PHASE_GAME_OVER,
} WorldPhase;

/* engine: everything needed to start a game. */
typedef struct GameSetup {
    GameMode   mode;
    Difficulty difficulty;
    Uint64     seed;
    bool       infinite_lives;
    bool       demo;
    int        speed_percent;
    ShipType   ship;            /* the engine chosen (game/ship.h) */
    bool       cheat_ship;
} GameSetup;

/* The pickups' kinds (systems/pickups3d.h's 'kind'). */
typedef enum PickupKind { PICKUP_HEALTH, PICKUP_AMMO, PICKUP_KEY } PickupKind;

/* The hit numbers of a trace (Trace3.hit): brushes, then doors, then barrels. */
enum { HIT_DOORS = LEVEL_MAX_BRUSHES, HIT_BARRELS = LEVEL_MAX_BRUSHES + DOORS3_MAX };

/* What the HUD says for a while. */
typedef enum HallsMessage { MSG_NONE, MSG_NEED_KEY, MSG_GOT_KEY, MSG_EXIT } HallsMessage;

enum { FLASH_MAX = 8 };

/* A blast's light and fireball for the drawing (kept by the rules: deterministic, never read by them). */
typedef struct BlastFlash {
    bool  active;
    Vec3  pos;
    float radius, age;
} BlastFlash;

typedef struct Player {
    PmoveBody body;          /* where, how it moves, where it looks (physics/pmove3d.h) */
    int       health, ammo;
    Keys3     keys;          /* the keys held (systems/doors3d.h) */
    float     fire_cooldown;
    bool      alive;
    float     dead_time;
    float     hurt_flash;    /* 0..1 after a hit (the HUD's red edge) */
    float     pickup_flash;
} Player;

typedef struct World {
    GameSetup  setup;           /* engine */
    GameMode   mode;            /* engine */
    Difficulty difficulty;      /* engine */
    ShipType   ship;            /* the score's entry (GAME_SCORE_RUN: world_score_run) */
    Uint64     seed;
    Rng        rng;

    WorldPhase phase;           /* engine */
    float      phase_time;      /* engine */
    float      time;

    int        wave;            /* how many times through the halls, from 1; the score's entry (GAME_SCORE_RUN, world_score_run) */
    int        score;           /* the score's entry (GAME_SCORE_RUN: world_score_run) */
    int        lives;           /* lives left */
    int        hi_score;        /* the table's best, shown in the HUD (GAME_SCORE_BEST: world_score_best) */
    int        next_extra_life;
    bool       wave_life_lost;
    int        wave_misses;
    int        kills;

    bool       cheated;         /* engine */
    bool       cheat_infinite_lives;
    bool       cheat_immortal;  /* engine */
    bool       demo;            /* engine */
    int        speed_percent;   /* engine */
    float      shake_strength;  /* engine */
    Shake      shake;

    Player     player;
    Level      level;
    Doors3     doors;
    Pickups3   pickups;
    Hazards3   hazards;
    Walkers3   walkers;
    Nav3d      nav;             /* the walkers' map, built with the level */
    PmoveTuning move;           /* the bodies' numbers (pmove3_default_tuning, the engine's speed) */

    /* For the HUD and the drawing (written by the rules, never read by them). */
    HallsMessage message;
    float        message_age;
    Vec3         shot_from, shot_to;    /* the last shot's tracer */
    float        shot_age;
    BlastFlash   flashes[FLASH_MAX];
    int          next_flash;

    EventQueue events;          /* engine */
} World;

/* ---- engine ---------------------------------------------------------------------- */

void  world_start(World *w, const GameSetup *setup);
void  world_update(World *w, const Input *in, float dt);
void  world_draw(const World *w, Renderer *r, const Art *art, Uint64 ui_tick, float alpha);   /* world_draw.c */
/* The score, for the engine's GAME_SCORE_RUN and GAME_SCORE_BEST hooks
 * (named in game/game_info.h): world_hiscore_counts says whether this run
 * may enter the tables (no cheat, full speed, not the demo);
 * world_score_run fills the run's entry ('entry' is the caller's) and
 * answers the same; world_score_best is handed the table's best, for the HUD. */
bool  world_hiscore_counts(const World *w);
bool  world_score_run(const World *w, ScoreEntry *entry);
void  world_score_best(World *w, int best);
void  world_set_speed(World *w, int percent);
float world_music_intensity(const World *w);
void  world_apply_autofire(const World *w, Input *in);
void  world_cheat_set_infinite_lives(World *w, bool on);
void  world_cheat_set_immortal(World *w, bool on);
int   world_cheat_skip_wave(World *w);
void  world_cheat_clear_wave(World *w);

/* ---- the game's own ----------------------------------------------------------- */

/* Sweeps a box through everything solid: the brushes, the doors, the barrels. */
void world_trace(const World *w, Vec3 start, Vec3 end, Vec3 half, Trace3 *t);
/* True if nothing solid lies between a and b. */
bool world_open_line(const World *w, Vec3 a, Vec3 b);
/* The player's eye between the last tick and this ('alpha' 0..1), and the view. */
Vec3  world_eye(const World *w, float alpha);
float world_yaw(const World *w, float alpha);
float world_pitch(const World *w, float alpha);
/* The walkers' world (the trace, the bodies' numbers, the map, the line of sight). */
Walker3World world_walker_world(const World *w);
/* Puts the player standing at 'feet' looking along 'yaw' (the dev scenes and the tests). */
void world_place_player(World *w, Vec3 feet, float yaw);
/* Adds an event to this tick's queue (with the snapshot every event carries). */
void world_emit(World *w, EventType type, int value, Vec3 at);
