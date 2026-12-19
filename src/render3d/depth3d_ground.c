/* =============================================================================
 * render3d/depth3d_ground.c: close-up detail on natural ground, the CPU's side
 * (see depth3d_ground.h)
 *
 * The pass's part of the ground's detail: packing a kind into a vertex's
 * see-through and back, the fade by footprint (the shader's arithmetic, kept
 * here for the tests), the pattern origin, and the shader's uniform block
 * 'Ground', worked out once a frame in depth3_end (depth3_ground_prepare,
 * which first keeps, of the planets that offered their frame, the one whose
 * ground is nearest the eye: depth3_ground_choose)
 * and pushed with the rest of the lit pass's blocks (depth3_ground_push,
 * from depth3_bind_lit). The per-pixel work is engine_ground3d.glsl's.
 *
 * WHY DOUBLES HERE. The eye's place in a planet's frame is a number of
 * millions of metres: as a float it would be good to half a metre, and the
 * patterns would crawl. It is worked out in doubles, the pattern origin
 * taken off, and only the small difference becomes a float for the shader.
 * The phases of the patterns that are not lattice noise (strata, ripples)
 * at the origin are found the same way: a dot product of millions of metres
 * by a frequency, of which only the fraction matters.
 * ============================================================================= */

#include "render3d/depth3d_ground.h"

#include <stddef.h>   /* offsetof */
#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_internal.h"   /* depth3_ground_prepare, depth3_ground_push: the pass's side */

/* The block 'Ground' (set 3, binding 3) of engine_ground3d.glsl, member for
 * member (std140: every member a vec4). Written into Depth3GroundState.rows,
 * which is the same bytes as an array: the checks below hold the two, and
 * the shader, together when the code compiles. */
typedef struct Depth3GroundUniforms {
    float axis_x[4];   /* xyz: the frame's x axis in the world, w: strength */
    float axis_y[4];   /* xyz: its y axis, w: bump */
    float axis_z[4];   /* xyz: its z axis, w: reach */
    float offset[4];   /* xyz: the eye in the frame less the pattern origin, w: 1 placed (up from the centre), 0 flat (+y) */
    float origin[4];   /* xyz: the pattern origin in the frame (the way up from it), w: unused */
    float rock[4];     /* rgb: bare rock's colour, w: the cosine of rock_start */
    float phase[4];    /* x: the cosine of rock_full, y: the strata's phase at the origin, z: the ripples', w: unused */
} Depth3GroundUniforms;
_Static_assert(sizeof(Depth3GroundUniforms) == DEPTH3_GROUND_ROWS * 16, "engine_ground3d.glsl, block Ground: 112 bytes");
_Static_assert(sizeof(((Depth3GroundState *)NULL)->rows) == sizeof(Depth3GroundUniforms), "Depth3GroundState.rows: the block's bytes");
_Static_assert(offsetof(Depth3GroundUniforms, offset) == 3 * 16, "engine_ground3d.glsl, block Ground: ground_offset");
_Static_assert(offsetof(Depth3GroundUniforms, rock) == 5 * 16, "engine_ground3d.glsl, block Ground: ground_rock");
_Static_assert(offsetof(Depth3GroundUniforms, phase) == 6 * 16, "engine_ground3d.glsl, block Ground: ground_phase");

/* The fade's two ends, pixels a wavelength (engine_ground3d.glsl's GROUND_FADE_LOW, _HIGH). */
static const float FADE_LOW = 2.0f, FADE_HIGH = 6.0f;

/* The patterns that are not lattice noise: their frequencies, cycles a
 * metre along each axis of the ground's frame (engine_ground3d.glsl's
 * GROUND_STRATA and GROUND_RIPPLE: the same numbers). */
static const double STRATA[3] = { 0.09, 0.42, 0.15 };
static const double RIPPLE[3] = { 2.1, 0.4, 1.7 };

/* The look's numbers: art direction, so they stay in code. */
static const float REACH      = 4000.0f;   /* metres */
static const float ROCK_START = 0.66f;     /* radians: 38 degrees */
static const float ROCK_FULL  = 0.91f;     /* 52 degrees */
static const Color ROCK       = { 0.40f, 0.37f, 0.34f, 1.0f };

float depth3_ground_code(Depth3GroundKind kind, float blend)
{
    if (kind <= DEPTH3_GROUND_NONE || kind >= DEPTH3_GROUND_KINDS) return 0.0f;
    const float share = kind == DEPTH3_GROUND_SNOW ? 0.0f : SDL_clamp(blend, 0.0f, 1.0f);   /* nothing past the last */
    return -((float)kind + share);
}

Depth3GroundKind depth3_ground_kind(float see_through, float *blend)
{
    float share = 0.0f;
    Depth3GroundKind kind = DEPTH3_GROUND_NONE;
    if (see_through < 0.0f) {
        const float k = SDL_min(-see_through, (float)DEPTH3_GROUND_SNOW);
        if (k >= 1.0f) {
            kind = (Depth3GroundKind)(int)SDL_floorf(k);
            share = k - SDL_floorf(k);
        }
    }
    if (blend != NULL) *blend = share;
    return kind;
}

float depth3_ground_fade(float wavelength, float footprint)
{
    const float pixels = wavelength / SDL_max(footprint, 1e-6f);   /* pixels across one wavelength */
    const float t = SDL_clamp((pixels - FADE_LOW) / (FADE_HIGH - FADE_LOW), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);   /* smoothstep, as GLSL's */
}

DVec3 depth3_ground_snap(DVec3 p)
{
    const double c = DEPTH3_GROUND_CELL;
    return dvec3(SDL_floor(p.x / c) * c, SDL_floor(p.y / c) * c, SDL_floor(p.z / c) * c);
}

void depth3_ground_default(Depth3Ground *g)
{
    SDL_zerop(g);
    g->strength = 1.0f;
    g->bump = 1.0f;
    g->reach = REACH;
    g->rock_start = ROCK_START;
    g->rock_full = ROCK_FULL;
    g->rock = ROCK;
}

/* The fraction of the cycles a pattern of frequency 'f' has made at 'o'. */
static float phase_at(const double f[3], DVec3 o)
{
    const double cycles = f[0] * o.x + f[1] * o.y + f[2] * o.z;
    return (float)(cycles - SDL_floor(cycles));
}

static void set4(float out[4], float a, float b, float c, float e)
{
    out[0] = a; out[1] = b; out[2] = c; out[3] = e;
}

void depth3_ground_rows(const Depth3GroundState *st, const Depth3Ground *look, Vec3 eye, float out[DEPTH3_GROUND_ROWS][4])
{
    Depth3GroundUniforms u;
    SDL_zero(u);
    const float reach = SDL_max(look->reach, 0.0f);
    const float full = SDL_max(look->rock_full, look->rock_start + 0.01f);   /* the shader's smoothstep needs two different edges */
    if (st->placed) {
        /* The eye in the frame, in doubles; the origin taken off before it becomes a float. */
        const DVec3 rel = dvec3_sub(dvec3_from_vec3(eye), st->centre);
        const DVec3 at = dvec3(dvec3_dot(rel, st->x), dvec3_dot(rel, st->y), dvec3_dot(rel, st->z));
        const DVec3 origin = depth3_ground_snap(at);
        const Vec3 off = dvec3_relative(at, origin);
        set4(u.axis_x, (float)st->x.x, (float)st->x.y, (float)st->x.z, look->strength);
        set4(u.axis_y, (float)st->y.x, (float)st->y.y, (float)st->y.z, look->bump);
        set4(u.axis_z, (float)st->z.x, (float)st->z.y, (float)st->z.z, reach);
        set4(u.offset, off.x, off.y, off.z, 1.0f);
        set4(u.origin, (float)origin.x, (float)origin.y, (float)origin.z, 0.0f);
        set4(u.phase, SDL_cosf(full), phase_at(STRATA, origin), phase_at(RIPPLE, origin), 0.0f);
    } else {
        /* Placed by the world point: the frame is the world's, the eye its own place, the origin 0. */
        set4(u.axis_x, 1.0f, 0.0f, 0.0f, look->strength);
        set4(u.axis_y, 0.0f, 1.0f, 0.0f, look->bump);
        set4(u.axis_z, 0.0f, 0.0f, 1.0f, reach);
        set4(u.offset, eye.x, eye.y, eye.z, 0.0f);
        set4(u.phase, SDL_cosf(full), 0.0f, 0.0f, 0.0f);
    }
    set4(u.rock, look->rock.r, look->rock.g, look->rock.b, SDL_cosf(look->rock_start));
    SDL_memcpy(out, &u, sizeof u);   /* the same 112 bytes (checked above) */
}

/* Makes 'f' the frame the ground is placed in. */
static void place_frame(Depth3GroundState *st, const Depth3GroundFrame *f)
{
    st->centre = f->centre;
    st->x = f->x;
    st->y = f->y;
    st->z = f->z;
    st->placed = true;
}

void depth3_ground_place(Depth3 *d, DVec3 centre, double radius, DVec3 x, DVec3 y, DVec3 z)
{
    Depth3GroundState *st = &d->ground;
    if (st->offers >= DEPTH3_GROUND_OFFERS) return;   /* (documented: more are ignored) */
    const Depth3GroundFrame f = { .centre = centre, .x = x, .y = y, .z = z, .radius = radius };
    st->offer[st->offers++] = f;
    if (st->offers == 1) place_frame(st, &f);   /* one planet: placed at once, as it will be chosen */
}

void depth3_ground_choose(Depth3GroundState *st, DVec3 eye)
{
    int best = -1;
    double nearest = 0.0;
    for (int i = 0; i < st->offers; i++) {
        const Depth3GroundFrame *f = &st->offer[i];
        const double apart = SDL_fabs(dvec3_length(dvec3_sub(eye, f->centre)) - f->radius);   /* to its ground */
        if (best < 0 || apart < nearest) {
            best = i;
            nearest = apart;
        }
    }
    if (best >= 0) place_frame(st, &st->offer[best]);
    st->offers = 0;
}

void depth3_ground_prepare(Depth3 *d, const Depth3Scene *scene)
{
    depth3_ground_choose(&d->ground, dvec3_from_vec3(scene->eye));
    depth3_ground_rows(&d->ground, &scene->ground, scene->eye, d->ground.rows);
}

void depth3_ground_push(const Depth3 *d, SDL_GPUCommandBuffer *cmd)
{
    SDL_PushGPUFragmentUniformData(cmd, 3, d->ground.rows, sizeof d->ground.rows);   /* sizeof an array member: all its bytes */
}
