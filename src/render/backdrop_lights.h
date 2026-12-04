/* =============================================================================
 * render/backdrop_lights.h: lights drifting in the dark behind the menus
 *
 * The menu backdrop the example games share: three kinds of light, all
 * PURE FUNCTIONS OF THE CLOCK, so there is no state to keep, nothing
 * drifts out of step, and it draws the same at any frame rate.
 *   - MOTES:     rise slowly and twinkle.
 *   - FIREFLIES: wander round a home spot on slow loops and BLINK: dark
 *                most of the time, then a short bright flash.
 *   - SPORES:    fall in a few slow streams that sway across the screen,
 *                each spore swirling round its stream's centre line.
 * Each light's place, speed and colour come from hash_01 (core/hash.h) of
 * its number, so it keeps its own lane without anything being stored.
 *
 * A BackdropLights style holds the counts, the colours and the numbers.
 * The numbers are a game's tuning (it fills them from its tune.* each
 * frame, so F7 retunes them); backdrop_lights_default gives the example
 * games' look to start from. A game's backdrop_draw (game/backdrop.h)
 * calls backdrop_lights_draw; a game with a fourth kind of light of its
 * own calls the three parts and draws its own between them.
 *
 * Drawn in SCREEN units (1920 x 1080), with the art's round dot
 * (art_dot). Nothing here allocates; the style is only read.
 *
 * The pattern: a params struct with an engine default from
 * backdrop_lights_default(), filled in by the caller and passed by const
 * pointer; the drawing functions are pure functions of the clock and the
 * style. Used by sample, arena, rooms and halls (their game/backdrop.c).
 *
 * Example (from arena/game/backdrop.c):
 *     BackdropLights s = backdrop_lights_default();
 *     s.mote_speed         = tune.backdrop_mote_speed;
 *     s.firefly_blink_rate = tune.firefly_blink_rate;
 *     s.spore_fall_speed   = tune.spore_fall_speed;
 *     ...
 *     backdrop_lights_draw(r, art, tick, alpha, strength, lights, &s);
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>
#include "render/art.h"
#include "render/renderer.h"

/* The most of each kind a style may ask for (the loops clamp to these). */
enum { BACKDROP_LIGHTS_MAX = 512, BACKDROP_LIGHT_COLORS_MAX = 8 };

/* A style: how many lights of each kind and how they look and move. A
 * plain value (no pointers): copy it, return it, keep it anywhere. */
typedef struct BackdropLights {
    /* How many of each (0: none of that kind). */
    int   motes;
    int   fireflies;
    int   spore_streams;
    int   spores_per_stream;
    /* Colours: the motes take turns through theirs, so do the fireflies. */
    Color mote_colors[BACKDROP_LIGHT_COLORS_MAX];
    int   mote_color_count;       /* 1 .. BACKDROP_LIGHT_COLORS_MAX */
    Color firefly_colors[BACKDROP_LIGHT_COLORS_MAX];
    int   firefly_color_count;
    Color spore_color;
    /* Motes. */
    float mote_speed;             /* units a second, upwards (each mote 0.4 .. 1.4 times it) */
    float mote_sway;              /* how far a mote sways sideways, units */
    float mote_size;
    float mote_alpha;
    float margin;                 /* how far above and below the screen motes and spores wrap round */
    /* Fireflies. */
    float firefly_size;
    float firefly_alpha;
    float firefly_wander;         /* how far a firefly strays from its home spot, units */
    float firefly_wander_speed;
    float firefly_blink_rate;     /* blinks a second (each firefly 0.6 .. 1.4 times it) */
    /* Spores. */
    float spore_fall_speed;
    float spore_stream_width;
    float spore_size;
    float spore_alpha;
} BackdropLights;

/* The example games' look: 90 motes in cyan, magenta and pale violet, 26
 * lime and amber fireflies, 4 streams of 14 pale pink spores, and the
 * numbers the examples ship with in their tuning files. */
BackdropLights backdrop_lights_default(void);

/* The clock the lights run on: seconds at menu tick 'tick' (60 a second),
 * 'alpha' (0..1) of the way to the next, so they glide smoothly on a fast
 * monitor instead of stepping at 60 Hz. */
float backdrop_lights_time(Uint64 tick, float alpha);

/* Everything, the way game/backdrop.h's backdrop_draw is called: the
 * motes, then the spores, then the fireflies, at 'strength' (0..1; the
 * play field uses a dimmer backdrop than the title). 'lights' is the
 * motes' colours in place of the style's (mote_color_count of them, as
 * the engine hands them to backdrop_draw), or NULL. Nothing is drawn when
 * 'art' has no dot or 'strength' is 0 or less. */
void backdrop_lights_draw(Renderer *r, const Art *art, Uint64 tick, float alpha, float strength,
                          const Color *lights, const BackdropLights *style);

/* The three parts, at time 't' (backdrop_lights_time) with the dot
 * texture 'dot' (not NULL). 'colors' as 'lights' above. */
void backdrop_lights_motes(Renderer *r, const Texture *dot, float t, float strength, const Color *colors,
                           const BackdropLights *style);
void backdrop_lights_spores(Renderer *r, const Texture *dot, float t, float strength, const BackdropLights *style);
void backdrop_lights_fireflies(Renderer *r, const Texture *dot, float t, float strength, const BackdropLights *style);
