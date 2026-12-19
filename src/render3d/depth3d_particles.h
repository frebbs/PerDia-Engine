/* =============================================================================
 * render3d/depth3d_particles.h: PARTICLES simulated on the GPU and drawn in
 * the lit pass's blended sub-pass (smoke, sparks, dust, blood, flashes)
 *
 * OPTIONAL, beside render3d/depth3d.h: a game that never clocks or emits
 * a particle pays nothing (no GPU object, no memory, no work). The first
 * clock or emitter allocates the CPU side (about 200 KB); the first frame
 * with a particle in flight makes the GPU objects.
 *
 * WHY. A blended quad (render3d/depth3d_blend.h) is placed by the CPU every
 * frame: right for a fire's few flames, wrong for a shower of a thousand
 * sparks that bounce off the floor, where the CPU would move, collide and
 * list every one of them every frame. Here the particles live in a buffer on
 * the GPU, and a COMPUTE SHADER (assets/shaders/engine_particles3d.comp)
 * makes them, moves them, bounces them off what the picture shows and
 * writes the blended quads they are drawn as. The CPU sends EMITTERS only:
 * a few numbers each, never a particle.
 *
 * WHAT THE CPU SENDS, between depth3_begin and depth3_end:
 *   - the CLOCK, once a frame (depth3_particles_clock): how many fixed ticks
 *     the game has run, and how far the frame is into the next. Particles
 *     step by the game's own tick (GAME_TICK_DT), not by the frame; a frame
 *     drawn between two ticks shows them as far between the tick before the
 *     last and the last as 'alpha' says, the same moment a World's
 *     interpolated draw shows (prev + (now - prev) x alpha). A frame with no
 *     clock steps and draws no particle;
 *   - BURSTS (depth3_particles_burst): 'count' particles at a place, at the
 *     tick 'tick'. A burst is made ONCE, in the frame whose ticks include
 *     'tick': a game may give it every frame while it is recent (from its
 *     World's "when did it happen"), and a frame drawn twice in one tick, or
 *     a replay drawn at another frame rate, makes it no second time. One
 *     whose tick has passed without being given is never made;
 *   - STREAMS (depth3_particles_stream): 'rate' particles a second from a
 *     place, for every tick of a frame it is given in (smoke from a
 *     chimney, while the game keeps giving it). The count each tick comes
 *     from the tick's number alone (depth3_particles_stream_count), so it is
 *     the same however the ticks fall into frames.
 * Each with its KIND (Depth3ParticleKind: life, size and colour over life,
 * gravity, drag, wind, what a hit does, how it is drawn) and its EMIT
 * (Depth3ParticleEmit: where, which way, how fast, a tint, a seed). The
 * ready-made calls below (smoke, sparks, dust, blood, a muzzle flash) fill
 * both from a preset (depth3_particles_preset) for the common cases.
 *
 * WHAT REPEATS. The particles a run of ticks makes and where they fly are
 * the same however the ticks fall into frames (60 frames a second, 144, a
 * frame now and then: the test checks it slot for slot), so a recorded run
 * draws the same picture again, AS LONG AS each emitter's numbers come from
 * the game's state at its ticks, never from the draw's interpolated places
 * (an emitter's place is part of its particles' seed), and the same calls
 * are given in every frame. What can differ between two frame rates: a
 * STREAM given once a frame from a MOVING place makes all of a frame's
 * ticks' particles at that one place (at a low frame rate they bead along
 * its path); and a COLLISION reads the depth of the frame it is stepped in,
 * whose camera may stand elsewhere between two ticks, and all the ticks of
 * one frame read one picture. The picture tests take their frames at fixed
 * ticks, which is what they compare.
 *
 * THE SIMULATION, each tick (the sums: assets/shaders/engine_particles3d.glsl,
 * which the engine also compiles as C, so the tests hold them to known
 * answers headless): gravity, then the drag pulls the velocity towards the
 * wind's, then the particle moves. Its random numbers (way, speed, life,
 * place in the emitter's ball) are a HASH of its emission's seed and its own
 * number: no state, nothing carried between runs.
 *
 * COLLISION, with the picture being drawn: after each step the particle is
 * looked up in this frame's opaque depth (the blended sub-pass's scene copy).
 * If the step took it from in front of the solid at its pixel to behind it,
 * by less than DEPTH3_PARTICLES_THICKNESS (or two steps' travel, if more),
 * it HIT: it dies, or bounces off the solid's normal (worked out from the
 * neighbouring pixels' depths) with its kind's bounce and friction. Its
 * LIMITS, on purpose: what the eye cannot see cannot be hit. A particle out
 * of the picture, behind the eye, or behind a nearer solid (a pillar in
 * front of the floor it falls to) flies on through; a floor seen at a very
 * grazing angle, or the back of a wall, is not there for it; at the outline
 * of a near solid against a far one the depth is the multisampling's
 * average, so a particle there may hit a little in front of or behind it; a
 * solid thinner than the thickness may be passed through at speed. Water is
 * not a solid here. Nothing in a game's World reads a particle back:
 * they are a picture, not game state.
 *
 * DRAWN as blended quads (render3d/depth3d_blend.h's own pipeline and
 * shader: its profiles, its light, its fog, its soft edges), each facing the
 * eye and turned by its own angle and spin, or STRETCHED along its motion
 * across the picture (sparks). ALPHA ones are lit by the sun, its shadow,
 * the ambient light and (the kind's 'lamps') the lamps through their
 * clusters, and fogged; ADDED ones are their own light, dimmed by the fog,
 * bright enough to feed the bloom.
 *
 * ORDER AND DEPTH, what is guaranteed:
 *   - particles are drawn in the blended sub-pass, after everything opaque,
 *     AFTER the point sets not marked 'over' and BEFORE the sorted blended
 *     quads and the volumes; depth-TESTED (a wall in front hides them),
 *     never depth-WRITTEN, with the same soft edges as the quads;
 *   - among themselves in the order they were BORN, the oldest first: no
 *     sort. Added ones need none (a sum is the same either way); for alpha
 *     ones a younger particle covers an older one wherever they overlap,
 *     whichever is nearer. Thin smoke rising from its source hides this; a
 *     dense alpha cloud seen from where its young end is far shows its old
 *     particles through the young;
 *   - a blended quad or a volume is always drawn over the particles: a pane
 *     of glass BEHIND smoke shows over it (faintly: as much as the pane is
 *     opaque);
 *   - they cast no shadow, and water does not show them under its surface.
 *
 * THE POOL is a RING of DEPTH3_PARTICLES_MAX slots: each new particle takes
 * the next slot, so a slot is reused in turn, the oldest first, and the slots
 * of a frame are the same whatever the frame rate (no atomics: the GPU's
 * thread order changes nothing). The CPU knows from the kinds' longest lives
 * which stretch of the ring may still be alive, and only that stretch is
 * stepped and drawn: with nothing alive, no work at all. When more are alive
 * than the ring holds, the oldest are written over before their time
 * (counted in the stats' 'cut').
 *
 * COST. With no emitter: none. With particles: the pool (64 bytes a slot)
 * and the quads (80) on the GPU, 9.4 MB in all, made by the first emitter;
 * one compute dispatch a frame over the live stretch (a thread a particle:
 * up to DEPTH3_PARTICLES_MAX_STEPS ticks of sums and one depth read each),
 * and one draw call; then every particle's pixels shaded once each, as a
 * blended quad's (overdraw: large alpha particles on top of each other cost
 * the most). The CPU's work is a few hundred bytes an emitter a frame.
 * Limits: DEPTH3_PARTICLES_KINDS kinds alive at once, DEPTH3_PARTICLES_MAX_EMITTERS
 * calls and DEPTH3_PARTICLES_MAX_EMISSIONS emissions (an emitter's each tick) a
 * frame, DEPTH3_PARTICLES_MAX_STEPS ticks stepped in one frame (a longer gap:
 * the particles pause through the rest, and bursts in it are lost), lives up to
 * DEPTH3_PARTICLES_MAX_LIFE. What is refused is counted (depth3_particles_stats).
 *
 * OWNERSHIP: the Depth3 owns everything made here (released by
 * depth3_shutdown). A kind and an emit are COPIED when given: the caller's
 * may go. No allocation per frame: the pass's struct is allocated with the
 * first emitter.
 *
 * TESTS AND HEADLESS: a collecting pass (depth3_begin_collect) keeps the
 * frame's emitters too and makes the frame's plan in depth3_end, with no GPU
 * object, so depth3_particles_stats counts what a pass with a GPU would
 * make (not what a hit kills); the sums are checked headless
 * (tests/test_depth3d_particles.c), and a real GPU's results are read back
 * and compared with the CPU's by depth3_particles_check (the PARTICLES lab).
 *
 * Example (from labs/game/lab_particles.c):
 *     depth3_particles_clock(d, s->ticks, alpha);                        // once a frame: the fixed tick
 *     depth3_particles_smoke(d, CHIMNEY, SMOKE_RATE, SMOKE_COLOR, 1u);   // a stream, while given
 *     if (s->burst && s->ticks - s->burst_tick < BURST_RECENT) {         // given while recent: made once
 *         depth3_particles_sparks(d, STRIKE_AT, vec3(-1.0f, 0.6f, 0.0f), SPARK_COUNT, SPARK_COLOR, s->burst_tick);
 *     }
 *     depth3_end(d, r, &scene);                                          // stepped, collided, drawn
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_blend.h"   /* Depth3BlendMode, Depth3BlendProfile: how a particle is drawn */

enum {
    DEPTH3_PARTICLES_MAX = 65536,            /* the ring's slots: particles alive at once at most */
    DEPTH3_PARTICLES_KINDS = 64,             /* kinds alive at once (a kind lives until its last particle may) */
    DEPTH3_PARTICLES_MAX_EMITTERS = 256,     /* bursts and streams given a frame */
    DEPTH3_PARTICLES_MAX_EMISSIONS = 1024,   /* emissions a frame: a burst's one, a stream's one a tick */
    DEPTH3_PARTICLES_MAX_STEPS = 12,         /* ticks stepped in one frame at most (a fifth of a second) */
};
#define DEPTH3_PARTICLES_MAX_LIFE 20.0f      /* seconds a particle may live; longer lives are cut to it */
#define DEPTH3_PARTICLES_THICKNESS 0.3f      /* metres behind a solid that still count as hitting it */

/* What a particle does when a step takes it into what the picture shows. */
typedef enum Depth3ParticleHit {
    DEPTH3_PARTICLE_PASS,     /* nothing: it flies on (smoke, flashes; the cheapest) */
    DEPTH3_PARTICLE_BOUNCE,   /* bounces off the solid (its kind's bounce and friction) */
    DEPTH3_PARTICLE_DIE,      /* is gone (a drop of blood, a spark that should not bounce) */
} Depth3ParticleHit;

/* How particles of one kind behave and look. Zero it, then fill it by name:
 * a zero 'life_max' makes nothing. Particles are equal kinds when every
 * number is the same (then they share one of the DEPTH3_PARTICLES_KINDS). */
typedef struct Depth3ParticleKind {
    float life_min, life_max;     /* seconds each lives: even between them (life_max at most DEPTH3_PARTICLES_MAX_LIFE) */
    float size_start, size_end;   /* its radius, metres, at birth and at death (straight between) */
    Color color_start, color_end; /* at birth and at death, as a blended quad's 'color' (ALPHA: rgb its colour,
                                   * a its opacity; ADD: rgb x a the light, HDR) */
    float fade_in;                /* the share of its life it takes to appear (0: at once) */
    Vec3  gravity;                /* metres a second squared: (0, -9.81, 0) falls, (0, 0.5, 0) rises like warm smoke */
    float drag;                   /* how fast its velocity becomes the wind's, a second (0: none; 1: by 63 % in a second) */
    Vec3  wind;                   /* the air's velocity, metres a second: what the drag pulls it towards */
    int   hit;                    /* a Depth3ParticleHit */
    float bounce;                 /* BOUNCE: the share of its speed into the solid kept, away from it (0..1) */
    float friction;               /* BOUNCE: the share of its speed along the solid lost at each hit (0..1) */
    int   mode;                   /* a Depth3BlendMode: ALPHA or ADD (NONE: nothing is made) */
    int   profile;                /* a Depth3BlendProfile: GLOW for sparks, PUFF for smoke and dust, FLASH ... */
    float param;                  /* the profile's own number (Depth3BlendProfile) */
    float glow;                   /* ALPHA: its own light, colour x this added unlit */
    float soft;                   /* metres in front of a solid over which it fades (0: a hard cut) */
    float stretch;                /* seconds of its motion across the picture it is drawn along (0: round: a spark's streak) */
    float spin;                   /* radians a second it turns in the picture's plane (0: a fixed turn of its own) */
    bool  lamps;                  /* ALPHA: lit by the lamps too (render3d/depth3d_lights.h) */
} Depth3ParticleKind;

/* Where and how particles leave an emitter. Zero it, then fill it by name. */
typedef struct Depth3ParticleEmit {
    Vec3   at;          /* the emitter's place, the world's metres */
    float  radius;      /* each leaves from a point even in a ball this wide round 'at' (0: from 'at') */
    Vec3   direction;   /* the way they are thrown (any length; (0, 0, 0) counts as up) */
    float  spread;      /* the half angle of the cone round it, radians (0: straight; SDL_PI_F: every way) */
    float  speed_min, speed_max;   /* metres a second, even between them */
    Vec3   velocity;    /* added to every particle's (the emitter's own motion) */
    Color  tint;        /* times the kind's colours ((0, 0, 0, 0) counts as white: no change) */
    float  size;        /* times the kind's sizes (0 counts as 1) */
    Uint32 seed;        /* any number: two emitters at one place and tick with two seeds differ */
} Depth3ParticleEmit;

/* The ready-made kinds (depth3_particles_preset), the calls below use them. */
typedef enum Depth3ParticlePreset {
    DEPTH3_PARTICLES_SMOKE,    /* ALPHA puffs that rise, swell, pale and thin away, lit by the lamps; no collision */
    DEPTH3_PARTICLES_SPARKS,   /* ADDED streaks thrown hot, falling, bouncing off what they hit, cooling to red */
    DEPTH3_PARTICLES_DUST,     /* ALPHA puffs that drift out low and settle, lit; bounce gently */
    DEPTH3_PARTICLES_BLOOD,    /* ALPHA drops that fall and are gone where they land */
    DEPTH3_PARTICLES_FLASH,    /* ADDED: one spiked flash a twentieth of a second long; no collision */
} Depth3ParticlePreset;

/* What the pool did this frame (depth3_particles_stats). */
typedef struct Depth3ParticleStats {
    Uint32 in_flight;   /* particles that may still be alive: stepped and drawn this frame (an upper bound:
                         * the CPU knows lives, not which died early by a hit) */
    Uint32 born;        /* made this frame */
    Uint32 steps;       /* ticks stepped this frame (0: a frame inside the same tick as the last) */
    Uint32 kinds;       /* kinds alive */
    Uint32 dropped;     /* this frame: bursts and streams refused (outside a frame, the list full, no kind free)
                         * and emissions past the frame's list */
    Uint64 emitted;     /* made since the pass began (or depth3_particles_clear) */
    Uint64 cut;         /* written over before their lives could be up (the ring full), since then */
} Depth3ParticleStats;

/* ---- The frame (between depth3_begin and depth3_end) ------------------------- */

/* The game's clock this frame: 'tick' fixed ticks run (its World's count),
 * 'alpha' (0..1) how far the frame is into the next (the draw's own alpha).
 * Once a frame: without it nothing is stepped or drawn. The ticks since the
 * last clock are stepped (at most DEPTH3_PARTICLES_MAX_STEPS); a clock that
 * goes back (a new run, a lab opened again) clears the pool first. */
void depth3_particles_clock(Depth3 *d, Uint64 tick, float alpha);

/* 'count' particles of 'kind' from 'emit', made at tick 'tick' (copied).
 * Made in the frame whose stepped ticks include 'tick', once, whatever other
 * frame gives it again. False, and counted in the stats' 'dropped': outside
 * a frame, the frame's list full, or no kind free. A zero count or a kind
 * with no life or no mode makes nothing (true). */
bool depth3_particles_burst(Depth3 *d, const Depth3ParticleKind *kind, const Depth3ParticleEmit *emit, Uint32 count,
                            Uint64 tick);

/* 'rate' particles a second of 'kind' from 'emit' (copied), for each tick
 * this frame steps (depth3_particles_stream_count each). False as a burst. */
bool depth3_particles_stream(Depth3 *d, const Depth3ParticleKind *kind, const Depth3ParticleEmit *emit, float rate);

/* Forgets every particle in flight (a new level, a cut in the film). */
void depth3_particles_clear(Depth3 *d);

/* What the pool did in the last frame stepped (zeros before the first emitter). */
Depth3ParticleStats depth3_particles_stats(const Depth3 *d);

/* ---- Ready-made (a preset's kind, an emit filled from the arguments) ------- */

/* A STREAM of smoke rising from 'at', 'rate' puffs a second; 'color.a' their
 * opacity at its thickest; 'seed' tells two chimneys apart. */
void depth3_particles_smoke(Depth3 *d, Vec3 at, float rate, Color color, Uint32 seed);
/* A BURST of 'count' sparks thrown from 'at' round 'direction' (a cone of
 * about 35 degrees) at tick 'tick'; 'color' their light at their hottest. */
void depth3_particles_sparks(Depth3 *d, Vec3 at, Vec3 direction, Uint32 count, Color color, Uint64 tick);
/* A BURST of 'count' puffs of dust kicked out round 'at' at tick 'tick'. */
void depth3_particles_dust(Depth3 *d, Vec3 at, Uint32 count, Color color, Uint64 tick);
/* A BURST of 'count' drops thrown from 'at' round 'direction' at tick 'tick'. */
void depth3_particles_blood(Depth3 *d, Vec3 at, Vec3 direction, Uint32 count, Color color, Uint64 tick);
/* A MUZZLE FLASH at 'at' at tick 'tick': the flash, and a few sparks out along 'direction'. */
void depth3_particles_muzzle(Depth3 *d, Vec3 at, Vec3 direction, Color color, Uint64 tick);

/* ---- Pure (the tests check them) ------------------------------------------- */

/* A preset's kind, to change and give to the general calls. */
Depth3ParticleKind depth3_particles_preset(Depth3ParticlePreset preset);

/* How many particles a stream of 'rate' a second and seed 'seed' makes at
 * tick 'tick': floor(rate dt (tick + 1) + phase) - floor(rate dt tick +
 * phase), its phase a hash of its seed. Over any run of ticks they add up to
 * rate x the time, to within one; 0 for a rate of 0 or less. */
Uint32 depth3_particles_stream_count(float rate, Uint32 seed, Uint64 tick);

/* ---- A check on a real GPU (a lab, a tool: it waits for the GPU) ------------ */

/* What depth3_particles_check found. */
typedef struct Depth3ParticlesCheck {
    Uint32 compared;      /* particles read back and compared */
    float  place_error;   /* the largest |GPU place - CPU place|, metres (after about a second of flight) */
    float  quad_error;    /* the largest difference in a drawn quad's numbers (corners, colour), relative to the largest */
    Uint32 wrong_alive;   /* particles alive on one side and dead on the other */
} Depth3ParticlesCheck;

/* Runs a fixed burst of particles (no collision) through the GPU's shader
 * and the C sums for a few frames of uneven ticks, on buffers of its own
 * and a command buffer of its own, waiting for the GPU each frame, and
 * compares the pools and the quads read back. Touches nothing of the pass's
 * own pool. Allocates for the call. False if there is no GPU or something
 * could not be made; '*out' then holds what was found up to there. */
bool depth3_particles_check(Depth3 *d, Depth3ParticlesCheck *out);
