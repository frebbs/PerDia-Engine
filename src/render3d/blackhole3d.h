/* =============================================================================
 * render3d/blackhole3d.h: the physics of a black hole in the sky, on the CPU
 *
 * The lit pass's sky shader (assets/shaders/engine_blackhole3d.glsl, included
 * by engine_depth3d.frag) draws a BLACK HOLE when a game turns one on in its
 * scene (Depth3Scene.hole, render3d/depth3d.h). This header holds the same
 * physics in C, step for step, so the tests can check it against known
 * answers and depth3_end can work out the numbers the shader is handed
 * (blackhole3_distance, blackhole3_clock_m). The shader cannot be tested
 * headless; this file can, and the shader follows it line for line
 * (BLACKHOLE3_STEPS and BLACKHOLE3_STEP are written into both). The scene's
 * own type for a hole, Depth3BlackHole, is here too, with its default.
 *
 * THE HOLE. A Schwarzschild hole (not turning), seen by an observer standing
 * still at a distance D from it. Units are the hole's own: lengths in M =
 * G x mass / c^2 (for 1e9 suns, 1.48e12 m, about 9.9 AU) and times in M / c
 * (BLACKHOLE3_SECONDS_PER_M_SUN x the mass in suns: 4,925 s for 1e9 suns).
 *   - The event horizon is at r = 2 M; the PHOTON SPHERE, where light can
 *     circle, at r = 3 M; the ISCO (the innermost stable circular orbit,
 *     where a thin disc ends) at r = 6 M.
 *   - Light with an IMPACT PARAMETER b (its angular momentum over its
 *     energy: how far off centre it would pass with no gravity) below
 *     b_c = 3 sqrt(3) M = 5.196 M falls in. The SHADOW is the patch of sky
 *     of those rays: seen from D, its angular radius a has
 *     sin a = (b_c / D) sqrt(1 - 2M / D). A shadow 0.05 rad wide means
 *     D = 101 M: for 1e9 suns, 1,000 AU. The scene gives the angle; D follows
 *     (blackhole3_distance), so what is drawn is what that observer sees.
 *   - A ray leaving the observer at angle t from the hole's direction has
 *     b = D sin t / sqrt(1 - 2M / D).
 *
 * THE RAYS (gravitational lensing). A ray stays in one plane through the
 * hole. In it, with u = M / r and phi the angle round the hole, the ORBIT
 * EQUATION is
 *     u'' + u = 3 u^2          (' : d / d phi)
 * started at the observer (u = M / D) with u' = sqrt(1 / b^2 - u^2 (1 - 2u)).
 * It is stepped back from the eye (towards where the light came from) by
 * fourth-order Runge-Kutta in phi, BLACKHOLE3_STEPS steps of
 * BLACKHOLE3_STEP radians, until the ray is CAPTURED (u >= 1/2: inside the
 * horizon) or ESCAPES (out to infinity, u = 0). A ray still going round
 * after every step has wound round the photon sphere more than once: it is
 * counted as captured (its light would be a sliver thinner than a pixel).
 * An escaped ray leaves along its asymptote, the radial way at the angle
 * phi where u reached 0: that is where the sky behind is read.
 * Far from the hole (b beyond the traced reach) the WEAK-FIELD bending
 * (2 M / b)(1 + cos t) + (15 pi / 8)(M / b)^2 (1 + cos t) is used instead:
 * the deflection of a ray from the observer out to infinity, 4M / b +
 * 15 pi M^2 / (4 b^2) head on, falling to 0 looking away from the hole.
 *
 * THE DISC. A thin accretion disc in a plane through the hole (its normal
 * the scene's), from the ISCO (6 M) out to the scene's outer radius. Every
 * point of it moves on a circular orbit, its angular velocity (as seen from
 * far away) Omega = sqrt(M / r^3) (Kepler's law holds in Schwarzschild's
 * time), its speed through the static frame v = sqrt(M / (r - 2M)) (0.5 c
 * at the ISCO). A ray crosses the disc's plane where its own plane meets
 * it: every pi radians of phi, found exactly; at each crossing inside the
 * disc the shader takes the disc's light and how much of the light behind
 * it lets through. Up to three crossings are shaded: the disc seen direct,
 * the image of its far side bent over the top and under the bottom of the
 * shadow, and the thin PHOTON RING of the next image.
 *   TEMPERATURE: the thin-disc (Shakura-Sunyaev) profile
 *     T(r) ~ r^(-3/4) (1 - sqrt(6M / r))^(1/4),
 *   zero at the ISCO, hottest at r = 49/6 M (blackhole3_disc_temperature:
 *   1 there). The scene gives the hottest ring's temperature.
 *   REDSHIFT: the light's frequency seen by the observer over that sent:
 *     g = sqrt(1 - 3M / r) / ((1 - Omega L_z) sqrt(1 - 2M / D))
 *   (blackhole3_redshift) where L_z is the photon's angular momentum about
 *   the disc's axis over its energy (b times the cosine between the ray
 *   plane's normal and the disc's, signed). It holds at once the DOPPLER
 *   shift of the orbit (the side coming towards the eye bluer, the other
 *   redder), the time dilation of the moving gas, the GRAVITATIONAL
 *   redshift climbing out of the well, and the blueshift of the light
 *   falling down to the observer at D. Seen face on from far away
 *   (L_z = 0) at the ISCO, g = sqrt(1/2) = 0.707.
 *   BRIGHTNESS: a blackbody of temperature T is seen as a blackbody of
 *   temperature g T (the shape of Planck's curve is kept). The shader takes
 *   Planck's curve at the observed temperature at three wavelengths (red,
 *   green, blue): that is exactly the specific intensity I_nu = g^3 I_nu'
 *   (I_nu / nu^3 is invariant), so each colour is boosted by g^3 and the
 *   whole light by g^4. No separate factor is applied: it is in the curve.
 *   COLOUR: blackhole3_blackbody, Planck's curve at 610, 550 and 465 nm,
 *   scaled so that 6,500 K is white.
 *   THE DISC EVOLVING: its texture (streaks drawn out round the hole, hot
 *   spots) lives in the disc's own polar coordinates and is carried round
 *   at Omega(r) by the scene's clock: the inner rings faster than the outer
 *   (differential shear). Pure: a function of the clock, no state.
 *
 * WHAT IS APPROXIMATED, AND WHY.
 *   - The steps: a fixed number, fixed size (a fragment shader's budget).
 *     The weak-field deflection 4M / b comes out to well under 1% at
 *     b = 1000 M (tests/test_blackhole3d.c).
 *   - The colour: Planck's curve at three wavelengths, not folded with the
 *     eye's colour curves; then the HDR picture's tone mapping.
 *   - The light's travel time: every crossing is shaded at the same
 *     moment of the clock (the light of the bent images left tens of M / c
 *     earlier); and the disc's inner rim stops sharply at the ISCO (the
 *     gas falling in inside it is not drawn).
 *   - The disc's texture is noise carried by the orbits, renewed every
 *     two orbits (each feature fades in, shears, fades out), so the
 *     streaks never wind up tighter than a real turbulent disc's.
 *   - The sky behind: in space (DEPTH3_SKY_SPACE) the stars, the galaxy and
 *     the nebulae are read along the bent ray; the sun and the planet are
 *     near the eye and are not bent. In a planet's air
 *     (DEPTH3_SKY_ATMOSPHERE) the air's colour is light scattered IN FRONT
 *     of the hole, so it is not bent; see Depth3BlackHole for what the
 *     shadow does to it by day.
 *
 * Ownership: nothing kept, nothing allocated; pure functions of their
 * arguments, on every machine. Floats, as the shader's.
 *
 * Example (from src/render3d/depth3d.c):
 *     const float distance = blackhole3_distance(radius);   // D, in M, for a shadow 'radius' rad wide
 *     const float clock = blackhole3_clock_m(h->clock, h->mass);   // seconds to M / c
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render/renderer.h"   /* Color */
#include "render3d/math3d.h"   /* Vec3 */

/* A BLACK HOLE in the sky (Depth3Scene.hole), drawn by the sky's shader
 * with real optics: a Schwarzschild hole (not turning) bending the light
 * round it (its shadow, the photon ring, the sky behind it bent), and a thin
 * accretion disc seen direct and bent over the top and under the bottom of
 * the shadow, Doppler-boosted and redshifted (one side brighter and bluer),
 * its streaks and hot spots carried round by their orbits. The physics, its
 * units and what is approximated: this header's top. A sky object like
 * the planet (both may be drawn): only the sky's pixels run it, and only
 * those within about six shadow radii trace rays (at most BLACKHOLE3_STEPS
 * steps each); the rest of the sky pays a few multiplications. Fog never
 * covers the sky; in a planet's air (DEPTH3_SKY_ATMOSPHERE) the disc shines
 * through the air as the planet does, and the shadow, which a real air's
 * light in front would hide by day, darkens the day sky by half: it reads by
 * day and is the brightest thing in the night sky. Not seen in water's
 * reflections. A zeroed one (depth3_scene_default's) is no hole.
 * depth3_black_hole_default fills one: a 0.05 rad shadow (a hole of 1e9
 * suns about 1,000 AU away), a tilted disc out to 25 M. */
typedef struct Depth3BlackHole {
    Vec3   dir;          /* towards it (normalised by depth3_end) */
    float  radius;       /* the SHADOW's angular radius, radians (0: no hole; at most BLACKHOLE3_MAX_ANGLE, 0.6);
                          * the observer's distance follows from it: 0.05 rad is 103 M */
    Vec3   disc_normal;  /* the disc's axis: seen from that side it turns anticlockwise (normalised; zero: straight up) */
    float  disc_outer;   /* the disc's outer edge, in M (the ISCO, 6 M, is its inner; <= 6: no disc; at most 50 M
                          * and half the observer's distance). It also sets how much of the sky is traced */
    float  brightness;   /* the hottest ring's brightness seen unshifted (HDR: above 1 blooms; 0: a dark disc) */
    float  temperature;  /* the hottest ring's temperature, kelvin (its colour: 6,500 white; <= 0: 9,000) */
    float  mass;         /* solar masses: how fast the disc turns for the clock (<= 0: 1e9, an inner orbit in 5.3 days) */
    double clock;        /* seconds of the disc's own time; a game may run it faster than its own (a time-lapse) */
} Depth3BlackHole;

/* Fills '*hole' (out) with a black hole worth seeing: a 0.05 rad shadow (1e9
 * suns about 1,000 AU away) low in the south-east (15 degrees up), its disc tilted 15
 * degrees from edge on, out to 25 M, at 9,000 K and brightness 0.8, the clock
 * at 0. depth3_scene_default leaves the scene's hole off; a game turns it on
 * with its own: scene.hole = hole. */
void depth3_black_hole_default(Depth3BlackHole *hole);

/* The ray's steps, the same in engine_blackhole3d.glsl (HOLE_STEPS, HOLE_STEP):
 * 80 steps of 0.1 rad, eight radians of a ray's turn round the hole. A ray
 * that passes far away turns about pi; one that winds round the photon
 * sphere once more, about 2 pi more. */
enum { BLACKHOLE3_STEPS = 80 };
#define BLACKHOLE3_STEP 0.1f

#define BLACKHOLE3_SHADOW_B 5.1961524f   /* b_c = 3 sqrt(3) M: rays nearer the middle are captured */
#define BLACKHOLE3_ISCO 6.0f             /* the innermost stable circular orbit, M: where the disc begins */
#define BLACKHOLE3_PEAK_R (49.0f / 6.0f) /* where the thin disc is hottest, M */
#define BLACKHOLE3_MAX_ANGLE 0.6f        /* the widest shadow allowed, radians (the observer at D = 7.6 M) */
#define BLACKHOLE3_MAX_OUTER 50.0f       /* the widest disc allowed, M (it sets how much of the sky is traced) */
/* Seconds of time a unit of M / c is, for one sun's mass: G x M_sun / c^3. */
#define BLACKHOLE3_SECONDS_PER_M_SUN 4.925491e-6

/* Where a ray traced from the eye ended (blackhole3_trace). */
typedef struct Blackhole3Ray {
    bool  captured;   /* it fell in (or was still winding round after every step) */
    float phi;        /* the angle round the hole where it ended, radians from the observer's side
                       * (escaped: its asymptote's, where u reached 0; the sky behind is read that way) */
    float u, du;      /* M / r there (0 escaped), and its rate with phi (< 0 when the ray is moving out) */
    int   steps;      /* the steps it took (at most BLACKHOLE3_STEPS) */
} Blackhole3Ray;

/* The observer's distance D from the hole, in M, at which the shadow looks
 * 'angle' radians in radius: sin(angle) = (b_c / D) sqrt(1 - 2M / D),
 * solved by bisection (to a millionth). 'angle' is kept within
 * 1e-4 .. BLACKHOLE3_MAX_ANGLE. 0.05 rad: 103 M. */
float blackhole3_distance(float angle);

/* The impact parameter b (M) of a ray that leaves an observer at distance
 * 'distance' (M) 'angle' radians from the hole's direction. */
float blackhole3_impact(float distance, float angle);

/* Traces a ray of impact parameter 'b' (M) from u = 'u_start' (M / r of
 * the observer; 0: from infinity), heading in, until it is captured or
 * goes back out to infinity (or the steps run out: captured). An escaped
 * ray's phi is where u reached 0, found between its last two steps. */
Blackhole3Ray blackhole3_trace(float u_start, float b);

/* The total bending of a ray of impact parameter 'b' (M) that comes from
 * infinity and goes back out to it, radians (the same steps as above):
 * 4M / b far away. -1 if it is captured. */
float blackhole3_deflection(float b);

/* The weak-field bending of a ray leaving an observer at angle t from the
 * hole's direction (cos t = 'cos_angle'), impact parameter 'b' (M), out to
 * infinity: (2M / b)(1 + cos t) + (15 pi / 8)(M / b)^2 (1 + cos t). */
float blackhole3_far_deflection(float b, float cos_angle);

/* The redshift factor g (observed frequency over emitted; > 1 bluer) of
 * light from the disc at radius 'r' (M, at least the ISCO) reaching a
 * static observer at 'distance' (M), the photon's angular momentum about
 * the disc's axis over its energy 'lz' (M; > 0 the way the disc turns).
 * See the header's comment for the formula. */
float blackhole3_redshift(float r, float lz, float distance);

/* The thin disc's temperature at radius 'r' (M) over its hottest:
 * 0 at and inside the ISCO, 1 at r = 49/6 M, falling as r^(-3/4) far out. */
float blackhole3_disc_temperature(float r);

/* The colour of a blackbody at 'kelvin' (Planck's curve at 610, 550 and
 * 465 nm), scaled so that 6,500 K is (1, 1, 1): hotter is bluer and
 * brighter (the green grows as Planck's curve does), cooler redder and
 * dimmer. 0 for kelvin <= 0. a is 1. */
Color blackhole3_blackbody(float kelvin);

/* The scene's clock, 'seconds', in the hole's time unit M / c for a hole of
 * 'mass_suns' solar masses (<= 0: 1e9). Doubles in, a float out: the
 * shader's phase. */
float blackhole3_clock_m(double seconds, float mass_suns);
