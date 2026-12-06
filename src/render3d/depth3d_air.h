/* =============================================================================
 * render3d/depth3d_air.h: a planet's air for the lit pass, seen from the ground
 * up to orbit, and faces that glow only by night
 *
 * The lit pass's own sky (DEPTH3_SKY_ATMOSPHERE, render3d/depth3d.h) and its
 * fog are a GROUND's: a flat world under a dome, the fog thickest at y = 0.
 * Seen from high up they are wrong (the fog would swallow a whole planet,
 * the sky would stay blue in orbit). A Depth3Air in the scene
 * (Depth3Scene.air) is a SHELL of air round a planet of 'radius' metres,
 * 'thickness' deep, and the pass draws what it does to light from anywhere:
 *   - the thin glowing LIMB of air round the planet seen against space;
 *   - the day side HAZED blue (more towards the edge, where the eye looks
 *     through more air), the ground's far things fading into it;
 *   - a reddish band at the TERMINATOR: sunlight that crossed a long way
 *     through the air has lost its blue, on the ground and in the air;
 *   - the SKY from inside it: blue by day, red low towards a setting sun,
 *     black with the stars above as the eye climbs out of it.
 *
 * THE PHYSICS, KEPT CHEAP. Single scattering (light scattered once, from
 * the sun into the eye) by two kinds of particle: the air's molecules
 * (RAYLEIGH: scatter blue far more than red, about equally forwards and
 * back) and haze (MIE: grey, mostly forwards, the bright glow round the
 * sun). Each thins with height as exp(-height / its scale height). For a
 * pixel the pass walks the ray from the eye through the shell in
 * DEPTH3_AIR_STEPS steps (to the face, or out through the air), adding at
 * each the light scattered there towards the eye, dimmed by the air both
 * ways: towards the sun (Schueler's approximation of the Chapman function,
 * one formula, no loop) and back to the eye (summed along the walk). No
 * look-up tables, no extra pass. A FACE's air is walked at its VERTICES
 * (the lit pass's vertex shaders) and blended across it: the air changes
 * slowly across a face seen from high up, where it shows, and a pixel runs
 * once for each face drawn over it. The SKY's pixels (drawn last, only where
 * nothing covers them) walk their own rays, their starts shifted by a 4 x 4
 * dither so the steps' banding becomes a fine grain. Measured on the Radeon
 * RX 7900 XT at 3840 x 2160 with the planet from orbit (the PLANET AIR lab,
 * PERDIA_BENCH_GPU=1): within the bench's noise, under 0.05 ms a frame. A
 * face very large against the air's change (a 10 km triangle seen from
 * 20 km up) shows the blend's straight lines: a planet's patches are fine
 * enough.
 *
 * FROM THE GROUND TO ORBIT, SMOOTHLY. On the ground a game keeps the sky and
 * fog it tuned: the shell's look is mixed in by the EYE's height above the
 * ground (depth3_air_altitude), from none below 'blend_low' to all of it
 * above 'blend_high' (a smooth step between: depth3_air_space). So the ground
 * sky is exactly what is seen standing on the planet, and by the time the eye
 * is high enough for the ground sky to look wrong it has given way. While
 * the air is on, the fog's height is measured from the planet's surface, not
 * from y = 0 (and without the ground fog's cap on the eye's height), so far
 * ground over the curve and ground seen from kilometres up are not drowned.
 * The planet's own shadow always counts: a slope facing a sun that is
 * below the horizon there stays dark, from any height. The pass also
 * fits itself to the height (depth3_end, every frame; nothing for a game to
 * do): above 'shadow_height' the sun's shadows are off (the maps reach tens
 * of metres round the eye: from kilometres up they hold nothing and cost a
 * pass), and the sky box (Depth3Scene.sky_box) is pushed out beyond the
 * planet's far side when it is nearer.
 *
 * WHERE THE PLANET IS. 'centre' is the planet's centre in the world the
 * scene is drawn in, metres. A convenient world: the planet turned so the
 * point under the eye is straight down (planet3_turn_below,
 * render3d/planet3d.h), sea level at y = 0 there, so centre = (0, -radius,
 * 0) and the eye at (0, height, 0): the ground's own sky, clouds and fog
 * (which take y as up) are then right where the eye is. Floats hold a
 * centre a few thousand kilometres away to a few centimetres: the air needs
 * no more.
 *
 * GLOW BY NIGHT. A face whose material code has the NIGHT flag
 * (depth3_material_night) shows its glow (Depth3Vertex.emissive, a mesh
 * copy's glow colour) only where the sun is down: by day none, fading in as
 * the sun sets (from DEPTH3_NIGHT_LIGHT to DEPTH3_NIGHT_DARK, the sine of
 * the sun's height), all of it at night. Where is "up" for that: away from
 * the planet's centre with the air on, else the world's +y. City lights on
 * a planet's night side (render3d/planet3d.h, Planet3Sample.glow), lit
 * windows that come on at dusk. The flag works with or without air.
 *
 * NOT COVERED. Water (render3d/depth3d_water.h) and blended quads
 * (render3d/depth3d_blend.h) keep the ground's fog alone (the quads' with
 * its heights over the planet); a game high above them draws neither. Light scattered more than once (the soft blue fill of
 * a real twilight) is left out: the air is a little dark at dusk.
 *
 * OWNERSHIP: plain values. A Depth3Air is a part of the scene, copied with
 * it; nothing here owns or allocates. The functions below are the shader's
 * arithmetic on the CPU, pure: the tests check the look with them, and a
 * game may use them too (the colour of the sunlight at a place, whether its
 * street lamps should be on).
 *
 * Example (from labs/game/lab_planet_air.c):
 *     depth3_air_default(&scene.air, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
 *     scene.eye = vec3(0.0f, (float)height, 0.0f);
 *     ...
 *     const Planet3Desc desc = { ..., .pattern = depth3_material_night(depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f)),
 *                                .glow = CITY_LIGHT, ... };
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render/renderer.h"   /* Color */
#include "render3d/math3d.h"   /* Vec3 */
#include "render3d/depth3d_clouds.h"   /* Depth3Clouds: the planet's cloud deck (Depth3Air.clouds) */

/* Steps the shader and depth3_air_light take along a ray through the air. */
enum { DEPTH3_AIR_STEPS = 24 };

/* The sine of the sun's height above the horizon at which a night-flagged
 * glow starts to show (sunset) and is whole (dusk). */
#define DEPTH3_NIGHT_LIGHT 0.05f
#define DEPTH3_NIGHT_DARK  (-0.10f)

/* A planet's air (Depth3Scene.air; a value). All zero: no air. */
typedef struct Depth3Air {
    Vec3  centre;            /* the planet's centre in the scene's world, metres */
    float radius;            /* the ground's radius (sea level), metres; 0: no air */
    float thickness;         /* metres from the ground to the top of the air (where it is all but gone) */
    Color rayleigh;          /* the air's own scattering per metre at the ground, rgb (blue the most); a unused */
    float rayleigh_height;   /* metres up over which it thins by e (Earth: 8,000) */
    float mie;               /* the haze's scattering per metre at the ground (grey) */
    float mie_height;        /* metres up over which the haze thins by e (Earth: 1,200) */
    float mie_g;             /* how much the haze scatters forwards, 0 (evenly) .. 0.95 (a tight glow round the sun) */
    float mie_absorb;        /* the haze's dimming over its scattering, 1 or more (1.11: a little soot) */
    float brightness;        /* the sunlight in the air, times the scene's sun colour (the sky's brightness) */
    float blend_low;         /* the eye's height (metres above the ground) below which the ground sky and fog alone show */
    float blend_high;        /* ... and above which the shell's look alone (a smooth step between) */
    float shadow_height;     /* the eye's height above which the sun's shadows are off (0: never off) */
    Depth3Clouds clouds;     /* the planet's cloud deck (render3d/depth3d_clouds.h); depth3_air_default leaves it off */
} Depth3Air;

/* Fills '*air' (out: every byte written) with an Earth-like air round a
 * planet centred at 'centre' of 'radius' metres: 60 km thick, Rayleigh
 * scattering (5.8, 13.5, 33.1) per million metres thinning over 8 km, a
 * light haze (4 per million metres over 1.2 km, g 0.76, dimming 1.11 times
 * its scattering), brightness 8, the ground's look below 2 km and the
 * shell's above 25 km, shadows off above 3 km. A 'radius' of 0 or less
 * gives no air (every field 0). */
void depth3_air_default(Depth3Air *air, Vec3 centre, float radius);

/* Metres from the ground (the sphere of 'radius') up to 'point'; below the
 * ground, negative. 0 with no air. */
float depth3_air_altitude(const Depth3Air *air, Vec3 point);

/* How much of the shell's look an eye at 'eye' sees (0: the ground's sky
 * and fog alone .. 1: the shell's alone): a smooth step of its altitude from
 * blend_low to blend_high (blend_high at or below blend_low: a sharp step
 * at blend_low). 0 with no air. */
float depth3_air_space(const Depth3Air *air, Vec3 eye);

/* The share of sunlight (each of r, g, b 0..1) that reaches 'point'
 * through the air, the sun towards 'sun_dir' (length 1): red more than blue
 * when the sun is low; 0 where the planet hides the sun (a soft edge round
 * the terminator), above the air too. All 1 with no air. a is 1. The shader
 * mixes its colour into the faces' sunlight as the shell's look takes over
 * (the planet's shadow always). */
Color depth3_air_sunlight(const Depth3Air *air, Vec3 point, Vec3 sun_dir);

/* The light the air scatters into the eye along a ray from 'eye' towards
 * 'dir' (length 1), over 'distance' metres (FLT_MAX or any huge number:
 * through the air and out, or to the ground if the ray meets it), the sun
 * towards 'sun_dir' (length 1) with colour 'sun': HDR. '*through' (out; may
 * be NULL) is how much of what lies at the ray's end is still seen (each of
 * r, g, b 0..1). The shader's arithmetic, without its dither. No air, or a
 * ray that misses the shell: black, and all 1 through. */
Color depth3_air_light(const Depth3Air *air, Vec3 sun_dir, Color sun, Vec3 eye, Vec3 dir, float distance, Color *through);

/* 0 by day .. 1 by night: how much of a night-flagged glow shows at 'point'
 * with the sun towards 'sun_dir' (length 1). "Up" is away from the air's
 * centre with air, else the world's +y. */
float depth3_air_night(const Depth3Air *air, Vec3 point, Vec3 sun_dir);

/* A material code with the NIGHT flag (DEPTH3_CODE_NIGHT): its glow shows
 * only where the sun is down (see GLOW BY NIGHT). Any code
 * (depth3_material_code, _shine, _surface's) keeps the rest; a code that has
 * the flag is returned as it is. A negative code (the ground's, chosen by
 * slope) is returned as it is. */
float depth3_material_night(float code);

/* True when 'code' carries the NIGHT flag. */
bool depth3_material_is_night(float code);
