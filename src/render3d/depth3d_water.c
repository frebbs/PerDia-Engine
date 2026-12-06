/* =============================================================================
 * render3d/depth3d_water.c: the water's CPU side (see depth3d_water.h): its
 * defaults, the sea for a storm amount, the ripples, and the waves'
 * arithmetic for the rules and for the tests
 *
 * Everything here is plain arithmetic, so the tests check it with no GPU.
 * The GPU side (the pipeline, the grid, the draws) is depth3d_water_gpu.c;
 * the vertex shader (assets/shaders/engine_water3d.glsl) places a vertex
 * exactly as depth3_water_vertex does here, and the two must be changed
 * together.
 *
 * THE INVERSE. A Gerstner wave moves a surface point sideways as well as
 * up, so the height "over (x, z)" belongs to the point that RESTS somewhere
 * else and is carried to (x, z). It is found by Newton's method: guess a
 * resting point (first (x, z) itself), see where the waves carry it and how
 * that place moves as the guess moves (the 2 x 2 matrix of slopes, worked
 * out exactly from the waves), and step the guess by the miss over that
 * slope. Each round roughly squares the error: four rounds are within a
 * fraction of a millimetre even in a storm with sharp crests.
 * ============================================================================= */
#include "render3d/depth3d_water.h"
#include "render3d/depth3d_water_internal.h"
#include "render3d/depth3d_terrain_internal.h"   /* the rings' morph: DEPTH3_TERRAIN_MORPH_START, _CELLS */

static const double TWO_PI = 6.283185307179586;
static const float  GRAVITY = 9.81f;   /* m/s^2: deep water's waves travel at sqrt(g / k) */

enum { INVERSE_ROUNDS = 4 };

/* ---- Set-up ------------------------------------------------------------------------- */

void depth3_water_default(Depth3Water *w)
{
    SDL_memset(w, 0, sizeof *w);   /* sizeof *w: the whole struct, its arrays too */
    w->level = 0.0f;
    w->deep = (Color){ 0.010f, 0.045f, 0.075f, 1.0f };
    w->shallow = (Color){ 0.06f, 0.26f, 0.27f, 1.0f };
    w->foam = (Color){ 0.90f, 0.93f, 0.95f, 1.0f };
    w->clarity = 4.0f;
    w->shore_foam = 0.6f;
    w->gloss = 600.0f;
    w->cell = 0.5f;
    w->curve_radius = 0.0f;
    w->curve_fixed = false;
    w->curve_x = w->curve_z = 0.0f;
    w->rings = 10;
    for (int i = 0; i < DEPTH3_WATER_MAX_RIPPLES; i++) w->ripples[i].start = -1e9;   /* long gone */
    depth3_water_sea(w, 0.25f, 0.0f);
}

void depth3_water_sea(Depth3Water *w, float storm, float wind_angle)
{
    /* Eight waves, each 0.62 times as long as the one before; their slopes
     * (k x amplitude) gentle in a calm, steep in a storm; turned a little
     * either side of the wind, the short ones more. */
    static const float SPREAD[DEPTH3_WATER_MAX_WAVES] = { 0.0f, 0.42f, -0.36f, 0.75f, -0.68f, 0.21f, -1.0f, 1.12f };
    const float s = SDL_clamp(storm, 0.0f, 1.0f);
    const float longest = 8.0f + 62.0f * s * s;   /* 8 m in a calm .. 70 m in a storm */
    const float slope = 0.035f + 0.075f * s;                 /* k x amplitude of each */
    float length = longest;
    for (int i = 0; i < DEPTH3_WATER_MAX_WAVES; i++) {
        Depth3Wave *v = &w->waves[i];
        v->angle = wind_angle + SPREAD[i] * (1.0f - 0.35f * s);
        v->length = length;
        v->amplitude = slope * length / (2.0f * SDL_PI_F) * (i == 0 ? 1.0f : 0.8f);
        v->speed = 0.0f;   /* deep water's own */
        v->steepness = 0.35f + 0.55f * s;
        length *= 0.62f;
    }
    w->wave_count = DEPTH3_WATER_MAX_WAVES;
    w->storm = s;
}

void depth3_water_ripple(Depth3Water *w, float x, float z, double time, float strength)
{
    const int at = SDL_clamp(w->ripple_next, 0, DEPTH3_WATER_MAX_RIPPLES - 1);
    w->ripples[at] = (Depth3WaterRipple){ x, z, time, SDL_clamp(strength, 0.0f, 1.0f) };
    w->ripple_next = (at + 1) % DEPTH3_WATER_MAX_RIPPLES;
}

/* ---- The waves now --------------------------------------------------------------------- */

float depth3_water_origin(float eye)
{
    return SDL_floorf(eye / DEPTH3_WATER_ORIGIN_STEP + 0.5f) * DEPTH3_WATER_ORIGIN_STEP;
}

int depth3_water_waves_now(const Depth3Water *w, double time, float ox, float oz, Depth3WaterWaveNow *out)
{
    const int count = SDL_clamp(w->wave_count, 0, DEPTH3_WATER_MAX_WAVES);
    int n = 0;
    for (int i = 0; i < count; i++) {
        const Depth3Wave *v = &w->waves[i];
        if (!(v->length > 0.0f) || v->amplitude == 0.0f) continue;
        const double k = TWO_PI / (double)v->length;
        const double speed = v->speed > 0.0f ? (double)v->speed : SDL_sqrt((double)GRAVITY / k);
        const float dx = SDL_sinf(v->angle), dz = SDL_cosf(v->angle);   /* a yaw: 0 is +z */
        /* The phase at the origin, in double and wrapped to one turn
         * (SDL_fmod keeps the sign: -2 pi .. 2 pi), so it is as exact after
         * hours as in the first second. */
        const double at_origin = k * ((double)dx * (double)ox + (double)dz * (double)oz) - k * speed * time;
        out[n++] = (Depth3WaterWaveNow){
            .dir_x = dx, .dir_z = dz, .k = (float)k, .phase = (float)SDL_fmod(at_origin, TWO_PI),
            .amplitude = v->amplitude, .horizontal = SDL_clamp(v->steepness, 0.0f, 1.0f) / ((float)k * (float)count),
            .length = v->length,
        };
    }
    return n;
}

float depth3_water_fade(float length, float cell, float dist)
{
    const float size = SDL_max(cell, dist / (float)DEPTH3_WATER_FADE_CELLS);   /* the ring's cell here */
    const float cells = length / size;
    return SDL_clamp((cells - DEPTH3_WATER_FADE_GONE) / (DEPTH3_WATER_FADE_FULL - DEPTH3_WATER_FADE_GONE), 0.0f, 1.0f);
}

/* The waves' move of the surface point resting at (px, pz): x, z sideways
 * and y up. 'fade_cell' > 0: each wave faded by its distance (Chebyshev)
 * from 'eye' as the vertex shader does; else all whole. */
static Vec3 displace(const Depth3WaterWaveNow *waves, int n, float ox, float oz, float px, float pz, float fade_cell, Vec3 eye)
{
    const float dist = SDL_max(SDL_fabsf(px - eye.x), SDL_fabsf(pz - eye.z));
    Vec3 d = vec3(0.0f, 0.0f, 0.0f);
    for (int i = 0; i < n; i++) {
        const Depth3WaterWaveNow *v = &waves[i];
        const float f = fade_cell > 0.0f ? depth3_water_fade(v->length, fade_cell, dist) : 1.0f;
        if (f <= 0.0f) continue;
        const float t = v->k * (v->dir_x * (px - ox) + v->dir_z * (pz - oz)) + v->phase;
        const float c = SDL_cosf(t), s = SDL_sinf(t);
        d.x += f * v->horizontal * v->dir_x * c;
        d.z += f * v->horizontal * v->dir_z * c;
        d.y += f * v->amplitude * s;
    }
    return d;
}

/* How the sideways move changes as the resting point moves: the slopes
 * d(move x)/dx (out[0]), d(move x)/dz = d(move z)/dx (out[1]), d(move z)/dz
 * (out[2]) at the point resting at (px, pz). The fade's own change with
 * distance is left out (it changes slowly). */
static void move_slopes(const Depth3WaterWaveNow *waves, int n, float ox, float oz, float px, float pz, float fade_cell, Vec3 eye,
                        float out[3])
{
    const float dist = SDL_max(SDL_fabsf(px - eye.x), SDL_fabsf(pz - eye.z));
    out[0] = out[1] = out[2] = 0.0f;
    for (int i = 0; i < n; i++) {
        const Depth3WaterWaveNow *v = &waves[i];
        const float f = fade_cell > 0.0f ? depth3_water_fade(v->length, fade_cell, dist) : 1.0f;
        const float t = v->k * (v->dir_x * (px - ox) + v->dir_z * (pz - oz)) + v->phase;
        const float s = -f * v->horizontal * v->k * SDL_sinf(t);   /* the derivative of cos is -sin */
        out[0] += s * v->dir_x * v->dir_x;
        out[1] += s * v->dir_x * v->dir_z;
        out[2] += s * v->dir_z * v->dir_z;
    }
}

/* The point resting where the waves carry it to (x, z) (see THE INVERSE). */
static void rest_point(const Depth3WaterWaveNow *waves, int n, float x, float z, float fade_cell, Vec3 eye, float *bx, float *bz)
{
    float px = x, pz = z;
    for (int r = 0; r < INVERSE_ROUNDS; r++) {
        const Vec3 d = displace(waves, n, x, z, px, pz, fade_cell, eye);   /* phases measured from (x, z) itself */
        const float miss_x = px + d.x - x, miss_z = pz + d.z - z;
        float m[3];
        move_slopes(waves, n, x, z, px, pz, fade_cell, eye, m);
        /* The 2 x 2 matrix [1 + m0, m1; m1, 1 + m2], inverted. Its
         * determinant stays above 0 while the surface does not fold; near
         * that, a plain step instead. */
        const float a = 1.0f + m[0], b = m[1], c = 1.0f + m[2];
        const float det = a * c - b * b;
        if (det > 0.05f) {
            px -= (c * miss_x - b * miss_z) / det;
            pz -= (a * miss_z - b * miss_x) / det;
        } else {
            px -= miss_x;
            pz -= miss_z;
        }
    }
    *bx = px;
    *bz = pz;
}

static float height_faded(const Depth3Water *w, float fade_cell, Vec3 eye, float x, float z, double time)
{
    Depth3WaterWaveNow waves[DEPTH3_WATER_MAX_WAVES];
    const int n = depth3_water_waves_now(w, time, x, z, waves);   /* measured from the point: small numbers */
    float bx, bz;
    rest_point(waves, n, x, z, fade_cell, eye, &bx, &bz);
    return w->level + displace(waves, n, x, z, bx, bz, fade_cell, eye).y;
}

float depth3_water_height_at(const Depth3Water *w, float x, float z, double time)
{
    return height_faded(w, 0.0f, vec3(x, 0.0f, z), x, z, time);
}

float depth3_water_height_seen(const Depth3Water *w, Vec3 eye, float x, float z, double time)
{
    return height_faded(w, SDL_max(w->cell, 1e-3f), eye, x, z, time);
}

Vec3 depth3_water_normal_at(const Depth3Water *w, float x, float z, double time)
{
    Depth3WaterWaveNow waves[DEPTH3_WATER_MAX_WAVES];
    const int n = depth3_water_waves_now(w, time, x, z, waves);
    float bx, bz;
    rest_point(waves, n, x, z, 0.0f, vec3(x, 0.0f, z), &bx, &bz);
    /* The slope of a Gerstner surface at the point resting at (bx, bz). */
    Vec3 up = vec3(0.0f, 1.0f, 0.0f);
    for (int i = 0; i < n; i++) {
        const Depth3WaterWaveNow *v = &waves[i];
        const float t = v->k * (v->dir_x * (bx - x) + v->dir_z * (bz - z)) + v->phase;
        const float c = SDL_cosf(t), s = SDL_sinf(t);
        up.x -= v->dir_x * v->k * v->amplitude * c;
        up.z -= v->dir_z * v->k * v->amplitude * c;
        up.y -= v->k * v->horizontal * s;
    }
    return vec3_normalise(up, vec3(0.0f, 1.0f, 0.0f));
}

/* ---- The rings and one vertex (the vertex shader's arithmetic) ------------------------- */

int depth3_water_rings(const Depth3Water *w, Vec3 eye, Depth3TerrainRing *out)
{
    /* The ground's ring arithmetic reads only the cell size and the levels
     * of its terrain: a stand-in with one level (the water reads none). */
    Depth3Terrain shape;
    SDL_memset(&shape, 0, sizeof shape);
    shape.texels = 1;
    shape.level_count = 1;
    shape.metres_per_texel = SDL_max(w->cell, 1e-3f);
    Depth3TerrainLook look;
    depth3_terrain_look_default(&look);
    look.rings = w->rings;
    return depth3_terrain_rings(&shape, &look, eye, out);
}

/* How far the waves of 'w' can move the surface from its calm place: up
 * or down ('*up', the amplitudes' sum) and sideways ('*side'). */
static void wave_reach(const Depth3Water *w, float *up, float *side)
{
    const int count = SDL_clamp(w->wave_count, 0, DEPTH3_WATER_MAX_WAVES);
    *up = 0.0f;
    *side = 0.0f;
    for (int i = 0; i < count; i++) {
        const Depth3Wave *v = &w->waves[i];
        if (!(v->length > 0.0f)) continue;
        *up += SDL_fabsf(v->amplitude);
        *side += SDL_clamp(v->steepness, 0.0f, 1.0f) * v->length / (2.0f * SDL_PI_F * (float)count);   /* H = steepness / (k n) */
    }
}

Vec2 depth3_water_curve_top(const Depth3Water *w, Vec3 eye)
{
    return w->curve_fixed ? vec2(w->curve_x, w->curve_z) : vec2(eye.x, eye.z);
}

void depth3_water_block_box(const Depth3Water *w, Vec3 eye, const Depth3TerrainRing *ring, int bx, int bz, Vec3 *lo, Vec3 *hi)
{
    float up, side;
    wave_reach(w, &up, &side);
    const float cells = (float)DEPTH3_TERRAIN_BLOCK_CELLS * ring->spacing;   /* metres a block a side */
    const float x0 = (float)ring->corner_x * ring->spacing + (float)bx * cells;
    const float z0 = (float)ring->corner_z * ring->spacing + (float)bz * cells;
    /* The curve drops the farthest corner most: (its distance from the curve's top)^2 / 2R. */
    const Vec2 top = depth3_water_curve_top(w, eye);
    const float fx = SDL_max(SDL_fabsf(x0 - top.x), SDL_fabsf(x0 + cells - top.x));
    const float fz = SDL_max(SDL_fabsf(z0 - top.y), SDL_fabsf(z0 + cells - top.y));
    const float drop = w->curve_radius > 0.0f ? (fx * fx + fz * fz) * 0.5f / w->curve_radius : 0.0f;
    const float wide = side + ring->spacing;   /* a morphed edge vertex is a cell's middle: up to one cell out */
    *lo = vec3(x0 - wide, w->level - up - drop, z0 - wide);
    *hi = vec3(x0 + cells + wide, w->level + up, z0 + cells + wide);
}

typedef struct WaterVertexMath {
    const Depth3WaterWaveNow *waves;
    int   n;
    float ox, oz;        /* the phases' origin */
    float spacing;       /* the ring's cell */
    float cell, level, curve;
    Vec3  eye;
    Vec2  top;           /* where the curve drops from (world x, z) */
} WaterVertexMath;

/* The surface point of lattice point (gx, gz): rested there, moved by the
 * faded waves, dropped by the curve at its resting place. */
static Vec3 own_point(const WaterVertexMath *m, int gx, int gz)
{
    const float px = (float)gx * m->spacing, pz = (float)gz * m->spacing;
    const Vec3 d = displace(m->waves, m->n, m->ox, m->oz, px, pz, m->cell, m->eye);
    const float ex = px - m->top.x, ez = pz - m->top.y;
    return vec3(px + d.x, m->level + d.y - m->curve * (ex * ex + ez * ez), pz + d.z);
}

/* The coarse ring's surface at a lattice point: on an odd one, the middle
 * of the coarse edge it lies on (as the ground's coarse_height). */
static Vec3 coarse_point(const WaterVertexMath *m, int gx, int gz)
{
    const int ox = gx & 1, oz = gz & 1;
    if (ox == 0 && oz == 0) return own_point(m, gx, gz);
    const Vec3 a = own_point(m, gx - ox, gz - oz), b = own_point(m, gx + ox, gz + oz);
    return vec3_scale(vec3_add(a, b), 0.5f);
}

Vec3 depth3_water_vertex(const Depth3Water *w, Vec3 eye, const Depth3TerrainRing *ring, int i, int j, double time)
{
    Depth3WaterWaveNow waves[DEPTH3_WATER_MAX_WAVES];
    const float ox = depth3_water_origin(eye.x), oz = depth3_water_origin(eye.z);
    const WaterVertexMath m = {
        waves, depth3_water_waves_now(w, time, ox, oz, waves), ox, oz, ring->spacing, SDL_max(w->cell, 1e-3f), w->level,
        w->curve_radius > 0.0f ? 0.5f / w->curve_radius : 0.0f, eye, depth3_water_curve_top(w, eye),
    };
    const int gx = ring->corner_x + i, gz = ring->corner_z + j;
    float morph = 0.0f;
    if (ring->morphs) {
        const float px = (float)gx * ring->spacing, pz = (float)gz * ring->spacing;
        const float cells = SDL_max(SDL_fabsf(px - eye.x), SDL_fabsf(pz - eye.z)) / ring->spacing;
        morph = SDL_clamp((cells - (float)DEPTH3_TERRAIN_MORPH_START) / (float)DEPTH3_TERRAIN_MORPH_CELLS, 0.0f, 1.0f);
    }
    const Vec3 own = own_point(&m, gx, gz);
    if (morph <= 0.0f) return own;
    const Vec3 coarse = coarse_point(&m, gx, gz);
    /* a * (1 - m) + b * m: exactly b at m = 1, so the edge lies on the coarse ring's. */
    return vec3_add(vec3_scale(own, 1.0f - morph), vec3_scale(coarse, morph));
}
