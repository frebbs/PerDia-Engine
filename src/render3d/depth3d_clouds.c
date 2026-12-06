/* =============================================================================
 * render3d/depth3d_clouds.c: a planet's cloud deck, its arithmetic on the
 * CPU and the pass's uniform rows (see depth3d_clouds.h)
 *
 * The functions here mirror assets/shaders/engine_clouds3d.glsl step for
 * step, in FLOATS as the GPU works (the same hash, the same noise, the same
 * octaves and thresholds; the build's -ffp-contract=off keeps the order of
 * every multiply and add): the shader makes the picture, these are its
 * checks (tests/test_depth3d_clouds.c, which also finds this file's
 * constants in the shader's text) and a game's way to ask the same
 * questions. A change to one is made to the other.
 * ============================================================================= */

#include "render3d/depth3d_clouds.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"            /* Depth3Scene */
#include "render3d/depth3d_air.h"        /* Depth3Air: the planet round which the deck lies */
#include "render3d/depth3d_internal.h"   /* Depth3FragmentUniforms: the deck's rows */
#include "render3d/dvec3.h"

/* depth3_clouds_default's numbers (its comment gives them in words). */
static const float DEFAULT_COVER   = 0.45f;
static const float DEFAULT_BASE    = 1500.0f;
static const float DEFAULT_TOP     = 3200.0f;
static const float DEFAULT_SCALE   = 80000.0f;
static const float DEFAULT_CELL    = 2000.0f;
static const float DEFAULT_FINEST  = 150.0f;
static const float DEFAULT_DENSITY = 0.006f;
static const float DEFAULT_SHADOW  = 0.6f;
static const float DEFAULT_WIND    = 10.0f;
static const Color DEFAULT_LIGHT   = { 1.2f, 1.2f, 1.2f, 1.0f };

/* THE SHADER'S CONSTANTS (engine_clouds3d.glsl, the same names in capitals
 * there; the test finds each in its text). */
static const Uint32 HASH_MUL   = 0x9e3779b1u;   /* the hash's multiplier (2^32 over the golden ratio, odd) */
static const Uint32 CORNER_X   = 0x8da6b343u;   /* a cube corner's x, y, z, each times its own odd number */
static const Uint32 CORNER_Y   = 0xd8163841u;
static const Uint32 CORNER_Z   = 0xcb1ab31fu;
static const Uint32 PUFF_SEED  = 0x5bd1e995u;   /* the clouds' own noise's seed, mixed into the weather's */
static const float  CONTRAST   = 1.6f;          /* the octaves' sum, stretched round 0.5 */
static const float  GAIN       = 0.55f;         /* each octave's strength over the one before's */
static const float  WARP       = 0.9f;          /* how far the first octave bends the rest, in their cells */
static const float  SPREAD     = 1.5f;          /* how far the weather moves the local share of cloud from the cover */
static const float  PUFF_MID   = 0.424f;        /* the clouds' threshold for a share k: MID - TILT (k - 0.5) - BEND (k - 0.5)^3, */
static const float  PUFF_TILT  = 0.435f;        /* ... so that their coverage is k on average (measured; the test holds it) */
static const float  PUFF_BEND  = 1.117f;
static const float  EDGE_OUT   = 0.05f;         /* the noise from a cloud's faint outer wisp to its outline (the threshold) ... */
static const float  EDGE       = 0.2f;          /* ... and from there up to its thick middle (a dome: thicker, taller inwards) */
static const float  LOW_TOP    = 0.3f;          /* a thin cloud's top (0..1 up the deck): thick ones reach 1 */
static const float  SHADOW_FULL = 0.6f;         /* the coverage whose shadow is whole */
static const float  SHADOW_OCTAVES = 4.0f;      /* the most octaves a shadow takes (a soft shadow needs no finest noise) */

void depth3_clouds_default(Depth3Clouds *clouds)
{
    SDL_memset(clouds, 0, sizeof *clouds);   /* every byte, padding too */
    clouds->on = true;
    clouds->cover = DEFAULT_COVER;
    clouds->base = DEFAULT_BASE;
    clouds->top = DEFAULT_TOP;
    clouds->scale = DEFAULT_SCALE;
    clouds->cell = DEFAULT_CELL;
    clouds->finest = DEFAULT_FINEST;
    clouds->density = DEFAULT_DENSITY;
    clouds->shadow = DEFAULT_SHADOW;
    clouds->wind = vec3(DEFAULT_WIND, 0.0f, 0.0f);
    clouds->light = DEFAULT_LIGHT;
    clouds->stars = 1.0f;
    clouds->glow = 1.0f;
    clouds->seed = 1u;
    depth3_clouds_turn(clouds, vec3(1.0f, 0.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f), vec3(0.0f, 0.0f, 1.0f));
}

void depth3_clouds_turn(Depth3Clouds *clouds, Vec3 x, Vec3 y, Vec3 z)
{
    clouds->axis_x = x;
    clouds->axis_y = y;
    clouds->axis_z = z;
}

/* ---- The noise (engine_clouds3d.glsl: clouds_hash .. clouds_fbm) ------------- */

/* A 32-bit integer mix, cheap: one multiply spreads every bit of 'x' into
 * the high bits of the answer, one shift folds them down (the noise takes
 * the top 24 bits; 'x' already mixes the corner's x, y and z). Unsigned
 * arithmetic wraps round at 2^32, in C as in GLSL, so the two give the
 * same number. */
static Uint32 hash(Uint32 x)
{
    x *= HASH_MUL;
    return x ^ (x >> 15);
}

/* A cube corner's value, 0..1 (24 bits of the hash: exact in a float). A
 * negative corner number is cast to its 32-bit pattern, as GLSL's uint(int). */
static float corner(int x, int y, int z, Uint32 seed)
{
    const Uint32 h = hash(((Uint32)x * CORNER_X) ^ ((Uint32)y * CORNER_Y) ^ ((Uint32)z * CORNER_Z) ^ seed);
    return (float)(h >> 8) * (1.0f / 16777216.0f);
}

/* GLSL's mix(a, b, t): a + (b - a) t. */
static float mixf(float a, float b, float t)
{
    return a + (b - a) * t;
}

/* GLSL's smoothstep: 0 below a, 1 above b, a smooth S between. */
static float smoothf(float a, float b, float x)
{
    const float t = SDL_clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/* VALUE NOISE: the eight corners of the cube round 'q' blended with a
 * smooth curve (no crease where cubes meet). 0..1. */
static float value_noise(float qx, float qy, float qz, Uint32 seed)
{
    const float fx = SDL_floorf(qx), fy = SDL_floorf(qy), fz = SDL_floorf(qz);
    const int ix = (int)fx, iy = (int)fy, iz = (int)fz;
    const float tx = qx - fx, ty = qy - fy, tz = qz - fz;
    const float ux = tx * tx * (3.0f - 2.0f * tx), uy = ty * ty * (3.0f - 2.0f * ty), uz = tz * tz * (3.0f - 2.0f * tz);
    const float x00 = mixf(corner(ix, iy, iz, seed), corner(ix + 1, iy, iz, seed), ux);
    const float x10 = mixf(corner(ix, iy + 1, iz, seed), corner(ix + 1, iy + 1, iz, seed), ux);
    const float x01 = mixf(corner(ix, iy, iz + 1, seed), corner(ix + 1, iy, iz + 1, seed), ux);
    const float x11 = mixf(corner(ix, iy + 1, iz + 1, seed), corner(ix + 1, iy + 1, iz + 1, seed), ux);
    return mixf(mixf(x00, x10, uy), mixf(x01, x11, uy), uz);
}

/* Up to 'most' octaves added round 0.5, each twice as fine and GAIN times
 * as strong, the last one faded in by the fraction of 'octaves' (1 at
 * least: the first is always whole); each octave its own seed and shifted
 * a little, so the corners of one never sit on another's. The first octave
 * also BENDS the rest (a "domain warp": the finer ones are read WARP cells
 * aside, one way where it is high, the other where it is low), so the
 * weather swirls and a cloud's edge is not a blob's. */
static float fbm(float qx, float qy, float qz, float octaves, int most, Uint32 seed)
{
    const float warp = value_noise(qx, qy, qz, seed) - 0.5f;
    float sum = 0.5f * warp, amp = 0.5f * GAIN;
    qx = qx * 2.0f + 0.37f + warp * WARP;
    qy = qy * 2.0f + 0.71f - warp * WARP;
    qz = qz * 2.0f + 0.13f + warp * WARP;
    for (int o = 1; o < most; o++) {
        const float w = SDL_clamp(octaves - (float)o, 0.0f, 1.0f);
        if (w <= 0.0f) break;
        sum += amp * w * (value_noise(qx, qy, qz, seed + (Uint32)o) - 0.5f);
        qx = qx * 2.0f + 0.37f;
        qy = qy * 2.0f + 0.71f;
        qz = qz * 2.0f + 0.13f;
        amp *= GAIN;
    }
    return 0.5f + sum * CONTRAST;
}

/* The wind's slide, in noise cells (the shader's clouds_drift.xyz): in
 * doubles, so a long clock keeps its digits until it is a float. */
static Vec3 drift(const Depth3Clouds *c, float time)
{
    const double k = (double)time / (double)SDL_max(c->scale, 1.0f);
    return vec3((float)((double)c->wind.x * k), (float)((double)c->wind.y * k), (float)((double)c->wind.z * k));
}

/* The weather's share of cloud above 'dir' (the shader's clouds_share):
 * the cover, moved up or down by the weather's noise, less as the cover
 * nears 1 (an overcast sky is overcast everywhere). */
static float share(const Depth3Clouds *c, float radius, Vec3 dir, Vec3 d, float octaves)
{
    const float freq = radius / SDL_max(c->scale, 1.0f);   /* weather cells across the planet's radius */
    const float n = fbm(dir.x * freq + d.x, dir.y * freq + d.y, dir.z * freq + d.z,
                        SDL_clamp(octaves, 1.0f, (float)DEPTH3_CLOUDS_WEATHER_OCTAVES), DEPTH3_CLOUDS_WEATHER_OCTAVES,
                        c->seed & 0xFFFFFFu);
    const float cover = SDL_min(c->cover, 1.0f);
    return SDL_clamp(cover + (n - 0.5f) * SPREAD * (1.0f - cover * cover * cover), 0.0f, 1.0f);
}

/* The clouds themselves where the weather's share is 'k' (the shader's
 * clouds_detail): their own noise, 'puffs' octaves of it, above the
 * threshold that lets a share k through; with none, k itself. */
static float detail(const Depth3Clouds *c, float radius, Vec3 dir, Vec3 d, float k, float puffs)
{
    if (puffs <= 0.0f || k <= 0.0f || k >= 1.0f) return k;
    const float x = k - 0.5f;
    const float t = PUFF_MID - PUFF_TILT * x - PUFF_BEND * x * x * x;
    const float freq = radius / SDL_max(c->cell, 1.0f);    /* the clouds' cells across the radius */
    const float ratio = SDL_max(c->scale, 1.0f) / SDL_max(c->cell, 1.0f);   /* the slide, in their cells */
    const float n = fbm(dir.x * freq + d.x * ratio, dir.y * freq + d.y * ratio, dir.z * freq + d.z * ratio,
                        SDL_max(puffs, 1.0f), DEPTH3_CLOUDS_OCTAVES - DEPTH3_CLOUDS_WEATHER_OCTAVES,
                        (c->seed & 0xFFFFFFu) ^ PUFF_SEED);
    return mixf(k, smoothf(t - EDGE_OUT, t + EDGE, n), SDL_min(puffs, 1.0f));
}

float depth3_clouds_share(const Depth3Clouds *clouds, float radius, Vec3 dir, float time, float octaves)
{
    if (!clouds->on || !(clouds->cover > 0.0f)) return 0.0f;
    return share(clouds, radius, dir, drift(clouds, time), octaves);
}

float depth3_clouds_cover(const Depth3Clouds *clouds, float radius, Vec3 dir, float time, float octaves)
{
    if (!clouds->on || !(clouds->cover > 0.0f)) return 0.0f;
    const Vec3 d = drift(clouds, time);
    const float o = SDL_clamp(octaves, 1.0f, (float)DEPTH3_CLOUDS_OCTAVES);
    return detail(clouds, radius, dir, d, share(clouds, radius, dir, d, o), o - (float)DEPTH3_CLOUDS_WEATHER_OCTAVES);
}

float depth3_clouds_density(float cover, float height)
{
    const float top = LOW_TOP + (1.0f - LOW_TOP) * cover;
    return cover * cover * smoothf(0.0f, 0.12f, height) * (1.0f - smoothf(top - 0.25f, top, height));
}

/* The direction of 'p' (from the planet's centre) in the planet's frame:
 * its parts along the planet's three axes (the world's own when unset). */
static Vec3 planet_dir(const Depth3Clouds *c, Vec3 p)
{
    const Vec3 d = vec3_normalise(p, vec3(0.0f, 1.0f, 0.0f));
    const bool unset = vec3_dot(c->axis_x, c->axis_x) == 0.0f && vec3_dot(c->axis_y, c->axis_y) == 0.0f;
    if (unset) return d;
    return vec3(vec3_dot(d, c->axis_x), vec3_dot(d, c->axis_y), vec3_dot(d, c->axis_z));
}

static bool deck_on(const Depth3Air *air)
{
    return air != NULL && air->radius > 0.0f && air->clouds.on && air->clouds.top > air->clouds.base;
}

float depth3_clouds_cover_at(const Depth3Air *air, Vec3 point, float time)
{
    if (!deck_on(air)) return 0.0f;
    const Vec3 p = vec3_sub(point, air->centre);
    return depth3_clouds_cover(&air->clouds, air->radius, planet_dir(&air->clouds, p), time, (float)DEPTH3_CLOUDS_OCTAVES);
}

float depth3_clouds_sun(const Depth3Air *air, Vec3 point, Vec3 sun_dir, float time)
{
    if (!deck_on(air) || !(air->clouds.cover > 0.0f)) return 1.0f;
    /* Where the ray towards the sun leaves the sphere through the deck's
     * middle (the point is inside it: the far root), in doubles. */
    const DVec3 o = dvec3_sub(dvec3_from_vec3(point), dvec3_from_vec3(air->centre));
    const double mid = (double)air->radius + 0.5 * ((double)air->clouds.base + (double)air->clouds.top);
    const double lo = dvec3_length(o);
    if (lo >= mid) return 1.0f;
    const DVec3 s = dvec3_normalise(dvec3_from_vec3(sun_dir), dvec3(0.0, 1.0, 0.0));
    const double b = dvec3_dot(o, s);
    const double t = -b + SDL_sqrt(SDL_max(b * b - (lo - mid) * (lo + mid), 0.0));
    const DVec3 at = dvec3_add(o, dvec3_scale(s, t));
    const Vec3 p = vec3((float)at.x, (float)at.y, (float)at.z);
    const float c = depth3_clouds_cover(&air->clouds, air->radius, planet_dir(&air->clouds, p), time, SHADOW_OCTAVES);
    return 1.0f - SDL_clamp(air->clouds.shadow, 0.0f, 1.0f) * smoothf(0.0f, SHADOW_FULL, c);
}

/* Where a ray from 'o' (from the centre) along 'd' (length 1) meets a
 * sphere of radius 'rad': '*t0' near, '*t1' far; false when it misses. The
 * shader's air_sphere, in floats: (|o| - rad)(|o| + rad), not o.o - rad^2,
 * whose two big squares would cancel each other's digits. */
static bool sphere(Vec3 o, Vec3 d, float rad, float *t0, float *t1)
{
    const float b = vec3_dot(o, d), lo = vec3_length(o);
    const float disc = b * b - (lo - rad) * (lo + rad);
    if (disc < 0.0f) return false;
    const float root = SDL_sqrtf(disc);
    *t0 = -b - root;
    *t1 = -b + root;
    return true;
}

bool depth3_clouds_segment(const Depth3Air *air, Vec3 eye, Vec3 dir, float t_end, float *t0, float *t1)
{
    *t0 = *t1 = 0.0f;
    if (!deck_on(air)) return false;
    const Vec3 o = vec3_sub(eye, air->centre);
    const float base = air->radius + SDL_max(air->clouds.base, 0.0f), top = air->radius + air->clouds.top;
    float top0, top1, base0 = 1.0f, base1 = -1.0f, ground0, ground1;
    if (!sphere(o, dir, top, &top0, &top1) || top1 <= 0.0f) return false;   /* missed, or behind the eye */
    const bool meets_base = sphere(o, dir, base, &base0, &base1);
    float near, far;
    if (vec3_length(o) < base) {   /* under the deck: up through its base, out through its top */
        near = base1;
        far = top1;
    } else {                       /* in it or above it: down to its base if the ray meets it, else out */
        near = SDL_max(top0, 0.0f);
        far = meets_base && base0 > 0.0f ? base0 : top1;
    }
    if (sphere(o, dir, air->radius, &ground0, &ground1) && ground0 > 0.0f) far = SDL_min(far, ground0);
    far = SDL_min(far, t_end);
    if (!(near < far)) return false;
    *t0 = near;
    *t1 = far;
    return true;
}

/* ---- The pass's side (depth3d_internal.h) ------------------------------------------ */

static void set4(float row[4], float x, float y, float z, float w)
{
    row[0] = x; row[1] = y; row[2] = z; row[3] = w;
}

void depth3_clouds_uniforms(const Depth3Scene *s, Depth3FragmentUniforms *u)
{
    const Depth3Air *a = &s->air;
    if (!deck_on(a)) return;   /* the rows stay zero: no deck */
    const Depth3Clouds *c = &a->clouds;
    const Vec3 d = drift(c, s->time);
    /* One pixel's angle: the view's width over the 1920 game pixels across
     * (a real picture larger than that has smaller pixels: the octaves then
     * stop a little early, which costs nothing to see). */
    const float pixel = 2.0f * SDL_tanf(s->fov_x * 0.5f) / 1920.0f;
    set4(u->clouds_shape, SDL_clamp(c->cover, 0.0f, 1.0f), a->radius + SDL_max(c->base, 0.0f), a->radius + c->top,
         SDL_max(c->density, 0.0f));
    set4(u->clouds_noise, a->radius / SDL_max(c->scale, 1.0f), SDL_max(c->scale, 1.0f), SDL_max(c->finest, 1.0f),
         (float)(c->seed & 0xFFFFFFu));
    set4(u->clouds_drift, d.x, d.y, d.z, pixel);
    set4(u->clouds_light, SDL_max(c->light.r, 0.0f), SDL_max(c->light.g, 0.0f), SDL_max(c->light.b, 0.0f),
         SDL_clamp(c->shadow, 0.0f, 1.0f));
    set4(u->clouds_sky, SDL_max(c->stars, 0.0f), SDL_max(c->glow, 0.0f), 1.0f, 0.0f);
    /* The clouds' own cells, in the axes' spare w slots (engine_clouds3d.glsl names them). */
    const float cell = SDL_max(c->cell, 1.0f);
    const bool unset = vec3_dot(c->axis_x, c->axis_x) == 0.0f && vec3_dot(c->axis_y, c->axis_y) == 0.0f;
    const Vec3 ax = unset ? vec3(1.0f, 0.0f, 0.0f) : c->axis_x;
    const Vec3 ay = unset ? vec3(0.0f, 1.0f, 0.0f) : c->axis_y;
    const Vec3 az = unset ? vec3(0.0f, 0.0f, 1.0f) : c->axis_z;
    set4(u->clouds_axis_x, ax.x, ax.y, ax.z, cell);
    set4(u->clouds_axis_y, ay.x, ay.y, ay.z, a->radius / cell);
    set4(u->clouds_axis_z, az.x, az.y, az.z, SDL_max(c->scale, 1.0f) / cell);
    u->air[1] = 0.0f;   /* the ground sky's own flat layer and its shadows: the deck replaces them */
}
