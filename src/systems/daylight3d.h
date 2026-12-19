/* =============================================================================
 * systems/daylight3d.h: the light of an hour (systems/daylight.h) written
 * into the lit pass's scene
 *
 * A game that moves the sun by hand fills a Depth3Scene's sun, sky and
 * ambient fields every frame. day3_apply fills them from a DayLight in one
 * call, and changes ONLY the fields of the parts asked for ('what'), each
 * listed below; every other field (the eye, the fog's density, the clouds,
 * the shadows, the lights, the lens's mode) stays as the game set it. The
 * lit pass itself is not touched: the scene is the game's, as always.
 *
 *   DAY3_LIGHT     sun_dir (always the SUN's: under the horizon at night,
 *                  when its light is 0), sun, ambient (with the
 *                  moonlight), sky_up
 *   DAY3_SKY       sky_zenith, fog (the colour only: a planet's sky in the
 *                  lit pass fades into the fog colour at its horizon, so the
 *                  two are one, and far things take the horizon's colour)
 *   DAY3_MOON      the moon's disc as the scene's planet: planet_dir,
 *                  planet_radius (0 when there is no moon), planet_color.
 *                  The lit pass lights that disc from sun_dir, which draws
 *                  its phase. The look's rings (Depth3Look.ring_inner,
 *                  _outer) are drawn round any planet: a game showing a moon
 *                  sets ring_inner >= ring_outer in its look
 *   DAY3_EXPOSURE  lens.ev, only when the lens is MANUAL: the hour's
 *                  exposure hint. A metering lens (AUTO) is left alone: it
 *                  sets its own exposure from the picture
 *
 * NOT DRAWN: the planet's sky of the lit pass (DEPTH3_SKY_ATMOSPHERE) has
 * no stars; DayLight.stars says how much they would show, for a sky that
 * draws them.
 *
 * Ownership: reads a DayLight, writes into the caller's scene. Nothing kept.
 *
 * Example (from labs/game/lab_day.c):
 *     Depth3Scene scene;
 *     depth3_scene_default(&scene);
 *     ...
 *     scene.lens = (Depth3Lens){ .exposure = DEPTH3_EXPOSURE_MANUAL };
 *     day3_apply(light, &scene, DAY3_ALL);
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"
#include "systems/daylight.h"

/* The parts of a scene day3_apply writes (bits; see the file's comment). */
enum {
    DAY3_LIGHT    = 1,
    DAY3_SKY      = 2,
    DAY3_MOON     = 4,
    DAY3_EXPOSURE = 8,
    DAY3_ALL      = DAY3_LIGHT | DAY3_SKY | DAY3_MOON | DAY3_EXPOSURE,
};

/* Writes the parts 'what' (DAY3_ bits) of 'light' into '*scene' and
 * nothing else. */
void day3_apply(const DayLight *light, Depth3Scene *scene, unsigned what);
