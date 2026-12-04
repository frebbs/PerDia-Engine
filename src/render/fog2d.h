/* =============================================================================
 * render/fog2d.h: darkness over a flat world, with lights that cut holes in it
 *
 * A dark room, a lantern, a maze in fog: the world is drawn as usual, then
 * a see-through black is laid over it, clear round each light and solid far
 * from every one. Two things make that:
 *
 *   fog2d_light   how lit a point is, 0..1: 1 within a light's CLEAR
 *                 radius, falling smoothly (smoothstepf: no visible edge
 *                 where the fall starts) to the fog's FLOOR at its SIGHT
 *                 radius and beyond. Where lights overlap the brightest
 *                 wins (the max, not the sum: two lamps side by side do not
 *                 make a hot spot). A game multiplies the colour of a thing
 *                 that glows by its own (fog2d_fade) and so dims it with
 *                 distance.
 *   fog2d_draw_darkness  the overlay: a grid of renderer_rect_gradient
 *                 quads over the view, each corner the fog's colour with an
 *                 opacity of 1 - fog2d_light there; the GPU blends between
 *                 the corners, so the darkness is smooth. One grid for all
 *                 the lights, so overlapping lights are drawn right (no
 *                 double darkening, no seams), and it costs the same however
 *                 many lights there are. A cell whose corners and middle
 *                 differ a lot (a hole's edge) is split into four, while the
 *                 vertex budget lets it; a cell that is all clear is not
 *                 drawn at all.
 *
 * The usual order of a frame (inside camera_begin / camera_end, all in WORLD
 * units, so it follows any zoom of render/camera.h):
 *     1. the world that is lit only by the lights (floors, walls),
 *     2. fog2d_draw_darkness over the camera's view,
 *     3. the things that shine by themselves (eyes, lamps, signs), each
 *        dimmed by fog2d_light (drawn under the darkness they would be
 *        dimmed twice),
 *     4. the player, and the HUD after camera_end.
 *
 * Grid cells keep their place in the WORLD (their corners are on whole
 * multiples of the cell size), so the darkness does not swim as the camera
 * moves. The view is widened by one cell each way, as the camera moves
 * between ticks. A view too big for the budget (a camera zoomed far out)
 * gets bigger cells: the overlay never draws more than
 * 'max_vertices' vertices. A light whose SIGHT minus CLEAR is smaller
 * than about two cells is drawn coarsely; make the cells smaller or the
 * fall longer.
 *
 * Ownership: a Fog2d is a few numbers the game fills (fog2d_default, then
 * change what it wants), and the lights are the game's own array, only read
 * during a call. Nothing is allocated; the functions keep no state.
 *
 * Example (from labs/game/lab_fog2d.c):
 *     Fog2d fog = fog2d_default();
 *     fog.floor = FLOOR_LIGHT;
 *     fog.cell = FOG_CELL;
 *     Fog2dLight lights[LAB_FOG2D_LAMPS + 1];
 *     const int count = gather_lights(s, alpha, lights);
 *     camera_begin(&s->camera, r, alpha, vec2(0.0f, 0.0f));
 *     Vec2 view_min, view_max;
 *     camera_view(&s->camera, &view_min, &view_max);
 *     draw_room(r, view_min, view_max);
 *     fog2d_draw_darkness(r, &fog, lights, count, view_min, view_max);
 *     draw_shapes(r, &fog, lights, count, time);   // each colour through fog2d_fade(c, fog2d_light(...))
 *     draw_lights(r, lights, count);
 *     camera_end(r);
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>
#include "core/math.h"
#include "render/renderer.h"

/* One light: where it is and how far it reaches, in world units. */
typedef struct Fog2dLight {
    Vec2  pos;        /* its middle */
    float clear;      /* nearer than this, fully lit */
    float sight;      /* farther than this, it gives no light (at least clear + 1) */
    float strength;   /* its brightest, 0..1 (1: a steady light; lower it to flicker or fade) */
} Fog2dLight;

/* The fog: what is left where no light reaches, and how the darkness is drawn. */
typedef struct Fog2d {
    float  floor;          /* the light where no lamp reaches, 0..1 (0: black; 0.15: shapes are just seen) */
    Color  dark;           /* the darkness's colour (rgb; its alpha is ignored): black, or a deep blue */
    float  cell;           /* the side of the grid's cells, world units (smaller: smoother, more to draw) */
    float  split;          /* a cell whose lights differ by more than this (0..1) is split into four */
    Uint32 max_vertices;   /* the most vertices the overlay may add to the batch (at least FOG2D_MIN_VERTICES) */
} Fog2d;

/* The limits of the grid's search (fog2d_draw_darkness). */
enum {
    FOG2D_MIN_VERTICES  = 96,    /* the smallest budget that draws: the coarsest grid is 4 x 4 cells of 6 vertices */
    FOG2D_MAX_DOUBLINGS = 128,   /* how often the cells may double to fit the budget before the overlay gives up */
};

/* A black fog with no floor, 64-unit cells split at a difference of 0.2,
 * and a budget of 12000 vertices (a fifth of the batch). */
Fog2d fog2d_default(void);

/* The light a single lamp gives at 'p': strength within its clear radius,
 * falling smoothly to 0 at its sight radius. */
float fog2d_light_one(const Fog2dLight *light, Vec2 p);

/* How lit the point 'p' (world units) is, 0..1: the brightest of the
 * 'count' lights there, and never below fog->floor. 'lights' may be NULL
 * when count is 0 (then it is the floor). */
float fog2d_light(const Fog2d *fog, const Fog2dLight *lights, int count, Vec2 p);

/* 'c' dimmed by the light 'k' (0..1): colour AND opacity, so a dark fill
 * fades into the background instead of turning into a black hole. */
Color fog2d_fade(Color c, float k);

/* Draws the darkness over the view from 'view_min' to 'view_max' (world
 * units, as camera_view gives them; in screen units without a camera),
 * with holes round the lights. Returns the number of quads drawn (0 when
 * everything in view is fully lit). Never adds more than fog->max_vertices
 * vertices; a shape that does not fit the batch is dropped by the renderer
 * as usual (renderer_stats). Draws nothing and returns 0 when
 * fog->max_vertices is under FOG2D_MIN_VERTICES, when the view is given
 * inside out (view_max left of or above view_min), or when a corner of the
 * view is not a number or 1e30 units or more from the origin. */
int fog2d_draw_darkness(Renderer *r, const Fog2d *fog, const Fog2dLight *lights, int count,
                        Vec2 view_min, Vec2 view_max);
