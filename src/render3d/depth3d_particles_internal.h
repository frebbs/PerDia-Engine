/* =============================================================================
 * render3d/depth3d_particles_internal.h: what the particles' files share with the pass
 *
 * PRIVATE to the lit pass: depth3d_particles.c (the emitters, the kinds, the
 * ring and the frame's plan, all on the CPU), depth3d_particles_sums.c (the
 * shader's sums compiled as C: the CPU reference), depth3d_particles_gpu.c
 * (the GPU objects, the dispatch, the draw), depth3d_particles_check.c (the
 * GPU check), depth3d.c and depth3d_blend_gpu.c (which call the hooks
 * below) include it, and the particles' test; a game uses
 * render3d/depth3d_particles.h only.
 *
 * THE FRAME, on the CPU (depth3_particles_advance, from the blended
 * sub-pass's prepare, or from depth3_end on a collecting pass): the ticks to step are the ones since the last
 * clock; each burst and stream given this frame is turned, tick by tick and
 * then in the order given, into EMISSIONS (Depth3ParticleEmission: a kind's
 * slot, a count, the tick of the frame it is born in, a seed), laid one after
 * another at the head of the ring. So the plan of a run of ticks is the same
 * however they fall into frames (the test checks it). Then the ring's live
 * stretch is worked out from the kinds' longest lives.
 *
 * OWNERSHIP: the struct is the Depth3's (d->particles), allocated by the first
 * emitter a pass is given (zeroed) and freed by depth3_particles_shutdown
 * with every GPU object in it.
 *
 * Example (from depth3d_blend_gpu.c, in depth3_blend_prepare):
 *     if (depth3_particles_prepare(d, scene)) volumes = true;   // the pass runs for particles too
 * ============================================================================= */
#pragma once

#include "render3d/depth3d_particles.h"
#include "render3d/depth3d_internal.h"   /* Depth3VertexUniforms, Depth3FragmentUniforms: handed to the draw */
#include "render/gpu_compute.h"          /* GpuCompute: the step's pipeline */

enum {
    DEPTH3_PARTICLES_KIND_ROWS = 8,    /* vec4 rows a kind takes in the shader's list (engine_particles3d.comp) */
    DEPTH3_PARTICLES_EMIT_ROWS = 7,    /* ... and an emission */
    DEPTH3_PARTICLES_THREADS = 64,     /* the shader's group */
    DEPTH3_PARTICLES_HISTORY = 1024,   /* frames of births the ring remembers (fewer: merged, longer kept) */
    /* The shader's list: the kinds' rows, then room for a frame's emissions. */
    DEPTH3_PARTICLES_PARAM_ROWS = DEPTH3_PARTICLES_KINDS * DEPTH3_PARTICLES_KIND_ROWS +
                                  DEPTH3_PARTICLES_MAX_EMISSIONS * DEPTH3_PARTICLES_EMIT_ROWS,
};

/* One particle as the pool holds it (std430: four vec4, by slot). */
typedef struct Depth3Particle {
    float pos[3], age;    /* its place (metres), seconds since it was born */
    float vel[3], life;   /* its velocity, the seconds it lives (age >= life: dead) */
    float tint[4];        /* its emitter's tint */
    float kind;           /* its kind's slot, a whole number */
    float seed;           /* its own number 0..1 */
    float size;           /* its emitter's size */
    float unused;
} Depth3Particle;
_Static_assert(sizeof(Depth3Particle) == 64, "engine_particles3d.comp: a particle is four vec4");

/* One emission of the frame's plan: what the shader's list holds of it. */
typedef struct Depth3ParticleEmission {
    float  at[4];        /* xyz: the place, w: the ball's radius */
    float  dir[4];       /* xyz: the way (length 1), w: the cone's half angle */
    float  speed[4];     /* x: least, y: most, z: the size, w: 0 */
    float  base[4];      /* xyz: the velocity added, w: 0 */
    float  tint[4];
    Uint32 first;        /* its first particle's number among the frame's new ones */
    Uint32 count;        /* particles */
    Uint32 kind;         /* its kind's slot */
    Uint32 step;         /* the frame's tick it is born in: 0 the first stepped */
    Uint32 seed;         /* its seed: the emit's, its tick and its place hashed together */
    Uint32 index_base;   /* its first particle's own number (above 0 only when the ring had no room for its first) */
} Depth3ParticleEmission;

/* One burst or stream as given (depth3_particles_burst / _stream). */
typedef struct Depth3ParticleCall {
    float              kind[DEPTH3_PARTICLES_KIND_ROWS][4];   /* its kind, packed as the shader reads it */
    float              life_max;   /* seconds: how long its kind's slot must outlive its last birth */
    Depth3ParticleEmit emit;       /* a copy, the defaults put in */
    float              rate;       /* a stream's particles a second */
    Uint32             count;      /* a burst's particles */
    Uint64             tick;       /* a burst's tick */
    bool               stream;
} Depth3ParticleCall;

/* The births of one frame (or of several, merged when the list is full). */
typedef struct Depth3ParticleBirths {
    Uint64 first;   /* the first one's number in the ring's count */
    Uint64 dead;    /* the tick after which all of them are dead */
} Depth3ParticleBirths;

/* The block 'Particles' of engine_particles3d.comp (std140: every member a vec4). */
typedef struct Depth3ParticlesUniforms {
    float  eye_near[4];   /* xyz: the eye, w: the near plane */
    float  right_sx[4];   /* xyz: the camera's right, w: its scale */
    float  up_sy[4];      /* xyz: its up, w: its scale */
    float  fwd_dt[4];     /* xyz: its forward, w: the tick, seconds */
    float  frame[4];      /* x, y: the scene copy's size, z: seconds from the last tick to the moment drawn (-dt..0), w: 1 to collide */
    Uint32 ring[4];       /* x: the live stretch's first slot, y: its particles, z: of them new, w: the pool's slots */
    Uint32 plan[4];       /* x: ticks to step, y: emissions, z: their first row, w: unused */
} Depth3ParticlesUniforms;
_Static_assert(sizeof(Depth3ParticlesUniforms) == 112, "engine_particles3d.comp, block Particles: seven vec4s");

/* What the pass keeps for particles. Private: depth3d.h only names the struct. */
struct Depth3ParticlePass {
    /* THE FRAME'S CALLS (cleared by depth3_begin) and its clock. */
    Depth3ParticleCall calls[DEPTH3_PARTICLES_MAX_EMITTERS];
    Uint32             call_count;
    bool               clocked;     /* depth3_particles_clock was called this frame */
    Uint64             now;         /* its tick ... */
    float              alpha;       /* ... and how far into the next */
    Uint32             refused;     /* calls refused this frame, before the plan */
    /* THE KINDS: each slot's rows, whether it was ever set, and the tick after which its last particle is dead. */
    float              kinds[DEPTH3_PARTICLES_KINDS][DEPTH3_PARTICLES_KIND_ROWS][4];
    bool               kind_set[DEPTH3_PARTICLES_KINDS];
    Uint64             kind_until[DEPTH3_PARTICLES_KINDS];
    /* THE RING: numbers count every particle made since the pass began (slot = number % DEPTH3_PARTICLES_MAX). */
    bool               started;     /* a clock was seen: 'next' holds */
    Uint64             next;        /* the first tick not stepped yet */
    Uint64             total;       /* particles made */
    Uint64             live_first;  /* the first that may still be alive */
    Depth3ParticleBirths births[DEPTH3_PARTICLES_HISTORY];   /* a queue: 'birth_head', 'birth_count' */
    Uint32             birth_head, birth_count;
    /* THIS FRAME'S PLAN (depth3_particles_advance). */
    Depth3ParticleEmission plan[DEPTH3_PARTICLES_MAX_EMISSIONS];
    Uint32             plan_count;
    Uint32             steps;       /* ticks stepped */
    Uint32             born;        /* new particles: the last 'born' of the live stretch */
    Uint32             in_flight;   /* the live stretch's length */
    Uint32             first_slot;  /* its first slot */
    Uint32             dropped;     /* this frame's refusals and emissions over the list */
    Uint64             emitted, cut;
    /* THE GPU SIDE (depth3d_particles_gpu.c), made by the first frame with a stretch to draw. */
    bool               ready;       /* this frame's uniforms and list are written: the compute and the draw run */
    Depth3ParticlesUniforms uniforms;
    Uint32             rows;        /* rows of the list written this frame */
    GpuCompute         step;        /* OWNED: engine_particles3d.comp */
    SDL_GPUBuffer     *pool;        /* OWNED: DEPTH3_PARTICLES_MAX particles */
    SDL_GPUBuffer     *quads;       /* OWNED: as many Depth3BlendInstance, read as a vertex buffer */
    SDL_GPUBuffer     *params;      /* OWNED: the kinds and the frame's emissions */
    SDL_GPUTransferBuffer *transfer;   /* OWNED: the way to it */
    bool               failed;      /* the GPU objects could not be made (logged once): no particle is drawn */
};

/* ---- The CPU side (depth3d_particles.c) ----------------------------------- */

/* A new frame: no calls, no clock (depth3_begin). */
void depth3_particles_begin_frame(Depth3 *d);

/* The frame's work on the CPU: the ticks to step, the kinds' slots, the
 * plan, the ring's live stretch (above). True when there is a stretch to
 * step and draw. Runs on a collecting pass too (the tests call it there). */
bool depth3_particles_advance(Depth3 *d);
/* The same on a pass's struct alone (the GPU check runs a plan of its own). */
bool depth3_particles_advance_pass(struct Depth3ParticlePass *p);

/* A burst ('stream' false: 'count' at 'tick') or a stream ('rate' a second)
 * added to the struct's list for this frame, its kind packed and its emit's
 * defaults put in: depth3_particles_burst and _stream without the frame's
 * check. False (counted in 'refused') when the list is full; a call that
 * makes nothing is left out (true). */
bool depth3_particles_add(struct Depth3ParticlePass *p, const Depth3ParticleKind *kind, const Depth3ParticleEmit *emit,
                         bool stream, float rate, Uint32 count, Uint64 tick);

/* The shader's list for the frame into 'rows' (room for
 * DEPTH3_PARTICLES_PARAM_ROWS): the kinds' rows, then the plan's from row
 * DEPTH3_PARTICLES_KINDS * DEPTH3_PARTICLES_KIND_ROWS (integers as their
 * bits). Returns the rows written. Pure. */
Uint32 depth3_particles_pack(const struct Depth3ParticlePass *p, float (*rows)[4]);

/* The step's block for the frame: the camera of 'scene' drawing a picture
 * 'width' x 'height', the ring's stretch and the plan's counts, colliding or
 * not. Pure. */
void depth3_particles_block(const struct Depth3ParticlePass *p, const Depth3Scene *scene, Uint32 width, Uint32 height,
                            bool collide, Depth3ParticlesUniforms *out);

/* ---- The sums in C (depth3d_particles_sums.c: the shader's own) ------------- */

/* The .glsl's types as C sees them (engine_particles3d.glsl: the same fields
 * in the same order; the shader's vec3 and vec4 as plain structs). */
typedef struct P3Vec3 { float x, y, z; } P3Vec3;
typedef struct P3Vec4 { float x, y, z, w; } P3Vec4;
typedef struct P3State {
    P3Vec3 pos, vel;
    float  age, life, seed;
} P3State;
typedef struct P3Instance {
    P3Vec4 centre, u, v, color, kind;   /* Depth3BlendInstance's five rows */
} P3Instance;
_Static_assert(sizeof(P3Instance) == sizeof(Depth3BlendInstance), "a particle's quad is a blended quad's instance");

/* The .glsl's functions (what each does: its own comments). */
Uint32 p3_pcg(Uint32 v);
Uint32 p3_hash(Uint32 seed, Uint32 index);
float p3_unit(Uint32 h);
P3State p3_spawn(P3Vec4 at, P3Vec4 dir, P3Vec4 speed, P3Vec4 base, float life_min, float life_max, Uint32 seed, Uint32 index);
P3State p3_move(P3State s, P3Vec4 gravity_drag, P3Vec4 wind, float dt);
bool p3_hits(float old_ahead, float new_ahead, float scene_ahead, float thickness);
P3State p3_bounce(P3State s, P3Vec3 back, P3Vec3 n, float bounce, float friction);
P3Vec3 p3_project(P3Vec3 p, P3Vec4 eye_near, P3Vec4 right_sx, P3Vec4 up_sy, P3Vec4 fwd, float width, float height);
P3Vec3 p3_unproject(float px, float py, float ahead, P3Vec4 eye_near, P3Vec4 right_sx, P3Vec4 up_sy, P3Vec4 fwd, float width,
                    float height);
P3Vec3 p3_normal(P3Vec3 c, P3Vec3 l, P3Vec3 r, P3Vec3 u, P3Vec3 d, P3Vec3 eye);
P3Instance p3_instance(P3State s, P3Vec4 tint, float size, P3Vec4 sizes, P3Vec4 c0, P3Vec4 c1, P3Vec4 look, P3Vec4 soft_fade,
                       P3Vec3 right, P3Vec3 up, P3Vec3 fwd, float ahead_dt);

/* The shader's hash: the first number of particle 'index' of seed 'seed'. */
Uint32 depth3_particles_hash(Uint32 seed, Uint32 index);

/* The frame's plan run on a CPU pool of DEPTH3_PARTICLES_MAX particles,
 * exactly as engine_particles3d.comp runs it with no collision: the new ones
 * made, the live stretch stepped. The quads too, into 'quads' (room for the
 * stretch, in its order; may be NULL), for the block's camera. */
void depth3_particles_run_cpu(const struct Depth3ParticlePass *p, const Depth3ParticlesUniforms *u, Depth3Particle *pool,
                              Depth3BlendInstance *quads);

/* ---- The GPU side (depth3d_particles_gpu.c) -------------------------------- */

/* Before the frame's passes: advances the frame, makes the GPU objects the
 * first time, writes the block and the list. True when the blended
 * sub-pass must run for particles. */
bool depth3_particles_prepare(Depth3 *d, const Depth3Scene *scene);

/* The step's GPU objects: the pipeline once, the three buffers and the way
 * to the list. False (logged once): none this run. */
bool depth3_particles_ensure(Depth3 *d);

/* Records the list's copy and the step's dispatch on 'cmd' for block 'u',
 * reading 'scene' (sampled by 'sampler': the opaque picture with its depth
 * in alpha) and writing 'pool' and 'quads'. The check uses it too. */
bool depth3_particles_record(SDL_GPUCommandBuffer *cmd, const GpuCompute *step, SDL_GPUTransferBuffer *transfer,
                             SDL_GPUBuffer *params, Uint32 rows, SDL_GPUBuffer *pool, SDL_GPUBuffer *quads,
                             SDL_GPUTexture *scene, SDL_GPUSampler *sampler, const Depth3ParticlesUniforms *u);

/* The frame's step, between the opaque pass and the blended one
 * (depth3_blend_pass), reading this frame's 'scene' copy. */
void depth3_particles_compute(Depth3 *d, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *scene, SDL_GPUSampler *sampler);

/* The particles' quads, inside the blended sub-pass's render pass (binds the quads' own pipeline). */
void depth3_particles_draw(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                           const Depth3FragmentUniforms *fu);

/* Releases the GPU objects and frees the struct (depth3_shutdown; safe if
 * none, and on a collecting Depth3, which has the CPU side only). */
void depth3_particles_shutdown(Depth3 *d);
