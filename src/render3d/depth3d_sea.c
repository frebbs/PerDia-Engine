/* =============================================================================
 * render3d/depth3d_sea.c: a planet's sea in the lit pass (see depth3d_sea.h)
 *
 * Two halves. The PURE half is the shader's arithmetic on the CPU: the
 * height above the sea level, the near mesh chosen for the eye's height,
 * the hand-over between the mesh and the shading, the shoreline and the
 * waves' normal per pixel (assets/shaders/engine_sea3d.glsl does the same
 * on the GPU: change the two together). The PASS half keeps the frame's
 * block of numbers for the lit fragment shader (struct Depth3SeaPass, made
 * once by depth3_sea_init) and pushes it with the pass's own
 * (depth3_sea_bind). The near mesh itself is the water's
 * (render3d/depth3d_water.h): depth3_sea_draw only queues it.
 * ============================================================================= */
#include "render3d/depth3d_sea.h"
#include "render3d/depth3d_sea_internal.h"
#include "render3d/depth3d_water_internal.h"   /* the waves now (their phases in double), the phases' origin */

#include <stddef.h>   /* offsetof */
#include <SDL3/SDL.h>
#include "render3d/dvec3.h"

/* The near mesh's numbers. */
static const float CELL_HEIGHTS = 64.0f;     /* ring 0's cell doubles while the eye is higher than this many cells */
static const float MAX_CELL     = 256.0f;    /* metres: the coarsest ring 0 cell */
static const float CURVE_ERROR  = 0.05f;     /* metres: the most the mesh's parabola may stand off the sphere */
static const float MIN_REACH    = 1000.0f;   /* metres: the mesh reaches at least this far ... */
static const float HORIZON_OVER = 1.25f;     /* ... and this far past the horizon */
static const float FADE_START   = 0.6f;      /* the mesh fades out from this share of its reach */
static const float COVER        = 0.05f;     /* metres of water over which the sea's look comes in at the coast */
static const float PIXEL_WHOLE  = 8.0f;      /* a wave is whole while this many pixels long ... */
static const float PIXEL_GONE   = 4.0f;      /* ... and gone at this many (the water's pixel shader's) */
static const float TIME_WRAP    = 3600.0f;   /* seconds: the foam's drift wraps every hour */
static const float RAISED       = 0.5f;      /* metres above the sea over which raised water takes the whole surface
                                              * (the shader's SEA_RAISED) */
/* The near mesh's SANITY bounds (depth3_sea_near_sane): a mesh outside them
 * is refused, never drawn. */
static const float MIN_CELL     = 0.05f;     /* metres: the finest ring 0 cell */
static const float OFF_TOP      = 100000.0f; /* metres: the most the eye may stand off the world's top (x, z) */
static const float MAX_LEVEL    = 1.0e7f;    /* metres: the most the sea level may lie from the world's origin */
static const float MAX_FADE     = 1.0e6f;    /* metres: the farthest a fade may reach */

/* ---- The block Sea (engine_sea3d.glsl, member for member; std140: all vec4) ------------ */

typedef struct SeaUniforms {
    float foot[4];      /* xyz: the sea level under the eye, w: the radius (0: no sea) */
    float up[4];        /* xyz: up there (length 1), w: the waves */
    float origin[4];    /* x, y: the waves' origin (world x, z), z: seconds (wrapped), w: storm */
    float wave_a[DEPTH3_WATER_MAX_WAVES][4];   /* as the water's: xy way, z k, w phase now */
    float wave_b[DEPTH3_WATER_MAX_WAVES][4];   /* x amplitude, y sideways, z length */
    float shallow[4];   /* rgb, a: colour depth (metres) */
    float deep[4];      /* rgb, a: clarity (metres) */
    float foam[4];      /* rgb, a: the shore foam's depth (metres) */
    float sky_h[4];     /* rgb: the sky's horizon by day, a: the wet sand's height (metres) */
    float sky_z[4];     /* rgb: its zenith, a: roughness */
    float hand[4];      /* x, y: the mesh's fade (0, 0: no mesh), z: gloss, w: raised water's share of the waves */
    float lake_shallow[4];   /* raised water's: rgb, a: colour depth (metres) */
    float lake_deep[4];      /* rgb, a: clarity (metres) */
} SeaUniforms;
#define SEA_ROW(member, row) _Static_assert(offsetof(SeaUniforms, member) == (row) * 16, "engine_sea3d.glsl, block Sea: " #member)
_Static_assert(sizeof(SeaUniforms) == 27 * 16, "engine_sea3d.glsl, block Sea: 432 bytes");
SEA_ROW(foot, 0);      SEA_ROW(up, 1);      SEA_ROW(origin, 2);  SEA_ROW(wave_a, 3); SEA_ROW(wave_b, 11);
SEA_ROW(shallow, 19);  SEA_ROW(deep, 20);   SEA_ROW(foam, 21);   SEA_ROW(sky_h, 22); SEA_ROW(sky_z, 23);
SEA_ROW(hand, 24);     SEA_ROW(lake_shallow, 25);                SEA_ROW(lake_deep, 26);
#undef SEA_ROW

/* The pass's sea: this frame's block. Private: depth3d.h only names the struct. */
struct Depth3SeaPass {
    SeaUniforms frame;   /* filled by depth3_sea_draw; pushed while d->sea_count is 1 */
};

static void set4(float *out, float a, float b, float c, float e)
{
    out[0] = a; out[1] = b; out[2] = c; out[3] = e;
}

/* 'a' to 'b' by 't' (rgb; a is 1). */
static Color colour_mix(Color a, Color b, float t)
{
    return (Color){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1.0f };
}

/* 'a' to 'b' metres by 't', each held at 0.01 m at least (as the block's). */
static float lerp_metres(float a, float b, float t)
{
    const float lo = SDL_max(a, 0.01f), hi = SDL_max(b, 0.01f);
    return lo + (hi - lo) * t;
}

static float smooth(float a, float b, float x)
{
    if (!(b > a)) return x < a ? 0.0f : 1.0f;
    const float t = SDL_clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/* ---- The pure half --------------------------------------------------------------------- */

void depth3_sea_default(Depth3Sea *sea, Vec3 centre, float radius)
{
    SDL_memset(sea, 0, sizeof *sea);   /* every byte, padding too */
    sea->centre = centre;
    sea->radius = radius > 0.0f ? radius : 0.0f;
    depth3_water_default(&sea->water);
    depth3_water_sea(&sea->water, 0.3f, 0.0f);
    sea->water.foam = (Color){ 0.92f, 0.94f, 0.95f, 1.0f };
    sea->water.gloss = 900.0f;
    sea->shallow = (Color){ 0.07f, 0.36f, 0.36f, 1.0f };
    sea->deep = (Color){ 0.004f, 0.024f, 0.055f, 1.0f };
    sea->colour_depth = 30.0f;
    sea->clarity = 12.0f;
    sea->shore_foam = 0.5f;
    sea->wet_sand = 0.4f;
    sea->roughness = 0.002f;
    sea->sky_horizon = (Color){ 0.62f, 0.74f, 0.90f, 1.0f };
    sea->sky_zenith = (Color){ 0.16f, 0.33f, 0.72f, 1.0f };
    sea->near_top = 4000.0f;
    sea->near_reach = 20000.0f;
    sea->raised_waves = 0.15f;   /* TUNED: a lake's ripples, not the sea's swell */
    /* TUNED by eye on alpine lakes from the air: olive-green shallows, a dark
     * blue-green deep body, murkier than the sea (Secchi depths of a few metres). */
    sea->lake_shallow = (Color){ 0.10f, 0.19f, 0.13f, 1.0f };
    sea->lake_deep = (Color){ 0.035f, 0.100f, 0.110f, 1.0f };
    sea->lake_colour_depth = 12.0f;
    sea->lake_clarity = 5.0f;
}

/* The way up at the sea level under 'eye', in double (length 1). */
static DVec3 up_under(const Depth3Sea *sea, Vec3 eye)
{
    const DVec3 c = dvec3_from_vec3(sea->centre);
    return dvec3_normalise(dvec3_sub(dvec3_from_vec3(eye), c), dvec3(0.0, 1.0, 0.0));
}

float depth3_sea_altitude(const Depth3Sea *sea, Vec3 eye, Vec3 p)
{
    if (!(sea->radius > 0.0f)) return 0.0f;
    const double r = (double)sea->radius;
    const DVec3 n = up_under(sea, eye);
    const DVec3 foot = dvec3_add(dvec3_from_vec3(sea->centre), dvec3_scale(n, r));
    const DVec3 q = dvec3_sub(dvec3_from_vec3(p), foot);
    /* |q + R n|^2 - R^2 = |q|^2 + 2 R (q . n), over |q + R n| + R: no big
     * numbers taken from each other, so nothing is lost near the eye. */
    const double from_centre = dvec3_length(dvec3_add(q, dvec3_scale(n, r)));
    return (float)((dvec3_dot(q, q) + 2.0 * r * dvec3_dot(q, n)) / (from_centre + r));
}

static bool finite_f(float x)
{
    return !SDL_isnanf(x) && !SDL_isinff(x);
}

/* A double that is finite and fits a float (a larger one turned into a float is undefined). */
static bool float_sized(double x)
{
    return !SDL_isnan(x) && SDL_fabs(x) < 1e30;
}

static bool finite_v(Vec3 v)
{
    return finite_f(v.x) && finite_f(v.y) && finite_f(v.z);
}

bool depth3_sea_near_sane(const Depth3Water *w)
{
    if (!finite_f(w->level) || SDL_fabsf(w->level) > MAX_LEVEL) return false;
    if (!finite_f(w->curve_radius) || w->curve_radius < 0.0f) return false;
    if (!finite_f(w->cell) || w->cell < MIN_CELL || w->cell > MAX_CELL) return false;
    if (w->rings < 1 || w->rings > DEPTH3_TERRAIN_MAX_RINGS) return false;
    if (!finite_f(w->fade_from) || !finite_f(w->fade_to) || w->fade_from < 0.0f || w->fade_to > MAX_FADE) return false;
    if (w->fade_from > w->fade_to) return false;
    if (w->wave_count < 0 || w->wave_count > DEPTH3_WATER_MAX_WAVES) return false;
    for (int i = 0; i < w->wave_count; i++) {
        const Depth3Wave *v = &w->waves[i];
        if (!finite_f(v->length) || !finite_f(v->amplitude) || !finite_f(v->angle) || !finite_f(v->speed) ||
            !finite_f(v->steepness)) {
            return false;
        }
    }
    return true;
}

/* Whether 'sea' wants a near mesh for an eye at 'eye' (its height in
 * '*height'): a sea, an eye of finite numbers, not above near_top. */
static bool near_wanted(const Depth3Sea *sea, Vec3 eye, float *height)
{
    if (!(sea->radius > 0.0f) || !finite_f(sea->radius) || !finite_v(sea->centre) || !finite_v(eye)) return false;
    *height = SDL_max(depth3_sea_altitude(sea, eye, eye), 0.0f);
    return finite_f(*height) && *height <= sea->near_top;
}

bool depth3_sea_near(const Depth3Sea *sea, Vec3 eye, Depth3Water *out)
{
    float height = 0.0f;
    if (!near_wanted(sea, eye, &height)) return false;
    /* The mesh is laid round the world's top (the planet's centre below
     * the origin): an eye far off it would get a mesh that is not the sea. */
    if (SDL_fabsf(eye.x - sea->centre.x) > OFF_TOP || SDL_fabsf(eye.z - sea->centre.z) > OFF_TOP) return false;
    Depth3Water w = sea->water;   /* a copy: the sea's own stays as it is */
    float cell = SDL_clamp(sea->water.cell, MIN_CELL, MAX_CELL);
    if (!finite_f(cell)) cell = MIN_CELL;   /* a NaN passes through SDL_clamp (both its tests are false) */
    while (cell * CELL_HEIGHTS < height && cell < MAX_CELL) cell *= 2.0f;   /* a power of two times the sea's own */
    const double r = (double)sea->radius;
    const float horizon = (float)SDL_sqrt(2.0 * r * (double)height + (double)height * (double)height);
    /* The parabola's error is distance^4 / (8 R^3): kept under CURVE_ERROR. */
    const float curve = (float)SDL_pow(8.0 * r * r * r * (double)CURVE_ERROR, 0.25);
    const float reach = SDL_min(SDL_min(SDL_max(horizon * HORIZON_OVER, MIN_REACH), sea->near_reach), curve);
    int rings = 1;   /* ring k reaches GRID / 2 cells of 2^k x cell from the eye */
    while (rings < DEPTH3_TERRAIN_MAX_RINGS && (float)(DEPTH3_TERRAIN_GRID / 2) * cell * (float)(1 << (rings - 1)) < reach) rings++;
    w.level = sea->centre.y + sea->radius;
    w.curve_radius = sea->radius;
    w.curve_fixed = true;   /* the sphere's top is the world's, not the eye's: the level is right however far off it the eye is */
    w.curve_x = sea->centre.x;
    w.curve_z = sea->centre.z;
    w.cell = cell;
    w.rings = rings;
    w.shore = NULL;
    w.surface_only = true;
    w.fade_from = reach * FADE_START;
    w.fade_to = reach;
    if (!depth3_sea_near_sane(&w)) return false;   /* the last gate: nothing out of bounds is ever drawn */
    *out = w;
    return true;
}

float depth3_sea_handover(float fade_from, float fade_to, float dist, float water)
{
    if (!(fade_to > 0.0f)) return 1.0f;   /* no mesh: the shading draws the surface everywhere */
    return SDL_max(smooth(fade_from, fade_to, dist), smooth(0.0f, RAISED, SDL_fabsf(water)));
}

Depth3SeaRaised depth3_sea_raised(const Depth3Sea *sea, float water)
{
    const float raised = smooth(0.0f, RAISED, SDL_fabsf(water));
    const float calm = SDL_clamp(sea->raised_waves, 0.0f, 1.0f);
    return (Depth3SeaRaised){
        .waves = 1.0f + (calm - 1.0f) * raised, .foam = 1.0f - raised,
        .shallow = colour_mix(sea->shallow, sea->lake_shallow, raised),
        .deep = colour_mix(sea->deep, sea->lake_deep, raised),
        .colour_depth = lerp_metres(sea->colour_depth, sea->lake_colour_depth, raised),
        .clarity = lerp_metres(sea->clarity, sea->lake_clarity, raised),
    };
}

Vec3 depth3_sea_surface_point(const Depth3Sea *sea, Vec3 eye, Vec3 p, float water)
{
    const float depth = water - depth3_sea_altitude(sea, eye, p);
    const float eye_alt = depth3_sea_altitude(sea, eye, eye) - water;
    if (!(sea->radius > 0.0f) || !(depth > 0.0f) || !(eye_alt > 0.0f)) return p;
    /* The altitude falls linearly along the line from the eye (eye_alt above)
     * to p (depth below): it is 0 at the share depth / (eye_alt + depth) of
     * the way back from p. */
    return vec3_add(p, vec3_scale(vec3_sub(eye, p), depth / (eye_alt + depth)));
}

Depth3SeaShore depth3_sea_shore(const Depth3Sea *sea, float altitude)
{
    const float depth = -altitude;
    Depth3SeaShore s;
    s.water = smooth(0.0f, COVER, depth);
    s.foam = depth > 0.0f ? s.water * (1.0f - smooth(0.0f, SDL_max(sea->shore_foam, 1e-3f), depth)) : 0.0f;
    s.wet = altitude > 0.0f ? 1.0f - smooth(0.0f, SDL_max(sea->wet_sand, 1e-3f), altitude) : 1.0f;
    return s;
}

Vec3 depth3_sea_normal(const Depth3Sea *sea, Vec3 eye, float x, float z, double time, float pixel, float *lost)
{
    const float ox = depth3_water_origin(eye.x), oz = depth3_water_origin(eye.z);
    Depth3WaterWaveNow now[DEPTH3_WATER_MAX_WAVES];
    const int n = depth3_water_waves_now(&sea->water, time, ox, oz, now);
    const float px = SDL_max(pixel, 1e-4f);
    float nx = 0.0f, ny = 1.0f, nz = 0.0f, gone = 0.0f;
    for (int i = 0; i < n; i++) {
        const float f = SDL_clamp((now[i].length / px - PIXEL_GONE) / (PIXEL_WHOLE - PIXEL_GONE), 0.0f, 1.0f);
        const float t = now[i].k * (now[i].dir_x * (x - ox) + now[i].dir_z * (z - oz)) + now[i].phase;
        const float c = SDL_cosf(t), s = SDL_sinf(t);
        nx -= now[i].dir_x * now[i].k * now[i].amplitude * c * f;
        nz -= now[i].dir_z * now[i].k * now[i].amplitude * c * f;
        ny -= now[i].k * now[i].horizontal * s * f;
        const float slope = now[i].k * now[i].amplitude;
        gone += (1.0f - f) * slope * slope;
    }
    if (lost != NULL) *lost = gone;
    return vec3_normalise(vec3(nx, ny, nz), vec3(0.0f, 1.0f, 0.0f));
}

/* ---- The pass half --------------------------------------------------------------------- */

void depth3_sea_shutdown(Depth3 *d)
{
    SDL_free(d->sea);   /* safe on NULL */
    d->sea = NULL;
    d->sea_count = 0;
}

bool depth3_sea_init(Depth3 *d)
{
    if (d->collecting) return true;   /* headless: draws are only counted */
    if (!depth3_water_init(d)) return false;
    if (d->sea != NULL) return true;
    d->sea = SDL_calloc(1, sizeof *d->sea);   /* once: freed by depth3_sea_shutdown */
    if (d->sea == NULL) {
        SDL_Log("depth3: the sea's numbers could not be made");
        return false;
    }
    return true;
}

/* The block for 'sea' seen from 'eye' at 'time', the near mesh 'near' (NULL: none). */
static void fill_block(SeaUniforms *u, const Depth3Sea *sea, Vec3 eye, double time, const Depth3Water *near)
{
    SDL_memset(u, 0, sizeof *u);
    const DVec3 n = up_under(sea, eye);
    const DVec3 foot = dvec3_add(dvec3_from_vec3(sea->centre), dvec3_scale(n, (double)sea->radius));
    const float ox = depth3_water_origin(eye.x), oz = depth3_water_origin(eye.z);
    Depth3WaterWaveNow now[DEPTH3_WATER_MAX_WAVES];
    const int waves = depth3_water_waves_now(&sea->water, time, ox, oz, now);
    for (int i = 0; i < waves; i++) {
        set4(u->wave_a[i], now[i].dir_x, now[i].dir_z, now[i].k, now[i].phase);
        set4(u->wave_b[i], now[i].amplitude, now[i].horizontal, now[i].length, 0.0f);
    }
    if (!float_sized(foot.x) || !float_sized(foot.y) || !float_sized(foot.z) || !finite_f(sea->radius)) {
        SDL_memset(u, 0, sizeof *u);   /* numbers the shader cannot use: no sea this frame (radius 0) */
        return;
    }
    set4(u->foot, (float)foot.x, (float)foot.y, (float)foot.z, sea->radius);
    set4(u->up, (float)n.x, (float)n.y, (float)n.z, (float)waves);
    set4(u->origin, ox, oz, (float)SDL_fmod(time, (double)TIME_WRAP), SDL_clamp(sea->water.storm, 0.0f, 1.0f));
    set4(u->shallow, sea->shallow.r, sea->shallow.g, sea->shallow.b, SDL_max(sea->colour_depth, 0.01f));
    set4(u->deep, sea->deep.r, sea->deep.g, sea->deep.b, SDL_max(sea->clarity, 0.01f));
    set4(u->foam, sea->water.foam.r, sea->water.foam.g, sea->water.foam.b, SDL_max(sea->shore_foam, 1e-3f));
    set4(u->sky_h, sea->sky_horizon.r, sea->sky_horizon.g, sea->sky_horizon.b, SDL_max(sea->wet_sand, 1e-3f));
    set4(u->sky_z, sea->sky_zenith.r, sea->sky_zenith.g, sea->sky_zenith.b, SDL_max(sea->roughness, 1e-5f));
    set4(u->hand, near != NULL ? near->fade_from : 0.0f, near != NULL ? near->fade_to : 0.0f,
         SDL_clamp(sea->water.gloss, 1.0f, 4000.0f), SDL_clamp(sea->raised_waves, 0.0f, 1.0f));
    set4(u->lake_shallow, sea->lake_shallow.r, sea->lake_shallow.g, sea->lake_shallow.b, SDL_max(sea->lake_colour_depth, 0.01f));
    set4(u->lake_deep, sea->lake_deep.r, sea->lake_deep.g, sea->lake_deep.b, SDL_max(sea->lake_clarity, 0.01f));
}

void depth3_sea_draw(Depth3 *d, const Depth3Sea *sea, Vec3 eye, double time)
{
    if (!d->in_frame || d->sea_count >= DEPTH3_MAX_SEAS || (!d->collecting && d->sea == NULL) || !(sea->radius > 0.0f)) {
        d->instances_dropped++;
        return;
    }
    Depth3Water near;
    const bool has_near = depth3_sea_near(sea, eye, &near);
    float height = 0.0f;
    if (!has_near && near_wanted(sea, eye, &height)) {
        /* Wanted but refused (its numbers out of depth3_sea_near_sane's
         * bounds): the shading alone draws the sea; said once a pass. */
        if (d->sea_refused++ == 0) {
            SDL_Log("depth3: the sea's near mesh was refused (eye %.1f %.1f %.1f, %.1f m up): its numbers are out of bounds",
                    (double)eye.x, (double)eye.y, (double)eye.z, (double)height);
        }
    }
    if (has_near) depth3_water_draw(d, &near, time);   /* one of the frame's DEPTH3_MAX_WATERS */
    if (!d->collecting) fill_block(&d->sea->frame, sea, eye, time, has_near ? &near : NULL);
    d->sea_count++;
}

void depth3_sea_bind(Depth3 *d, SDL_GPUCommandBuffer *cmd)
{
    static const SeaUniforms NONE;   /* static: zero-initialised, every byte (no sea) */
    const SeaUniforms *u = d->sea != NULL && d->sea_count > 0 ? &d->sea->frame : &NONE;
    SDL_PushGPUFragmentUniformData(cmd, 2, u, sizeof *u);
}
