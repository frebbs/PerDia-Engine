/* =============================================================================
 * game/backdrop.h: what moves behind the menus
 *
 * The engine's menu screens call both functions every frame. Here: a dark
 * gradient, a faint still grid and a slow faint band, a pure function of
 * the clock, so it needs no state and the rules never see it.
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>
#include "render/renderer.h"
#include "render/art.h"

/* The backdrop for menu tick 'tick' (60 a second), 'alpha' (0..1) towards
 * the next, 'strength' (0..1) bright. 'art' and 'lights' are not used here. */
void backdrop_draw(Renderer *r, const Art *art, Uint64 tick, float alpha, float strength, const Color *lights);

/* The title screens' own picture under the backdrop: none here. */
void backdrop_draw_title(Renderer *r, const Art *art, Uint64 tick, float alpha);
