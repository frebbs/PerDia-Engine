/* =============================================================================
 * game/backdrop.c: lights drifting in the dark (see backdrop.h)
 *
 * The engine's drifting lights (render/backdrop_lights.h): rising motes,
 * wandering and blinking fireflies, and streams of falling spores, all
 * pure functions of the clock. This file gives them the game's look: the
 * engine's default counts and colours, with the numbers from the game's
 * tuning file (tune.backdrop_*, firefly_*, spore_*), read every frame so
 * a Debug build's F7 retunes them.
 * ============================================================================= */

#include "game/backdrop.h"

#include "core/tuning.h"
#include "render/backdrop_lights.h"

/* The style for this frame: a small struct returned BY VALUE (a copy), so
 * there is nothing to keep or free. */
static BackdropLights lights_style(void)
{
    BackdropLights s = backdrop_lights_default();
    s.mote_speed           = tune.backdrop_mote_speed;
    s.mote_sway            = tune.backdrop_mote_sway;
    s.mote_size            = tune.backdrop_mote_size;
    s.mote_alpha           = tune.backdrop_mote_alpha;
    s.margin               = tune.backdrop_mote_margin;
    s.firefly_size         = tune.firefly_size;
    s.firefly_alpha        = tune.firefly_alpha;
    s.firefly_wander       = tune.firefly_wander;
    s.firefly_wander_speed = tune.firefly_wander_speed;
    s.firefly_blink_rate   = tune.firefly_blink_rate;
    s.spore_fall_speed     = tune.spore_fall_speed;
    s.spore_stream_width   = tune.spore_stream_width;
    s.spore_size           = tune.spore_size;
    s.spore_alpha          = tune.spore_alpha;
    return s;
}

void backdrop_draw_title(Renderer *r, const Art *art, Uint64 tick, float alpha)
{
    /* The sample game has no title painting or loop: nothing to draw under the lights.
     * (A game with one draws it here, for example a video loop over a painting.) */
    (void)r; (void)art; (void)tick; (void)alpha;
}

void backdrop_draw(Renderer *r, const Art *art, Uint64 tick, float alpha, float strength, const Color *lights)
{
    const BackdropLights style = lights_style();
    backdrop_lights_draw(r, art, tick, alpha, strength, lights, &style);
}
