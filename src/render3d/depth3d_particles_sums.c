/* =============================================================================
 * render3d/depth3d_particles_sums.c: the particles' shader sums compiled as C
 * (see depth3d_particles.h)
 *
 * assets/shaders/engine_particles3d.glsl is written in the part of GLSL that
 * is also C. It is included at the END of this file, after GLSL's types and
 * built-ins are given C meanings (two small structs for vec3 and vec4, SDL's
 * float functions for sin, cos, ...), so the engine runs the very sums the
 * GPU runs: the hash that seeds every emission, and the CPU REFERENCE
 * (depth3_particles_run_cpu: a frame's plan run on a pool in memory, as
 * engine_particles3d.comp runs it with no collision), which the tests hold
 * to known answers and depth3_particles_check holds the GPU to.
 *
 * The functions of the .glsl keep their names (p3_...); their C prototypes
 * and the C view of its two structs are in depth3d_particles_internal.h
 * (P3_C_TYPES tells the .glsl not to define the structs again), so the
 * tests call them as they are.
 * ============================================================================= */
#include "render3d/depth3d_particles.h"
#include "render3d/depth3d_particles_internal.h"

/* A row of four floats as the shader's vec4. */
static P3Vec4 row(const float r[4])
{
    return (P3Vec4){ r[0], r[1], r[2], r[3] };
}

Uint32 depth3_particles_hash(Uint32 seed, Uint32 index)
{
    return p3_hash(seed, index);
}

/* The emission new particle j belongs to: the last whose first number is at or below j (find_emission's search). */
static const Depth3ParticleEmission *find_emission(const struct Depth3ParticlePass *p, Uint32 j)
{
    Uint32 lo = 0, hi = p->plan_count - 1u;
    while (lo < hi) {
        const Uint32 mid = (lo + hi + 1u) / 2u;
        if (p->plan[mid].first <= j) lo = mid; else hi = mid - 1u;
    }
    return &p->plan[lo];
}

/* Particle k of the live stretch through the frame: made if new, stepped, stored. Its quad into '*quad' (may be NULL). */
static void run_one(const struct Depth3ParticlePass *p, const Depth3ParticlesUniforms *u, Depth3Particle *pool, Uint32 k,
                    Depth3BlendInstance *quad)
{
    Depth3Particle *slot = &pool[(u->ring[0] + k) % u->ring[3]];
    P3State s = { { slot->pos[0], slot->pos[1], slot->pos[2] }, { slot->vel[0], slot->vel[1], slot->vel[2] },
                  slot->age, slot->life, slot->seed };
    Uint32 first_step = 0;
    const Uint32 fresh = u->ring[1] - u->ring[2];
    if (k >= fresh && p->plan_count > 0) {
        const Uint32 j = k - fresh;
        const Depth3ParticleEmission *e = find_emission(p, j);
        const float *k2 = p->kinds[e->kind][2];
        s = p3_spawn(row(e->at), row(e->dir), row(e->speed), row(e->base), k2[2], k2[3], e->seed, e->index_base + (j - e->first));
        SDL_memcpy(slot->tint, e->tint, sizeof slot->tint);
        slot->kind = (float)e->kind;
        slot->seed = s.seed;
        slot->size = e->speed[2];
        slot->unused = 0.0f;
        first_step = e->step;
    }
    const Uint32 kind = SDL_min((Uint32)slot->kind, (Uint32)DEPTH3_PARTICLES_KINDS - 1u);
    const float (*kr)[4] = p->kinds[kind];   /* the kind's eight rows */
    for (Uint32 i = first_step; i < u->plan[0]; i++) {
        if (!(s.age < s.life)) break;
        s = p3_move(s, row(kr[0]), row(kr[1]), u->fwd_dt[3]);
    }
    slot->pos[0] = s.pos.x; slot->pos[1] = s.pos.y; slot->pos[2] = s.pos.z;
    slot->vel[0] = s.vel.x; slot->vel[1] = s.vel.y; slot->vel[2] = s.vel.z;
    slot->age = s.age;
    slot->life = s.life;
    if (quad == NULL) return;
    const P3Vec3 right = { u->right_sx[0], u->right_sx[1], u->right_sx[2] }, up = { u->up_sy[0], u->up_sy[1], u->up_sy[2] };
    const P3Vec3 fwd = { u->fwd_dt[0], u->fwd_dt[1], u->fwd_dt[2] };
    const P3Instance q = p3_instance(s, row(slot->tint), slot->size, row(kr[3]), row(kr[4]), row(kr[5]), row(kr[6]), row(kr[7]),
                                     right, up, fwd, u->frame[2]);
    /* The instance's five rows (Depth3BlendInstance: centre and soft, u and taper, v and seed, colour, kind). */
    const P3Vec4 rows[5] = { q.centre, q.u, q.v, q.color, q.kind };
    SDL_memcpy(quad, rows, sizeof rows);
}

void depth3_particles_run_cpu(const struct Depth3ParticlePass *p, const Depth3ParticlesUniforms *u, Depth3Particle *pool,
                              Depth3BlendInstance *quads)
{
    for (Uint32 k = 0; k < u->ring[1]; k++) run_one(p, u, pool, k, quads != NULL ? &quads[k] : NULL);
}

_Static_assert(sizeof(P3Vec4) * 5 == sizeof(Depth3BlendInstance), "a quad is five vec4s");

/* ---- The shader's sums, compiled as C ---------------------------------------- */
/* Last in the file, so the names below touch nothing above: GLSL's types as
 * the two structs, its built-ins as SDL's float functions. */
#define P3_C_TYPES   /* the structs are the internal header's */
#define P3_VEC3 P3Vec3
#define P3_VEC4 P3Vec4
#define P3_UINT Uint32
#define P3_MAKE3(x, y, z) ((P3Vec3){ (x), (y), (z) })
#define P3_MAKE4(x, y, z, w) ((P3Vec4){ (x), (y), (z), (w) })
#define P3_FLOAT(u) ((float)(u))
#define sin(v) SDL_sinf(v)
#define cos(v) SDL_cosf(v)
#define exp(v) SDL_expf(v)
#define pow(a, b) SDL_powf(a, b)
#define sqrt(v) SDL_sqrtf(v)
#define min(a, b) SDL_min(a, b)
#define max(a, b) SDL_max(a, b)
#include "../../assets/shaders/engine_particles3d.glsl"
