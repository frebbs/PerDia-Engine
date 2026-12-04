/* =============================================================================
 * game/backdrop.h: moving lights behind the menus and the field
 *
 * Drawn in code: rising motes, wandering and blinking fireflies and streams
 * of falling spores. Everything is a pure function of the clock, so it
 * needs no state, can't drift out of sync, draws the same at any frame
 * rate, and the rules never see it. The engine's menu screens call both
 * functions; what they draw is the game's choice.
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>
#include "render/renderer.h"
#include "render/art.h"

/* Draws the lights for menu tick 'tick' (60 per second), interpolated by
 * 'alpha' (0..1) towards the next tick, at 'strength' (0..1: the play field
 * uses a dimmer backdrop than the title). 'art' may be NULL: no motes then.
 * 'lights' is three colours for the motes, or NULL for the backdrop's own. */
void backdrop_draw(Renderer *r, const Art *art, Uint64 tick, float alpha, float strength, const Color *lights);

/* The title screens' own backdrop under the lights (a game may draw a painting or a loop here; the sample draws nothing). */
void backdrop_draw_title(Renderer *r, const Art *art, Uint64 tick, float alpha);
