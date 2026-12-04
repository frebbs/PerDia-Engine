/* =============================================================================
 * render/parallax.h: far hills that move slower than the world
 *
 * A side-view world feels deep when things far away slide past more slowly
 * than things near: PARALLAX. A ParallaxRidge is one such layer: a line of
 * hills or peaks across the whole screen, filled below, whose shape is a
 * PURE FUNCTION of a seed and of where the camera is. Nothing is stored and
 * nothing is generated ahead: the same camera place always gives the same
 * hills, however far the world has scrolled, forwards or back.
 *
 * A game draws a few of them, the farthest first (slow, pale, tall), in
 * SCREEN coordinates, before its world: after the sky, before
 * camera_begin (render/camera.h).
 *
 * parallax_hash01 is the repeatable "random" number the hills are made
 * from. A game can use it the same way to scatter looks-only things over a
 * world (trees, grass, rocks): give each a slot number and ask. It is
 * core/hash.h's hash_01 under its older name: the same number for the same
 * pair.
 *
 * Used by arena (its far hills, arena/game/scenery.c). The pattern: a params
 * struct the game fills (usually a static const table, copied to fill in a
 * screen-dependent field), and pure draw functions of it; no state, nothing
 * to free. parallax_ridge_default gives one of arena's layers to start
 * from; a layer written as a designated initialiser instead must set every
 * field but 'step' (the ones left out are 0).
 *
 * Example (from arena/game/scenery.c):
 *     static const ParallaxRidge RIDGES[] = {
 *         { .seed = 11, .factor = 0.05f, .base_y = 840.0f, .height = 420.0f, .wavelength = 520.0f,
 *           .jagged = 0.95f, .fill = { 0.06f, 0.03f, 0.13f, 1.0f }, .line = { 0.65f, 0.4f, 1.0f, 0.55f },
 *           .line_width = 2.5f },
 *     };
 *     ParallaxRidge ridge = RIDGES[0];   // a copy: the table is const
 *     ridge.bottom = (float)GAME_HEIGHT;
 *     parallax_ridge_draw(r, &ridge, camera_x);
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>
#include "render/renderer.h"

/* One layer of hills: plain values, filled by the game (from
 * parallax_ridge_default, or every field but 'step' itself). */
typedef struct ParallaxRidge {
    Uint32 seed;         /* which hills: another seed, another skyline */
    float  factor;       /* how much of the camera's movement it follows: 0 stands still (the sky), 1 moves with the world */
    float  base_y;       /* screen y of the lowest a crest can be */
    float  height;       /* how far above base_y the tallest crest can reach, units */
    float  wavelength;   /* units from one big hill to the next */
    float  jagged;       /* 0: rounded hills .. 1: sharp peaks */
    Color  fill;         /* the colour under the crest */
    Color  line;         /* the line along the crest (alpha 0: none) */
    float  line_width;   /* the crest line's width, units */
    float  bottom;       /* the fill reaches down to this screen y */
    float  step;         /* units between two points of the crest (0: 16). Smaller is smoother and costs more vertices */
} ParallaxRidge;

/* Arena's middle layer of hills (its game/scenery.c), returned by value:
 * seed 23, following 0.14 of the camera, crests from y = 900 up to 270
 * above it, 400 apart, half rounded and half sharp (jagged 0.5), a deep
 * blue fill with a blue line 2.5 wide along the crest, filled down to
 * y = 1080 (the bottom of the screen), the default step. A game makes its
 * other layers by changing a few fields of a copy:
 *     ParallaxRidge far = parallax_ridge_default();
 *     far.seed = 11;
 *     far.factor = 0.05f;
 *     far.base_y = 840.0f; */
ParallaxRidge parallax_ridge_default(void);

/* A repeatable number in 0 .. just under 1 for the pair (a, b): the same
 * pair always gives the same number, and neighbouring pairs unrelated ones. */
float parallax_hash01(Uint32 a, Uint32 b);

/* 'p' is borrowed (only read). How high the crest stands at 'x' along the layer (the layer's own
 * coordinate: screen x + camera x * factor), from 0 (at base_y) to 1 (the
 * full height). */
float parallax_ridge_at(const ParallaxRidge *p, float x);

/* Draws the layer across the screen for a camera at world x 'camera_x'
 * ('r' and 'p' borrowed for the call; 'p' only read):
 * the fill, then the line. 9 vertices a step with no line, 15 with one
 * (about 1800 for the whole screen at the default step). */
void parallax_ridge_draw(Renderer *r, const ParallaxRidge *p, float camera_x);
