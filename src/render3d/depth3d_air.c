/* =============================================================================
 * render3d/depth3d_air.c: a planet's air, its arithmetic on the CPU, the
 * pass fitted to the eye's height, and the night flag (see depth3d_air.h)
 *
 * The functions here mirror assets/shaders/engine_air3d.glsl step for step
 * (the same walk, the same approximation), in doubles: the shader makes the
 * picture, these are its checks (tests/test_depth3d_air.c) and a game's way
 * to ask the same questions on the CPU. A change to one is made to the
 * other.
 * ============================================================================= */

#include "render3d/depth3d_air.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"            /* DEPTH3_CODE_NIGHT, Depth3Scene */
#include "render3d/depth3d_internal.h"   /* Depth3FragmentUniforms: the air's rows; depth3_air_fit */
#include "render3d/dvec3.h"

/* Earth's air at sea level (depth3_air_default; the numbers in its comment). */
static const float EARTH_THICKNESS    = 60000.0f;
static const Color EARTH_RAYLEIGH     = { 5.8e-6f, 13.5e-6f, 33.1e-6f, 1.0f };
static const float EARTH_RAYLEIGH_H   = 8000.0f;
static const float EARTH_MIE          = 4e-6f;
static const float EARTH_MIE_H        = 1200.0f;
static const float EARTH_MIE_G        = 0.76f;
static const float EARTH_MIE_ABSORB   = 1.11f;
static const float DEFAULT_BRIGHT     = 8.0f;
static const float DEFAULT_BLEND_LOW  = 2000.0f;
static const float DEFAULT_BLEND_HIGH = 25000.0f;
static const float DEFAULT_SHADOWS    = 3000.0f;
/* The terminator's soft edge: the cosine over which a point of the air
 * passes from the planet's shadow into the sun (about half a degree each
 * way). The shader's SHADOW_EDGE. */
static const double SHADOW_EDGE = 0.008;
/* The sky box is pushed this much beyond the farthest thing that can show. */
static const float SKY_BOX_MARGIN = 1.05f;

void depth3_air_default(Depth3Air *air, Vec3 centre, float radius)
{
    SDL_memset(air, 0, sizeof *air);   /* every byte, padding too */
    if (!(radius > 0.0f)) return;      /* also a NaN: no air */
    air->centre = centre;
    air->radius = radius;
    air->thickness = EARTH_THICKNESS;
    air->rayleigh = EARTH_RAYLEIGH;
    air->rayleigh_height = EARTH_RAYLEIGH_H;
    air->mie = EARTH_MIE;
    air->mie_height = EARTH_MIE_H;
    air->mie_g = EARTH_MIE_G;
    air->mie_absorb = EARTH_MIE_ABSORB;
    air->brightness = DEFAULT_BRIGHT;
    air->blend_low = DEFAULT_BLEND_LOW;
    air->blend_high = DEFAULT_BLEND_HIGH;
    air->shadow_height = DEFAULT_SHADOWS;
}

static bool has_air(const Depth3Air *air)
{
    return air != NULL && air->radius > 0.0f;   /* a NaN radius is no air too */
}

/* GLSL's smoothstep: 0 below a, 1 above b, a smooth S between. */
static double smooth(double a, double b, double x)
{
    const double t = SDL_clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

float depth3_air_altitude(const Depth3Air *air, Vec3 point)
{
    if (!has_air(air)) return 0.0f;
    return (float)(dvec3_length(dvec3_sub(dvec3_from_vec3(point), dvec3_from_vec3(air->centre))) - (double)air->radius);
}

float depth3_air_space(const Depth3Air *air, Vec3 eye)
{
    if (!has_air(air)) return 0.0f;
    const double h = depth3_air_altitude(air, eye);
    if (air->blend_high <= air->blend_low) return h >= air->blend_low ? 1.0f : 0.0f;
    return (float)smooth(air->blend_low, air->blend_high, h);
}

/* ---- The air's arithmetic (engine_air3d.glsl) ----------------------------------- */

/* The smallest size an air's lengths are held to, as a share of its radius:
 * the air works in any unit of length (metres in a game's world, a planet's
 * radius or a view's distance in a host that draws in scaled units), so its
 * floors are relative, never "a metre". */
static const double SIZE_FLOOR = 1e-7;

/* The numbers of one air, made safe once: sizes at least SIZE_FLOOR of the
 * radius, g kept below 0.95, the haze's dimming at least its scattering. */
typedef struct Air {
    double R, top, HR, HM, g, mie, mie_dim;
    double beta[3];   /* Rayleigh scattering per metre at the ground, r g b */
} Air;

static Air air_of(const Depth3Air *a)
{
    Air s;
    s.R = a->radius;
    const double floor_size = SIZE_FLOOR * s.R;
    s.top = s.R + SDL_max((double)a->thickness, floor_size);
    s.HR = SDL_max((double)a->rayleigh_height, floor_size);
    s.HM = SDL_max((double)a->mie_height, floor_size);
    s.g = SDL_clamp((double)a->mie_g, 0.0, 0.95);
    s.mie = SDL_max((double)a->mie, 0.0);
    s.mie_dim = s.mie * SDL_max((double)a->mie_absorb, 1.0);
    s.beta[0] = SDL_max((double)a->rayleigh.r, 0.0);
    s.beta[1] = SDL_max((double)a->rayleigh.g, 0.0);
    s.beta[2] = SDL_max((double)a->rayleigh.b, 0.0);
    return s;
}

/* THE CHAPMAN FUNCTION, approximated (Schueler, "An Approximation to the
 * Chapman Grazing-Incidence Function for Atmospheric Scattering", GPU Pro
 * 3, 2012): how much air a ray crosses from height 'h' out to space, at
 * 'mu' the cosine of its angle from straight up, in scale heights of air
 * as dense as at the ground. X is the planet's radius and h the height, both
 * in scale heights. Upwards (mu >= 0), one formula; downwards, the whole
 * line through its lowest point (twice the half from there, sideways) less
 * the part behind the start. The exponent is capped: past 40 nothing gets
 * through anyway, and a float would overflow. */
static double chapman(double X, double h, double mu)
{
    const double c = SDL_sqrt(1.5707963 * (X + h));
    if (mu >= 0.0) return c / (c * mu + 1.0) * SDL_exp(-h);
    const double x0 = SDL_sqrt(1.0 - mu * mu) * (X + h);
    const double c0 = SDL_sqrt(1.5707963 * x0);
    return 2.0 * c0 * SDL_exp(SDL_min(X - x0, 40.0)) - c / (1.0 - c * mu) * SDL_exp(-h);
}

/* How much of the sun a point 'r' from the centre sees past the planet,
 * the sun at 'mu' (cosine) from its up: 0 in the planet's shadow, 1 in the sun. */
static double sun_seen(const Air *s, double r, double mu)
{
    const double k = s->R / SDL_max(r, s->R);
    const double horizon = -SDL_sqrt(SDL_max(1.0 - k * k, 0.0));   /* the cosine of the planet's edge, seen from there */
    return smooth(horizon - SHADOW_EDGE, horizon + SHADOW_EDGE, mu);
}

/* The share of sunlight reaching a point 'r' from the centre, the sun at
 * 'mu' from its up, into 'out' (r, g, b). */
static void sun_through(const Air *s, double r, double mu, double out[3])
{
    const double seen = sun_seen(s, r, mu);
    const double h = SDL_max(r - s->R, 0.0);
    const double odR = s->HR * chapman(s->R / s->HR, h / s->HR, mu);
    const double odM = s->HM * chapman(s->R / s->HM, h / s->HM, mu);
    for (int c = 0; c < 3; c++) out[c] = seen > 0.0 ? seen * SDL_exp(-(s->beta[c] * odR + s->mie_dim * odM)) : 0.0;
}

/* Where a ray from 'o' (from the centre) along 'd' (length 1) meets the
 * sphere of radius 'rad': its near and far distances. False if it misses.
 * (|o| - rad)(|o| + rad) rather than o.o - rad^2: the two big squares would
 * cancel each other's digits. */
static bool sphere(DVec3 o, DVec3 d, double rad, double *near, double *far)
{
    const double b = dvec3_dot(o, d), lo = dvec3_length(o);
    const double disc = b * b - (lo - rad) * (lo + rad);
    if (disc < 0.0) return false;
    const double root = SDL_sqrt(disc);
    *near = -b - root;
    *far = -b + root;
    return true;
}

/* THE WALK: single scattering along o + d t, t up to 't_end', in
 * DEPTH3_AIR_STEPS steps, each sample 'jitter' (0..1) of the way through
 * its step. 'in' (out): the light scattered towards the eye per unit of
 * sunlight; 'through' (out): the share of what lies beyond. */
static void walk(const Air *s, DVec3 sun, DVec3 o, DVec3 d, double t_end, double jitter, double in[3], double through[3])
{
    for (int c = 0; c < 3; c++) { in[c] = 0.0; through[c] = 1.0; }
    double t0, t1, g0, g1;
    if (!sphere(o, d, s->top, &t0, &t1)) return;
    if (sphere(o, d, s->R, &g0, &g1) && g0 > 0.0) t_end = SDL_min(t_end, g0);   /* the ground ends it */
    t0 = SDL_max(t0, 0.0);
    t1 = SDL_min(t1, t_end);
    if (t1 <= t0) return;
    const double ds = (t1 - t0) / (double)DEPTH3_AIR_STEPS;
    const double mu = dvec3_dot(d, sun);
    const double phase_r = 0.0596831 * (1.0 + mu * mu);   /* Rayleigh: 3 / (16 pi) (1 + mu^2) */
    const double gg = s->g * s->g;
    const double phase_m = 0.0795775 * (1.0 - gg) / SDL_pow(1.0 + gg - 2.0 * s->g * mu, 1.5);   /* Henyey-Greenstein, 1 / (4 pi) */
    double odR = 0.0, odM = 0.0, sum_r[3] = { 0.0, 0.0, 0.0 }, sum_m[3] = { 0.0, 0.0, 0.0 };
    for (int i = 0; i < DEPTH3_AIR_STEPS; i++) {
        const DVec3 p = dvec3_add(o, dvec3_scale(d, t0 + ((double)i + jitter) * ds));
        const double r = dvec3_length(p), h = SDL_max(r - s->R, 0.0);
        const double dR = SDL_exp(-h / s->HR) * ds, dM = SDL_exp(-h / s->HM) * ds;
        const double atR = odR + dR * 0.5, atM = odM + dM * 0.5;   /* the air between the eye and the sample */
        odR += dR;
        odM += dM;
        const double smu = dvec3_dot(p, sun) / r;
        if (sun_seen(s, r, smu) <= 0.0) continue;   /* in the planet's shadow: no sunlight to scatter */
        double sun_in[3];
        sun_through(s, r, smu, sun_in);
        for (int c = 0; c < 3; c++) {
            const double eye_way = SDL_exp(-(s->beta[c] * atR + s->mie_dim * atM));
            sum_r[c] += sun_in[c] * eye_way * dR;
            sum_m[c] += sun_in[c] * eye_way * dM;
        }
    }
    for (int c = 0; c < 3; c++) {
        through[c] = SDL_exp(-(s->beta[c] * odR + s->mie_dim * odM));
        in[c] = sum_r[c] * s->beta[c] * phase_r + sum_m[c] * s->mie * phase_m;
    }
}

Color depth3_air_sunlight(const Depth3Air *air, Vec3 point, Vec3 sun_dir)
{
    if (!has_air(air)) return (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
    const Air s = air_of(air);
    const DVec3 p = dvec3_sub(dvec3_from_vec3(point), dvec3_from_vec3(air->centre));
    const double r = dvec3_length(p);   /* above the air: no air in the way, but the planet's shadow still */
    double out[3];
    sun_through(&s, r, dvec3_dot(p, dvec3_normalise(dvec3_from_vec3(sun_dir), dvec3(0.0, 1.0, 0.0))) / SDL_max(r, SIZE_FLOOR * s.R), out);
    return (Color){ (float)out[0], (float)out[1], (float)out[2], 1.0f };
}

Color depth3_air_light(const Depth3Air *air, Vec3 sun_dir, Color sun, Vec3 eye, Vec3 dir, float distance, Color *through)
{
    Color seen = { 0.0f, 0.0f, 0.0f, 1.0f }, left = { 1.0f, 1.0f, 1.0f, 1.0f };
    if (has_air(air)) {
        const Air s = air_of(air);
        const DVec3 o = dvec3_sub(dvec3_from_vec3(eye), dvec3_from_vec3(air->centre));
        const DVec3 d = dvec3_normalise(dvec3_from_vec3(dir), dvec3(0.0, 0.0, 1.0));
        const DVec3 l = dvec3_normalise(dvec3_from_vec3(sun_dir), dvec3(0.0, 1.0, 0.0));
        double in[3], thr[3];
        walk(&s, l, o, d, SDL_max((double)distance, 0.0), 0.5, in, thr);
        const double k = SDL_max((double)air->brightness, 0.0);
        seen = (Color){ (float)(in[0] * k * sun.r), (float)(in[1] * k * sun.g), (float)(in[2] * k * sun.b), 1.0f };
        left = (Color){ (float)thr[0], (float)thr[1], (float)thr[2], 1.0f };
    }
    if (through != NULL) *through = left;
    return seen;
}

float depth3_air_night(const Depth3Air *air, Vec3 point, Vec3 sun_dir)
{
    const Vec3 up = has_air(air) ? vec3_normalise(vec3_sub(point, air->centre), vec3(0.0f, 1.0f, 0.0f)) : vec3(0.0f, 1.0f, 0.0f);
    const float height = vec3_dot(up, vec3_normalise(sun_dir, vec3(0.0f, 1.0f, 0.0f)));   /* the sine of the sun's height */
    return 1.0f - (float)smooth(DEPTH3_NIGHT_DARK, DEPTH3_NIGHT_LIGHT, height);
}

/* ---- The night flag ---------------------------------------------------------------- */

bool depth3_material_is_night(float code)
{
    if (!(code >= 0.0f)) return false;   /* the ground's -1, or a NaN */
    return SDL_floor(SDL_floor((double)code + 0.5) / (double)DEPTH3_CODE_NIGHT) >= 1.0;
}

float depth3_material_night(float code)
{
    if (!(code >= 0.0f) || depth3_material_is_night(code)) return code;
    /* A whole number below 2^22: exact in a float. */
    return (float)(SDL_floor((double)code + 0.5) + (double)DEPTH3_CODE_NIGHT);
}

/* ---- The pass's side (depth3d_internal.h) ------------------------------------------ */

const Depth3Scene *depth3_air_fit(const Depth3Scene *scene, Depth3Scene *fitted)
{
    const Depth3Air *a = &scene->air;
    if (!has_air(a)) return scene;
    const double height = depth3_air_altitude(a, scene->eye);
    const bool shadows_off = a->shadow_height > 0.0f && height > (double)a->shadow_height && scene->shadow_strength > 0.0f;
    /* The farthest thing that can show: the ground at the horizon and the
     * air beyond it (the distances of two tangents to the ground's sphere). */
    const double R = a->radius, d = SDL_max(height + R, R), top = R + SDL_max((double)a->thickness, SIZE_FLOOR * R);
    const double reach = SDL_sqrt(d * d - R * R) + SDL_sqrt(top * top - R * R);
    const float box = (float)reach * SKY_BOX_MARGIN;
    const bool grow = scene->sky_box > 0.0f && scene->sky_box < box;
    if (!shadows_off && !grow) return scene;
    *fitted = *scene;   /* a copy: the game's scene is left as it gave it */
    if (shadows_off) fitted->shadow_strength = 0.0f;
    if (grow) fitted->sky_box = box;
    return fitted;
}

void depth3_air_vertex_uniforms(const Depth3FragmentUniforms *fu, Depth3VertexUniforms *vu)
{
    /* Each row is an array of 4 floats: sizeof gives its 16 bytes. */
    SDL_memcpy(vu->eye_time, fu->eye_time, sizeof vu->eye_time);
    SDL_memcpy(vu->sun_dir, fu->sun_dir, sizeof vu->sun_dir);
    SDL_memcpy(vu->sun_color, fu->sun_color, sizeof vu->sun_color);
    SDL_memcpy(vu->air_centre, fu->air_centre, sizeof vu->air_centre);
    SDL_memcpy(vu->air_shell, fu->air_shell, sizeof vu->air_shell);
    SDL_memcpy(vu->air_scatter, fu->air_scatter, sizeof vu->air_scatter);
    SDL_memcpy(vu->air_mix, fu->air_mix, sizeof vu->air_mix);
}

void depth3_air_uniforms(const Depth3Scene *s, Depth3FragmentUniforms *u)
{
    const Depth3Air *a = &s->air;
    if (!has_air(a)) return;   /* the rows stay zero: no air */
    const Air k = air_of(a);
    u->air_centre[0] = a->centre.x; u->air_centre[1] = a->centre.y; u->air_centre[2] = a->centre.z;
    u->air_centre[3] = a->radius;
    u->air_shell[0] = (float)k.top; u->air_shell[1] = (float)k.HR; u->air_shell[2] = (float)k.HM; u->air_shell[3] = (float)k.g;
    u->air_scatter[0] = (float)k.beta[0]; u->air_scatter[1] = (float)k.beta[1]; u->air_scatter[2] = (float)k.beta[2];
    u->air_scatter[3] = (float)k.mie;
    u->air_mix[0] = depth3_air_space(a, s->eye);
    u->air_mix[1] = SDL_max(a->brightness, 0.0f);
    u->air_mix[2] = SDL_max(a->mie_absorb, 1.0f);
    u->air_mix[3] = 0.0f;
}
