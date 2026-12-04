/* =============================================================================
 * render3d/sky3d.h: stars all round a 3D view, and dust streaming past
 *
 * The stars are so far away that they move only as the camera TURNS: each
 * frame each star's place is worked out from the eye (the eye + its
 * direction x a great distance), so flying never brings one nearer.
 * Nothing is stored: a star's direction, brightness and twinkle come from
 * a hash of its number (core/hash.h's hash_01), spread
 * evenly over the whole sphere (sky3_sphere_point), so the sky is the same
 * every frame and costs no memory.
 *
 * The DUST is the same idea in a grid of boxes round the eye: one mote per
 * box, where the box's hash puts it, fading out towards the edge of the
 * reach and drawn as a short streak along the camera's velocity. It stays
 * put while the camera flies through it, so it shows how fast and which way
 * the camera goes, which a sky of far stars cannot.
 *
 * Both draw through a camera that can roll (View3R, render3d/orient3d.h).
 * The game keeps what else is far away (planets, a sun, rings). Moved here
 * from the orbit example, which uses it (game/sky.c).
 *
 * The pattern: a small look struct from *_default, filled by the caller and
 * read (borrowed) by a draw function that keeps nothing: no state, no
 * allocation. They draw through the 2D batch (renderer_rect, renderer_line),
 * so they suit a game projecting 3D itself (orbit/), not the Depth3 pass.
 *
 * Example (from orbit/game/sky.c):
 *     const Sky3Stars stars = sky3_stars_default(tune.sky_distance);
 *     sky3_draw_stars(r, v, &stars, strength, time);
 *     // ... the planet and the sun, the world ...
 *     const Sky3Dust dust = sky3_dust_default(tune.dust_box, tune.dust_streak);
 *     sky3_draw_dust(r, v, &dust, vel);
 * ============================================================================= */
#pragma once

#include "render/renderer.h"
#include "render3d/orient3d.h"

/* A direction (length 1) from two numbers 0..1, spread evenly over the
 * sphere: 'a' picks the height (evenly in y, which by Archimedes' hat-box
 * rule is even over the surface), 'b' the way round. */
Vec3 sky3_sphere_point(float a, float b);

/* How the stars look: a value the caller fills (sky3_stars_default) and
 * passes by pointer; nothing in it is kept between frames. */
typedef struct Sky3Stars {
    int   count;        /* how many                                         */
    float distance;     /* how far off they are drawn (inside the far plane) */
    Color colors[3];    /* star i has colors[i % 3]                         */
    float glow_above;   /* stars brighter than this (0..1) also get a glow  */
} Sky3Stars;

/* The orbit example's stars: 520 of them, three colours, the brightest 7 % glowing. */
Sky3Stars sky3_stars_default(float distance);

/* The stars, 'strength' (0..1) bright, twinkling with 'time' (seconds), as
 * squares into 'r' (the brightest with a glow), through the camera 'v'.
 * 'v' and 'stars' are read only (borrowed for the call). */
void sky3_draw_stars(Renderer *r, const View3R *v, const Sky3Stars *stars, float strength, float time);

/* How the dust looks: a value the caller fills (sky3_dust_default). */
typedef struct Sky3Dust {
    float box;      /* a box's side: one mote per box                          */
    int   reach;    /* boxes each way round the eye (the grid is 2 reach + 1 across) */
    float streak;   /* a mote's streak: the velocity x this (seconds)           */
    float width;    /* line width                                               */
    float bright;   /* the nearest mote's brightness                            */
    Color color;
} Sky3Dust;

/* The orbit example's dust: 'box' metres a box, 3 boxes each way, a streak
 * of the velocity x 'streak' seconds, faint blue-grey lines. */
Sky3Dust sky3_dust_default(float box, float streak);

/* The dust round the eye, streaked along 'vel' (the camera's velocity), as
 * lines into 'r'; each mote fades out towards the reach. Nothing if the box
 * or the reach is 0 or less. 'v' and 'dust' are read only (borrowed). */
void sky3_draw_dust(Renderer *r, const View3R *v, const Sky3Dust *dust, Vec3 vel);
