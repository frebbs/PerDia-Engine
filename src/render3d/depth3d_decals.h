/* =============================================================================
 * render3d/depth3d_decals.h: DECALS, marks laid on whatever the lit pass
 * draws (blood, scorch, bullet holes, cracks, painted signs)
 *
 * OPTIONAL, beside render3d/depth3d.h: a game that never clocks or gives a
 * decal pays nothing (no memory, no work, the shaders return at their first
 * test). The first clock or decal allocates the pool (about 0.7 MB); the
 * first frame with a decal in view makes the lamps' buffers room for them.
 *
 * WHAT A DECAL IS. A BOX in the world (a centre, a turn, a width, a height and
 * a depth) whose picture is PROJECTED along its depth onto every surface
 * inside it: a floor, the edge of a step and the step below, a pillar's
 * corner, a ball, the ground, a mesh copy, a skinned copy, a textured model.
 * Nothing is drawn for it: each lit pixel inside the box is taken into it
 * (assets/shaders/engine_decals3d.glsl) and the decal CHANGES THE SURFACE'S
 * NUMBERS BEFORE IT IS LIT: its colour (laid OVER it, as blood is, or
 * MULTIPLYING it, as a scorch darkens), optionally its shine and gloss (a
 * wet pool shines, a scorch turns polished metal matte) and a GLOW of its own
 * (a glowing rune). The sun, the shadows, the lamps and the fog then fall on
 * the changed surface as on any other: a mark in a shadow is shadowed.
 * A decal fades where the surface turns away from it (its 'angle': a mark on
 * a floor does not smear down the side of a step it only grazes, nor ever
 * marks the far side of a thin wall), towards the ends of its depth, and
 * over the end of its LIFE; a spreading one GROWS to its size.
 *
 * ITS LOOK needs no picture file: a PROFILE worked out per pixel (a splat
 * with droplets, a pool, a scorch, a bullet hole, cracks, a ring, a
 * stencilled glyph, a square), with a SEED so that two marks differ.
 * Optionally a picture: a textured SURFACE's colour picture
 * (render3d/depth3d_surface.h, the game's own) laid across the box,
 * tinting the profile's shape. On textured models the picture is left out
 * (the profile alone); see 'picture' below.
 *
 * WHAT THE CPU SENDS, between depth3_begin and depth3_end:
 *   - the CLOCK, once a frame (depth3_decals_clock): the game's fixed ticks
 *     and how far the frame is into the next, as the particles' clock
 *     (render3d/depth3d_particles.h). A frame with no clock shows no decal
 *     (ages need the time); a clock that goes back clears the pool;
 *   - DECALS (depth3_decal, or the ready-made calls), each with the TICK it
 *     was made at. One is made ONCE, in the frame whose ticks include its
 *     tick: a game may give it every frame while it is recent (from its
 *     World's "where did the shot land, and when"), and a frame drawn twice
 *     in one tick, or a replay at another frame rate, makes it no second time.
 *     One whose tick has passed without being given is never made.
 *
 * GAME STATE OR PICTURE? A PICTURE, as particles are: the game gives decals
 * from its World's records at their ticks and never reads them back, so a
 * recorded run draws the same marks again. The pool is the pass's, not the
 * World's: a save does not keep the marks, a World never asks where one is.
 *
 * THE POOL is a RING of DEPTH3_DECALS_MAX slots (or fewer: depth3_decals_limit):
 * each new decal takes the next, so when the pool is full the OLDEST is
 * replaced, the same however the ticks fall into frames (the decals of a
 * frame are put in by their ticks, in the order given). A decal whose life is
 * over is not shown and is counted out of 'alive'; it keeps its slot until
 * the ring comes round.
 *
 * WHAT THE CPU DOES EACH FRAME (depth3_end): it puts the frame's new decals
 * into the ring; then, for each live decal (at most the pool's size), newest
 * first, its life's fade and growth (engine_decals3d_sums.glsl's sums) and
 * whether its box can be seen; for each seen one (at most DEPTH3_DECALS_SHOWN,
 * the youngest) seven rows for the GPU and the boxes of the view it reaches
 * (the lamps' boxes and the lamps' sum: depth3_lamp_cells); then one counting
 * sort into a list per box. About a microsecond for each decal in view; the
 * decals outside the view cost one test each.
 *
 * WHAT A PIXEL PAYS: one test with no decal in the frame; else the list of
 * its box of the view, at most DEPTH3_DECALS_CELL_MAX (the youngest are kept
 * where more reach one box, counted in 'cell_full'): three dot products
 * each, and a profile's sums only inside a box. Where decals overlap the
 * younger is laid over the older, the same in every frame.
 *
 * WHO RECEIVES: every opaque thing the lit pass draws through
 * engine_depth3d.frag (faces, mesh copies, the ground, skinned copies) and
 * engine_depth3d_model.frag (textured models, still, bending or morphing).
 * A decal stays IN THE WORLD: on a model that walks or bends, the mark stays
 * where it was laid and the model moves through it (fixing marks to a joint
 * is not done). Blended quads, particles, water, height fields, volumes and
 * the sky take no decal.
 *
 * OWNERSHIP: a Depth3Decal is a value, copied when given. The pool and its
 * scratch are the Depth3's (Depth3.decals, allocated by the first clock or
 * decal, freed by depth3_shutdown); the decals' rows and lists ride in the
 * lamps' GPU buffers (render3d/depth3d_lights.h), made larger once, on the
 * first frame a decal is in view. No allocation per frame.
 *
 * TESTS AND HEADLESS: a collecting pass (depth3_begin_collect) keeps the
 * clock and the decals too and fills its pool in depth3_end, with no GPU, so
 * depth3_decals_stats counts what a pass with a GPU would keep; the sums
 * (engine_decals3d_sums.glsl) are also compiled as C, so tests/test_depth3d_decals.c
 * holds the very sums the GPU does to known answers.
 *
 * Example (from labs/game/lab_decals.c):
 *     depth3_decals_clock(d, s->ticks, alpha);                // draw_world: once a frame, the fixed tick
 *     depth3_decals_limit(d, SDL_max(LIMIT, measure_grid())); // a pool of 120: the oldest make way
 *     ...
 *         const Depth3Decal k = kind_decal(m);                // give_marks: each mark while it is recent ...
 *         (void)depth3_decal(d, &k, m->tick);                 // ... made once, at the tick it landed
 *     ...
 *         const Depth3DecalStats st = depth3_decals_stats(d); // draw_hud: alive, shown, replaced
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "render/renderer.h"   /* Color */
#include "render3d/math3d.h"

struct Depth3;

enum {
    DEPTH3_DECALS_MAX = 4096,        /* the ring's slots: decals kept at once at most */
    DEPTH3_DECALS_SHOWN = 1024,      /* decals in view shown a frame (the youngest; the rest counted in 'unshown') */
    DEPTH3_DECALS_CELL_MAX = 32,     /* decals one box of the view lists at most: what a pixel may pay */
    DEPTH3_DECALS_MAX_REFS = 32768,  /* (box, decal) pairs a frame; more are left out (cell_full) */
    DEPTH3_DECALS_GIVEN = 512,       /* decals given a frame (each tick's of a long frame together) */
    DEPTH3_DECAL_ROWS = 7,           /* vec4 rows a decal takes in the lamps' buffer (engine_decals3d.glsl) */
};
/* The cosine of the angle at which a decal is gone when its own 'angle' is 0:
 * a face turned more than about 70 degrees from it takes none of it. */
#define DEPTH3_DECAL_ANGLE 0.35f

/* The shape a decal's picture takes (engine_decals3d_sums.glsl's DC3_ profiles).
 * u and v run from -1 to 1 across its box; 'param' is each profile's own number (0: its default). */
typedef enum Depth3DecalProfile {
    DEPTH3_DECAL_SPLAT,    /* a blob with lobes, a ragged rim and droplets round it; param: how ragged 0..1 (0.6) */
    DEPTH3_DECAL_POOL,     /* a smooth round pool with broad lobes; param: how lobed 0..1 (0.5) */
    DEPTH3_DECAL_SCORCH,   /* a soft dark heart thinning to a ragged rim; param: how ragged 0..1 (0.7) */
    DEPTH3_DECAL_HOLE,     /* a bullet's mark: dark core, chipped ring, short cracks; param: cracks, up to 8 (5) */
    DEPTH3_DECAL_CRACKS,   /* cracks that branch out from a small pit; param: how many, up to 8 (6) */
    DEPTH3_DECAL_RING,     /* a ring at the box's edge; param: its thickness, a share of the half width (0.15) */
    DEPTH3_DECAL_GLYPH,    /* a stencilled sign; param: 0 an arrow along v, 1 a cross, 2 a warning, 3 no way */
    DEPTH3_DECAL_SQUARE,   /* the whole box (for a picture); param: the share of it its edge softens over (a pixel) */
    DEPTH3_DECAL_PROFILES
} Depth3DecalProfile;

/* How a decal's colour meets the surface's. */
typedef enum Depth3DecalBlend {
    DEPTH3_DECAL_OVER,       /* laid over it: the surface's colour becomes the decal's where it covers (blood, paint) */
    DEPTH3_DECAL_MULTIPLY,   /* multiplies it: dark colours darken what is there, its pattern still showing (scorch, grime) */
} Depth3DecalBlend;

/* ONE DECAL (a value; copied when given). Zero it, then fill it by name; a
 * zero width or height makes nothing. The ready-made presets fill one. */
typedef struct Depth3Decal {
    Vec3   at;          /* its middle: a point on the surface it is laid on (metres) */
    Vec3   normal;      /* the way that surface faces, out of it (any length; zero: up): the box's depth axis */
    float  turn;        /* radians round the normal (0: the picture's v up a wall, along +z on a floor) */
    float  width;       /* metres across the picture (u) ... */
    float  height;      /* ... and up it (v) */
    float  depth;       /* metres the box reaches each side of 'at' along the normal (0: a third of the smaller size) */
    int    profile;     /* a Depth3DecalProfile */
    float  param;       /* the profile's own number (0: its default) */
    int    blend;       /* a Depth3DecalBlend */
    Color  color;       /* rgb its colour (OVER) or what it multiplies by (MULTIPLY); a its strength 0..1 */
    float  shine;       /* 0: the surface shines as it did; above 0: its shine becomes this (0..1, a wet pool 0.5);
                         * below 0: the surface turns matte under it */
    float  gloss;       /* with a shine: how sharp its mirror is, 0 satin .. 1 polished */
    float  glow;        /* its colour times this is added as light of its own (HDR; 0: none) */
    float  life;        /* seconds it lasts (0: until the ring replaces it) */
    float  fade;        /* seconds it takes to fade out, at the end of its life (0: gone at once) */
    float  grow;        /* seconds it takes to spread to its size, from 30 % of it (0: whole at once) */
    float  angle;       /* the cosine of the angle from 'normal' at which it is gone (0: DEPTH3_DECAL_ANGLE) */
    Uint32 seed;        /* any number: two decals with two seeds differ (24 bits are used) */
    int    picture;     /* a textured SURFACE's number 1..DEPTH3_MAX_SURFACES whose colour picture is laid across
                         * the box, times 'color' (0: none). Faces only: a textured model shows the profile alone */
} Depth3Decal;

/* The ready-made decals (depth3_decal_preset). */
typedef enum Depth3DecalPreset {
    DEPTH3_DECALS_BLOOD,    /* a dark red SPLAT laid over, wet: it shines a little */
    DEPTH3_DECALS_POOL,     /* a dark red POOL that spreads over three seconds, wet and glossy */
    DEPTH3_DECALS_SCORCH,   /* a SCORCH that darkens what is there and leaves it matte */
    DEPTH3_DECALS_BULLET,   /* a bullet's HOLE: a black core, a grey chipped ring, cracks */
    DEPTH3_DECALS_RUNE,     /* a glowing GLYPH (a warning sign) that fades after eight seconds */
    DEPTH3_DECALS_PRESETS
} Depth3DecalPreset;

/* What the pool did in the last depth3_end (depth3_decals_stats). */
typedef struct Depth3DecalStats {
    Uint32 alive;       /* decals in the pool whose life is not over */
    Uint32 shown;       /* of them, in view and sent to the GPU this frame */
    Uint32 unshown;     /* in view but past DEPTH3_DECALS_SHOWN (the oldest): not shown this frame */
    Uint32 made;        /* made this frame */
    Uint32 dropped;     /* given this frame but refused: outside a frame, past DEPTH3_DECALS_GIVEN, no width */
    Uint32 cell_full;   /* (box, decal) pairs left out this frame: a box over DEPTH3_DECALS_CELL_MAX, or the frame's pairs */
    Uint32 limit;       /* the pool's size now (depth3_decals_limit) */
    Uint64 total;       /* decals made since the pass began (or depth3_decals_clear) */
    Uint64 replaced;    /* of them, written over by the ring while their life was not over */
} Depth3DecalStats;

/* ---- The frame (between depth3_begin and depth3_end) ------------------------- */

/* The game's clock this frame: 'tick' fixed ticks run (its World's count),
 * 'alpha' (0..1) how far the frame is into the next (the draw's own alpha).
 * Once a frame: without it no decal is made or shown. The decals given with
 * ticks since the last clock's are made; a clock that goes back (a new run,
 * a lab opened again) clears the pool first. */
void depth3_decals_clock(struct Depth3 *d, Uint64 tick, float alpha);

/* 'decal' (copied), made at tick 'tick': made in the frame whose clock's
 * ticks include 'tick', once, whatever other frame gives it again. False,
 * and counted in the stats' 'dropped': outside a frame, the frame's list
 * full, or a width, height or strength of 0. */
bool depth3_decal(struct Depth3 *d, const Depth3Decal *decal, Uint64 tick);

/* The most decals the pool keeps, 1..DEPTH3_DECALS_MAX (0 or out of range:
 * DEPTH3_DECALS_MAX); the oldest beyond it are let go at the next depth3_end
 * (counted in 'replaced' if their life was not over). Any time; kept until changed. */
void depth3_decals_limit(struct Depth3 *d, int max);

/* Forgets every decal (a new level, a cut in the film). */
void depth3_decals_clear(struct Depth3 *d);

/* What the pool did in the last depth3_end (zeros before the first clock or decal). */
Depth3DecalStats depth3_decals_stats(const struct Depth3 *d);

/* ---- Ready-made (a preset filled from the arguments, then given) ----------- */

/* A preset's decal of 'size' metres across at 'at' on a surface facing
 * 'normal', turned by 'seed' (and shaped by it): to change and give. */
Depth3Decal depth3_decal_preset(Depth3DecalPreset preset, Vec3 at, Vec3 normal, float size, Uint32 seed);

/* BLOOD, a SCORCH or a BULLET hole of 'size' metres at 'at' on a surface
 * facing 'normal', made at tick 'tick' (as depth3_decal). */
void depth3_decal_blood(struct Depth3 *d, Vec3 at, Vec3 normal, float size, Uint32 seed, Uint64 tick);
void depth3_decal_scorch(struct Depth3 *d, Vec3 at, Vec3 normal, float size, Uint32 seed, Uint64 tick);
void depth3_decal_bullet(struct Depth3 *d, Vec3 at, Vec3 normal, float size, Uint32 seed, Uint64 tick);

/* ---- Pure (the tests and the pass use them) ---------------------------------- */

/* A decal's box: its middle, its three axes (length 1, at right angles:
 * u across its picture, v up it, n out of the surface) and its half sizes
 * along them. */
typedef struct Depth3DecalBox {
    Vec3  at, u, v, n;
    float half_u, half_v, half_n;
} Depth3DecalBox;

/* The box of 'decal' at 'scale' of its picture's size (its growth: 1 when
 * whole; the depth does not grow). The picture's v is "up" on a wall (the
 * world's up seen on it) and +z on a floor or a ceiling, turned by 'turn'. */
Depth3DecalBox depth3_decal_box(const Depth3Decal *decal, float scale);

/* The radius of the sphere round 'box' (what the view and the boxes of the view are tested with). */
float depth3_decal_reach(const Depth3DecalBox *box);
