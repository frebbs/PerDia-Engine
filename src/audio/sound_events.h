/* =============================================================================
 * audio/sound_events.h: turns game events into sounds (an event-bus LISTENER)
 *
 * Before M6, the game rules recorded "play this sound" requests themselves.
 * Now they only emit events, and this module decides what each event
 * SOUNDS like. Changing a sound, or making an event silent, never touches
 * gameplay code.
 *
 * The table: the engine's own events (a shot, the player hit, a wave
 * starting or cleared, a combo rising, an extra life) plus the game's,
 * one line each in its game/sounds.def; a game may also name a
 * GAME_SOUND_FOR_EVENT hook (game/game_info.h) to pick another sound or
 * volume by the event's value, or silence. Pure functions over a const
 * table: no state. The App subscribes the listener once, with its Audio.
 *
 * Example (from halls/game/sounds.def and core/app.c):
 *     GAME_EVENT_SOUND(WALKER_DOWN, ENEMY_EXPLODE, 0.8f)   // EVT_WALKER_DOWN plays SFX_ENEMY_EXPLODE
 *     event_bus_subscribe(&app->bus, sound_events_listener, &app->audio);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/events.h"
#include "audio/sfx.h"

/* The sound for event 'e' (only read), if it has one: writes the sound,
 * its volume (0..1) and its stereo pan (-1 left .. +1 right: from
 * e->screen_x across GAME_WIDTH for an event on the screen, 0 for one
 * nowhere or at a world point, which the mixer pans itself) to the three
 * out-pointers and returns true. False for
 * a silent event, or a combo that broke (value 1 or less), with the outputs
 * still written: sound 0, volume 0, pan 0 (silence, whatever reads them).
 * Pure (no audio device needed), so the tests check it. */
bool sound_for_event(const GameEvent *e, SfxId *id, float *volume, float *pan);

/* The listener to subscribe to the event bus: plays sound_for_event's
 * answer, with audio_play_at at the event's point for one placed in the
 * world (EVENT_PLACE_WORLD: audio/audio3d.h), else with audio_play. 'ctx' must be an Audio * (borrowed: it must
 * outlive the subscription); 'e' is only read. */
void sound_events_listener(void *ctx, const GameEvent *e);
