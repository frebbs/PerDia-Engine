/* =============================================================================
 * systems/daylight.h: the light of an hour: the sun's and the moon's
 * places, the sky's colours, the ambient light and how much daylight there
 * is, worked out from a day clock (systems/dayclock.h)
 *
 * A pure function of the time (day_light): the same day and hour give the
 * same light on every call, so nothing about the light is World state and
 * a save needs only the clock. systems/daylight3d.h writes the result into
 * the lit pass's scene (a Depth3Scene); the numbers here know no renderer.
 *
 * THE SUN'S ARC (DayArc). The sun goes round the sky as it does on a
 * planet that turns once a day: the hour angle (0 at noon, a quarter turn
 * every six hours), the LATITUDE (how far from the equator the place is:
 * how high the noon sun stands) and the DECLINATION (the season: how far
 * the sun is north of the equator today, 0 at the equinoxes, up to the
 * planet's tilt in summer) give its direction by the astronomers' formula:
 *     height = sin(lat) sin(dec) + cos(lat) cos(dec) cos(hour angle)
 * and the same for east and north. With declination 0 the sun rises at
 * exactly 06:00 and sets at 18:00 at any latitude, which is why the
 * default is 0 (the clock's DAWN and DUSK then fall on them); a game that
 * tilts the season moves the clock's DAWN and DUSK to day_sunrise_hour's
 * answers if it wants them to keep meeting the sun. 'heading' turns the
 * whole sky round 'up' (0: the sun rises in the east, +x, and stands in
 * the south at noon north of the equator).
 *
 * THE MOON goes round on its own period ('moon_days' from one full moon to
 * the next) and shows its PHASE: 'moon_lit' is the share of its face lit
 * (0 new, 1 full), its place the sun's hour angle less its phase, so a full
 * moon rises as the sun sets. The scene's directional light stays the SUN
 * at all hours (the lit pass lights the moon's disc by the sun's direction,
 * which is what draws its phase); moonlight comes in as ambient light, so
 * the moon casts no shadows.
 *
 * THE KEYS (DayKeys): a short table of looks, each at a HEIGHT of the sun
 * (the sine of its angle above the horizon, -1 .. 1), blended between with
 * a smooth step. Keyed by the sun's height, not by the hour: the light then
 * follows the sun at any latitude and season (a long summer evening, a
 * polar day that never gets dark), the morning and the evening match, and
 * nothing wraps at midnight, so there is nothing that could pop there. The
 * keys hold the sun's light (HDR: its strength in it), the sky's colour
 * overhead and at the horizon (the horizon colour is the FOG's too: a
 * planet's sky in the lit pass fades into the fog colour), the ambient
 * light, the extra light from above, how much the stars would show, and
 * the EXPOSURE that shows that hour well (stops). day_keys_default fills
 * a day that looks right with no numbers given; a game changes any key or
 * gives its own (from its own tuning: the engine's systems take their
 * numbers as structs, not from 'tune').
 *
 * WHAT IS ADDED ON TOP OF THE KEYS (so no table can break it): the sun's
 * light fades to nothing as it reaches the horizon (DAY_SUN_FADE_LOW ..
 * _HIGH), and so does the moon's, times its phase.
 *
 * DAYLIGHT (day_daylight): how much daylight reaches open ground, 0 .. 1,
 * from the sun's height alone (none below DAY_DAYLIGHT_DARK, about 6
 * degrees under the horizon, the end of twilight; all of it from
 * DAY_DAYLIGHT_FULL, about 15 degrees up): 0 at midnight, 1 at noon. The
 * moon does not count. A spawner asks it ("is it night?"), and a light
 * grid's sky light is it times how open a place is to the sky.
 *
 * REPEATS: the time is worked out from the clock's whole numbers; the
 * directions use the C library's sine and cosine, which may differ in the
 * last bit between two machines' libraries (the same machine always gives
 * the same answers). A rule that compares the daylight with a number may
 * then, very rarely, decide differently on another machine at the very
 * moment the daylight crosses that number.
 *
 * Ownership: plain values. DayArc and DayKeys are the game's numbers (a
 * static or a field it fills once); DayLight is filled by day_light. Nothing
 * allocates; nothing is kept between calls.
 *
 * Example (from labs/game/lab_day.c):
 *     DayArc arc = day_arc_default();
 *     arc.moon_phase = MOON_PHASE;
 *     day_light(NULL, &arc, &s->clock, alpha, out);   // NULL: the engine's day
 *     ...
 *     day3_apply(light, &scene, DAY3_ALL);           // systems/daylight3d.h
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "render/renderer.h"   /* Color */
#include "render3d/math3d.h"   /* Vec3 */
#include "systems/dayclock.h"

/* The keys' fixed size. */
enum {
    DAY_KEYS_MAX = 12,   /* keys a DayKeys holds */
};

/* The sun's height (the sine of its angle above the horizon) at which its
 * light is gone and at which it is whole (the fade on top of the keys). */
#define DAY_SUN_FADE_LOW  (-0.02f)
#define DAY_SUN_FADE_HIGH 0.06f
/* The sun's height below which there is no daylight (about -6 degrees,
 * the end of twilight) and above which all of it (about 15 degrees). */
#define DAY_DAYLIGHT_DARK (-0.10f)
#define DAY_DAYLIGHT_FULL 0.25f

/* THE ARC: where the sun and the moon go. Angles in radians. */
typedef struct DayArc {
    float latitude;      /* + north of the equator, -pi/2 .. pi/2: the noon sun stands at pi/2 - latitude at the equinox */
    float declination;   /* the season: the sun's angle north of the equator today (0 the equinox; day_declination) */
    float heading;       /* the whole sky turned round 'up' (0: the sun rises in the east, +x) */
    float moon_days;     /* days from one full moon to the next (0 or less: no moon) */
    float moon_phase;    /* 0..1: the moon's phase at 00:00 of day 0 (0 new, 0.5 full) */
} DayArc;

/* The default arc: latitude 45 degrees north, the equinox, sunrise in the
 * east; a moon going round in 8 days, full on day 0. */
DayArc day_arc_default(void);

/* The declination of a planet tilted 'tilt' radians (the Earth's: 0.409),
 * 'year_fraction' (0..1) of the way through its year from the spring
 * equinox: tilt x sin(2 pi x year_fraction). Pure. */
float day_declination(float tilt, float year_fraction);

/* The direction TOWARDS the sun (length 1; x east, y up, z north, before
 * 'heading' turns it) at 'fraction' (0..1) of the day. Pure. */
Vec3 day_sun_dir(const DayArc *arc, double fraction);

/* The hour (0..24) the sun rises on the arc (its centre crosses the
 * horizon): 6 at the equinox; 0 when it never sets that day, 12 when it
 * never rises. Sunset is 24 less it. Pure. */
double day_sunrise_hour(const DayArc *arc);

/* How much daylight reaches open ground with the sun at 'height' (the sine
 * of its angle above the horizon): 0 below DAY_DAYLIGHT_DARK, 1 above
 * DAY_DAYLIGHT_FULL, a smooth step between. Pure. */
float day_daylight_of_height(float height);

/* The same at 'fraction' of the day on 'arc'. Pure. */
float day_daylight(const DayArc *arc, double fraction);

/* ONE KEY: the look of the day with the sun at 'height'. Colours 0..1 but
 * the sun's (HDR); a unused. */
typedef struct DayKey {
    float height;    /* the sun's height this key is at: -1 .. 1, the keys in rising order */
    Color sun;       /* the sun's light (faded at the horizon on top: DAY_SUN_FADE_LOW .. _HIGH) */
    Color zenith;    /* the sky straight up (Depth3Scene.sky_zenith) */
    Color horizon;   /* the sky at the horizon, and the fog's colour (Depth3Scene.fog) */
    Color ambient;   /* light from everywhere */
    Color sky_up;    /* extra light on faces looking up */
    float stars;     /* 0..1: how much the stars would show */
    float ev;        /* stops: the exposure that shows this hour well (0: the picture as drawn) */
} DayKey;

/* THE KEYS, and the moon's numbers. */
typedef struct DayKeys {
    DayKey keys[DAY_KEYS_MAX];
    int    count;        /* keys[0 .. count - 1], by rising height; 0: day_keys_default's */
    Color  moonlight;    /* the full moon's light, added to the ambient (times its phase and its fade) */
    Color  moon_disc;    /* the moon's disc in the sky (daylight3d.h writes it as the scene's planet) */
    float  moon_size;    /* the disc's angular radius, radians (0: none drawn) */
} DayKeys;

/* Fills '*keys' (every byte written) with the engine's day: black-blue
 * night with stars, twilight, an orange sunrise and sunset, a blue noon
 * near the lit pass's own default scene; a pale moon of 0.03 rad. */
void day_keys_default(DayKeys *keys);

/* THE LIGHT of one moment: what day_light works out. */
typedef struct DayLight {
    double hour;         /* 0 .. 24 */
    Uint64 day;          /* the day it is */
    Vec3   sun_dir;      /* towards the sun (length 1; under the horizon at night) */
    float  sun_height;   /* the sine of its angle above the horizon */
    Vec3   moon_dir;     /* towards the moon (length 1) */
    float  moon_height;
    float  moon_lit;     /* 0..1: the share of its face lit (0 new, 1 full) */
    float  daylight;     /* 0..1: day_daylight */
    Color  sun;          /* the sun's light: the keys', faded at the horizon */
    Color  moonlight;    /* the moon's light on the ground (in 'ambient' already) */
    Color  zenith, horizon, ambient, sky_up;   /* the keys', the moonlight added to the ambient */
    Color  moon_disc;    /* the keys' (0 when there is no moon) */
    float  moon_size;
    float  stars;        /* 0..1 */
    float  ev;           /* stops */
} DayLight;

/* The light at 'fraction' (0..1) of day 'day' with 'keys' (NULL: the
 * defaults) and 'arc' (NULL: the default arc); '*out' every field written.
 * Pure. */
void day_light_at(const DayKeys *keys, const DayArc *arc, Uint64 day, double fraction, DayLight *out);

/* The light of 'c' now, 'alpha' (0..1) of the way to its next step (a
 * frame between two ticks: day_clock_fraction). */
void day_light(const DayKeys *keys, const DayArc *arc, const DayClock *c, float alpha, DayLight *out);
