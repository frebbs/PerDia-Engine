/* =============================================================================
 * game/world.h: the labs' World: which lab is open, its state, the list
 *
 * PerDia Labs is one program of many small labs (game/lab.h), one per engine
 * feature. The World holds the open lab (its id and its state, an arena the
 * size of the biggest lab's), the lab list shown over it (open or shut, and
 * its cursor), the group NEXT LAB and PREVIOUS LAB stay in, and the clocks. It moves between labs (NEXT LAB, PREVIOUS
 * LAB, a pick from the list), each time starting the lab afresh from a
 * seed, and otherwise hands every tick to the open lab.
 *
 * The World is plain data plus the rules that change it (world.c). It
 * never draws, plays a sound or reads the clock, so the tests run it
 * headless and repeatably. Drawing (scene_draw.c) only reads it.
 *
 * THE CONTRACT WITH THE ENGINE (ARCHITECTURE.md): the functions under
 * "engine:" below, and the fields marked "engine". The labs are no game:
 * the phase stays PHASE_PLAYING; they keep no score (no GAME_SCORE_RUN hook,
 * so no high-score tables) and have no waves.
 *
 * Ownership: the World holds no pointer it owns; it may be copied,
 * restarted with world_start or dropped without any clean-up. It is big
 * (the biggest lab's state, the event queue), so the App and the tests
 * keep it in static memory, never on the stack.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/difficulty.h"
#include "core/events.h"
#include "core/game_mode.h"
#include "core/rng.h"
#include "input/input.h"
#include "render/art.h"
#include "render/renderer.h"
#include "game/lab.h"
#include "game/ship.h"
#include "states/play_back.h"   /* GameBack: world_wants_back's answer */

/* engine: the screens ask for PHASE_PLAYING (play time counts) and
 * PHASE_GAME_OVER (the score tables); the labs never end. */
typedef enum WorldPhase {
    PHASE_PLAYING,
    PHASE_GAME_OVER,
} WorldPhase;

/* engine: everything needed to start, filled in by the App (or a test). */
typedef struct GameSetup {
    GameMode   mode;
    Difficulty difficulty;
    Uint64     seed;            /* every lab starts from a seed made from this one */
    bool       infinite_lives;  /* dev cheat: marks the run cheated */
    bool       demo;            /* attract mode: the bot moves on from lab to lab */
    int        speed_percent;   /* the game speed setting (100 / 85 / 70); 0 = 100 */
    ShipType   ship;            /* the craft chosen on the launch screen */
    bool       cheat_ship;
} GameSetup;

typedef struct World {
    GameSetup  setup;           /* engine: how this run was started */
    GameMode   mode;            /* engine */
    Difficulty difficulty;      /* engine */
    Uint64     seed;

    WorldPhase phase;           /* engine: always PHASE_PLAYING */
    float      phase_time;      /* engine: seconds since the start */
    float      time;            /* seconds since the start */

    bool       cheated;         /* engine */
    bool       cheat_immortal;  /* engine */
    bool       demo;            /* engine */
    int        speed_percent;   /* engine */
    float      shake_strength;  /* engine: 0..1 from the accessibility settings */

    LabId      lab;             /* the open lab */
    LabState   lab_state;       /* its state: the arena the open lab's own struct lives in (game/lab.h) */
    Rng        lab_rng;         /* its randomness, seeded when it starts */
    float      lab_time;        /* seconds since it started */
    bool       lab_pinned;      /* Debug PERDIA_LAB: the demo stays on this lab */
    int        lab_group;       /* the group NEXT LAB and PREVIOUS LAB (and the demo) stay inside, or LAB_NONE for all (PERDIA_LAB=group:<g>, PERDIA_LAB_GROUP) */
    bool       lab_mouse_look;  /* the open lab wants the pointer captured (LabTick.mouse_look); false when a lab opens */
    LabEar     lab_ear;         /* where the open lab is heard from (LabTick.ear); zeroed when a lab opens */

    bool       list_open;       /* the lab list is shown over the lab (which waits) */
    int        list_cursor;     /* the row the cursor is on: a lab's row of the list (lab_list_row), never a heading */
    int        list_first;      /* the first list row shown (headings are rows too): the list's scroll. Moved by the keys and the wheel only (world_list_first_row) */
    float      list_prev_y;     /* last tick's menu up / down, so a held key steps once */

    EventQueue events;          /* engine: this tick's events; the App dispatches them */
} World;

/* ---- engine: the functions the engine calls ----------------------------- */

/* A fresh run on the first lab; emits EVT_GAME_STARTED. 'setup' is only
 * read (copied first): it may point at w->setup itself. */
void world_start(World *w, const GameSetup *setup);

/* One fixed tick (dt is GAME_TICK_DT): the list, the moves between labs,
 * or the open lab's own tick. The event queue is cleared first. 'in'
 * points at 'players' Inputs, one a player (core/players.h); the labs have
 * one player, so 'players' is 1 and 'in' is in[0]. */
void world_update(World *w, const Input *in, int players, float dt);

/* The open lab, the header strip naming it, and the list over both
 * (scene_draw.c). 'alpha' (0..1) is how far the frame is between ticks. */
void world_draw(const World *w, Renderer *r, const Art *art, Uint64 ui_tick, float alpha);

void  world_set_speed(World *w, int percent);
float world_music_intensity(const World *w);
void  world_apply_autofire(const World *w, Input *in);
void  world_cheat_set_infinite_lives(World *w, bool on);
void  world_cheat_set_immortal(World *w, bool on);
int   world_cheat_skip_wave(World *w);    /* F10: the next lab; 0: the labs have no waves */
void  world_cheat_clear_wave(World *w);   /* F6: the open lab afresh */

/* The GAME_WANTS_BACK hook (game/game_info.h, states/play_back.h): while
 * the list is open BACK shuts it, so the World takes BACK; a lab with a
 * screen of its own answers for itself (WANTS BACK); otherwise BACK
 * pauses. Only reads the World. */
GameBack world_wants_back(const World *w);

/* ---- the labs' own, shared by their files -------------------------------- */

/* Opens lab 'id' afresh (its seed made from the World's seed and the id, so
 * a lab always starts the same way) and shuts the list; emits EVT_LAB_CHANGED. */
void world_open_lab(World *w, LabId id);

/* Keeps NEXT LAB, PREVIOUS LAB and the demo inside group 'group' (a number
 * from lab_group_find) and opens its first lab. A group that does not exist
 * or has no labs changes nothing. */
void world_pin_group(World *w, int group);

/* The group the attract demo is limited to: the one PERDIA_LAB_GROUP names
 * (game/dev.c), or LAB_NONE for all the labs. */
int labs_demo_group(void);

/* The first row the list shows (the drawing and the pointer's row agree
 * through this). It is a number of the World's own, not worked out from the
 * cursor: the keys and the wheel move it, just far enough to keep the
 * cursor in view, and the pointer never does, so the row under a resting
 * pointer stays the same lab from one tick to the next. Only reads '*w'. */
int world_list_first_row(const World *w);
