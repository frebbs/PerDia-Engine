/* =============================================================================
 * game/lab_tick.h: what a lab's update is handed each tick
 *
 * A lab is a small world of its own that shows ONE engine feature. Its
 * update is a pure function of its state and a LabTick: the input, the
 * fixed step, its clock, a queue to emit events into (the engine turns them
 * into sounds) and a generator of random numbers. Nothing else: no SDL
 * clock, no window, no environment variables, so the tests run every lab
 * headless and twice over to check it repeats (tests/test_labs.c).
 *
 * This header is apart from game/lab.h because game/lab.h (the table) names
 * the LabTick in the function types of a LabDef, and a lab's header may need
 * it without the table.
 *
 * Ownership: every pointer in a LabTick is BORROWED for the length of one
 * call of lab_update. A lab reads 'in', pushes into 'events' and draws
 * numbers from 'rng', and never keeps any of the pointers. A lab that wants
 * the pointer captured for mouse-look (the engine's GAME_MOUSE_LOOK_ON
 * hook, labs_mouse_look in game/world.c) writes through 'mouse_look'; one
 * that is heard from a place in its world (the engine's GAME_AUDIO_SCENE
 * hook, labs_audio_scene in game/world.c) fills '*ear'.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "audio/sound3d.h"   /* AudioListener, AudioRoom */
#include "core/events.h"
#include "core/rng.h"
#include "input/input.h"

/* Where a lab's world is heard from this tick (the engine's GAME_AUDIO_SCENE
 * hook asks the World for it). Zeroed when a lab opens: no listener, and
 * sounds placed in the world play centred. */
typedef struct LabEar {
    bool          on;         /* the lab has a listener now */
    AudioListener listener;   /* the ears */
    AudioRoom     room;       /* the reverb there (a lab picks it from its zones: sound3_room_at) */
    /* Is a wall between the ears and 'at'? 0 open .. 1 blocked. NULL: nothing
     * blocks sound. Asked with the open lab's state (only read); a pointer to
     * a function of the lab's own file, so it lives for the whole run. */
    float (*occlusion)(const void *lab_state, Vec3 ear, Vec3 at);
} LabEar;

typedef struct LabTick {
    const Input *in;      /* this tick's controls: the generic actions (FIRE, ALT), the MOVE and LOOK axes, the mouse and wheel */
    float        dt;      /* seconds this tick lasts (GAME_TICK_DT) */
    float        time;    /* seconds since the lab started, before this tick */
    EventQueue  *events;  /* this tick's events: push with lab_emit */
    Rng         *rng;     /* the lab's randomness, seeded when it starts (the same seed: the same numbers) */
    bool        *mouse_look; /* a lab that captures the pointer sets *mouse_look every tick (false when it opens: free); may be NULL (the tests) */
    LabEar      *ear;     /* a lab heard from a place in its world fills it every tick; may be NULL (the tests) */
} LabTick;

/* Pushes an event of 'type' with 'value' into the tick's queue. 'x' is
 * where on the 1920-wide screen it happens (EVENT_PLACE_SCREEN: the sound
 * pans with it). The
 * snapshot fields every event carries (wave, lives, score) are filled with
 * the labs' fixed values; a lab is no game, so nothing it emits counts
 * towards a high score. */
void lab_emit(const LabTick *t, EventType type, int value, float x);

/* The same for an event at the world point 'at' (EVENT_PLACE_WORLD): the
 * engine pans and fades its sound from the lab's listener (LabEar). */
void lab_emit_at(const LabTick *t, EventType type, int value, Vec3 at);
