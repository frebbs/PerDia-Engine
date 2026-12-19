/* =============================================================================
 * render3d/depth3d_ground.h: close-up detail on natural ground, all procedural
 *
 * WHY. A planet's ground (render3d/planet3d.h) has a colour and a height at
 * each corner of its patches and nothing between them: seen from a few
 * hundred metres down it is flat colour. This adds, per pixel and with no
 * picture file, what natural ground looks like up close: grass that is lush
 * here and dry there and speckled at your feet, leaf litter under trees,
 * fields of different crops with furrows and hedges between them, sand with
 * ripples, rock with strata and cracks, soft snow; each with its own relief
 * in the light (the normal tilted by the gradient of the same noise), bare
 * rock on every steep face whatever the ground is, and nothing finer than
 * the pixels can show, so far ground never shimmers.
 *
 * THE KIND OF GROUND (Depth3GroundKind) rides in the vertex, with NO new
 * field: a vertex's 'see_through' (Depth3Vertex) holds MINUS the kind (and a
 * share of the next one: 'blend'), as a veil holds DEPTH3_VEIL plus its
 * see-through. A negative see-through is solid to the rest of the pass (no
 * pixel left out, a shadow cast), so ground faces are drawn as before; the
 * fragment shader (engine_ground3d.glsl, called from engine_depth3d.frag)
 * sees the minus and draws the ground's detail. The kinds are in an order,
 * SAND, SOIL, GRASS, FOREST, ROCK, SNOW, and a value between two whole kinds
 * is a mix of the two: across a triangle the value is interpolated, so the
 * kinds blend smoothly from vertex to vertex. On purpose: two kinds that are
 * not neighbours in the order (sand beside grass) blend THROUGH the ones
 * between (soil) over one quad; at a metre a quad nobody sees it, and one
 * number is all a vertex has room for. 0 (a zeroed vertex) is no ground: the
 * face is drawn as before.
 *
 * WORLD-ANCHORED, IN THE GROUND'S OWN FRAME. A planet is drawn round the eye
 * (camera-relative: its world positions move as the eye moves) and may be
 * turned (Planet3Turn), so the patterns are not placed by the world point.
 * planet3_draw tells the pass where the planet is (depth3_ground_place: its
 * centre from the scene's origin, its radius, its axes), and each frame the pass finds
 * the eye in the planet's frame, in doubles, and a PATTERN ORIGIN near it
 * (depth3_ground_snap: the eye's place rounded down to a multiple of
 * DEPTH3_GROUND_CELL, 4096 m, on each axis). The shader is given the eye's
 * place from that origin as floats (small numbers: precise to well under a
 * millimetre), and every pattern REPEATS over DEPTH3_GROUND_CELL (the noise's
 * lattice is wrapped), so when the eye crosses into the next cell and the
 * origin jumps by 4096 m nothing on the ground moves. Patterns that are not
 * lattice noise (the strata's bands, the sand's ripples) are given their
 * phase at the origin (worked out here in doubles).
 *
 * ONE FRAME, THE NEAREST PLANET. The shader has one ground frame for the
 * whole pass, but a scene may draw several planets (an Earth and its Moon).
 * Each planet3_draw offers its frame (up to DEPTH3_GROUND_OFFERS a frame);
 * depth3_end keeps the one whose ground is nearest the scene's eye
 * (depth3_ground_choose: | |eye - centre| - radius |), since the detail
 * reaches only a few kilometres from the eye. Decided 2026-12-13, after the
 * last planet drawn (a Moon 384,000 km away) took the frame from the Earth
 * under the eye: "up" was taken from the Moon's centre, every face read as
 * steep (all rock and strata, a uniform tan), and the bands slid with the
 * Moon's motion in the Earth's frame, about 28 km/s (the ground "flowed").
 * With no planet placed,
 * the patterns are placed by the world point and "up" is +y: a game may give
 * its own flat terrain the kinds too.
 *
 * WHAT IS DRAWN (engine_ground3d.glsl):
 *   - five octaves of value noise in 3D (32 m down to 57 cm), each with its
 *     gradient, and a speckle of single cells a centimetre or three across
 *     (grains, blades, crumbs): no projection onto planes is needed (the
 *     noise is read at the point itself), so a cliff is as sharp as a
 *     meadow, where a 2D pattern would stretch (the reason "triplanar"
 *     exists);
 *   - each octave faded by its size over the pixel's footprint
 *     (depth3_ground_fade: gone below 2 pixels a wavelength, whole from 6),
 *     and all of it faded out towards 'reach' metres;
 *   - per kind: how strongly the coarse and the fine octaves shade and tilt
 *     it, and the hue its coarse noise drifts towards; SOIL is FIELDS (128 m
 *     cells, each a crop of its own colour, furrows across it, a hedge at its
 *     edges), SAND has ripples, ROCK strata and cracks;
 *   - ROCK wherever the face is steeper than Depth3Ground.rock_start (all of
 *     it by rock_full), in Depth3Ground.rock's colour: snow and grass do not
 *     hold on a cliff.
 * Cost: about 0.8 to 1.0 ms a frame on a Radeon RX 7900 XT at 4K (Release)
 * with the ground filling most of the screen 2 m up (the lab GROUND
 * DETAIL); ground beyond 'reach', or with strength 0, costs a compare.
 *
 * THE LOOK is Depth3Scene.ground (Depth3Ground: depth3_ground_default, which
 * depth3_scene_default calls): strength 0 turns the detail off.
 *
 * OWNERSHIP: everything here is a value. The pass keeps where the ground's
 * frame is (Depth3.ground, a Depth3GroundState) from one frame to the next,
 * until it is placed again; depth3_init and depth3_begin_collect start with
 * none (placed by the world).
 *
 * Example (from render3d/planet_surface3d.c, a surface naming its ground):
 *     out->ground = depth3_ground_code(DEPTH3_GROUND_GRASS, 0.3f);   // grass, a third of the way to forest
 * and (from render3d/planet3d.c, the planet telling the pass where it is):
 *     depth3_ground_place(d, centre, p->desc.radius, t->x, t->y, t->z);
 * and (from labs/game/lab_ground_detail.c, the look):
 *     if (s->plain) scene.ground.strength = 0.0f;   // ALT: the vertex colours alone, to compare
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render/renderer.h"   /* Color */
#include "render3d/math3d.h"   /* Vec3 */
#include "render3d/dvec3.h"    /* DVec3: the ground's frame, in doubles */

/* The pass (render3d/depth3d.h, which includes this file for its types):
 * declared here at file scope, so the prototypes below name the same type. */
struct Depth3;

/* The kinds of natural ground, in the order they blend (see the top). */
typedef enum Depth3GroundKind {
    DEPTH3_GROUND_NONE,     /* no ground detail: the face as it is */
    DEPTH3_GROUND_SAND,     /* beaches and dunes: fine grain, wind ripples */
    DEPTH3_GROUND_SOIL,     /* farmland: fields of crops, furrows, hedges */
    DEPTH3_GROUND_GRASS,    /* meadows: lush and dry patches, fine speckle */
    DEPTH3_GROUND_FOREST,   /* forest floor: dark leaf litter */
    DEPTH3_GROUND_ROCK,     /* bare rock: strata, cracks, strong relief */
    DEPTH3_GROUND_SNOW,     /* snow: soft drifts, almost no colour change */
    DEPTH3_GROUND_KINDS
} Depth3GroundKind;

/* Metres over which every ground pattern repeats; the pattern origin is a
 * multiple of it (depth3_ground_snap). A power of two: every octave's size
 * divides it. */
#define DEPTH3_GROUND_CELL 4096.0

/* The look of natural ground (Depth3Scene.ground; a value). */
typedef struct Depth3Ground {
    float strength;     /* how much the colour varies, 1 as tuned; 0: no ground detail at all (vertex colours only) */
    float bump;         /* how much the relief tilts the light, 1 as tuned; 0: flat */
    float reach;        /* metres from the eye beyond which there is none (faded out over its last 40 %) */
    float rock_start;   /* radians from flat at which bare rock starts to show on any ground ... */
    float rock_full;    /* ... and at which it is all rock (at or below rock_start: a sharp edge) */
    Color rock;         /* bare rock's colour on steep faces (a is unused) */
} Depth3Ground;

/* The uniform rows the shader is given (the block 'Ground' of
 * engine_ground3d.glsl, member for member; depth3d_ground.c checks the
 * sizes when it compiles). */
enum { DEPTH3_GROUND_ROWS = 7 };

/* Where the ground's frame is, kept by the pass (Depth3.ground): set by
 * depth3_ground_place, read by each depth3_end. */
/* The most planets that may offer their frame in one frame (depth3_ground_place); more are ignored. */
enum { DEPTH3_GROUND_OFFERS = 4 };

/* One planet's frame, as offered (depth3_ground_place). */
typedef struct Depth3GroundFrame {
    DVec3  centre;    /* the frame's origin (a planet's centre) in the scene's world, metres */
    DVec3  x, y, z;   /* its axes in the world (length 1, at right angles: a Planet3Turn's) */
    double radius;    /* the planet's radius, metres (its ground's distance from the centre) */
} Depth3GroundFrame;

/* Where the ground's frame is, kept by the pass (Depth3.ground): offered by
 * depth3_ground_place, chosen and read by each depth3_end. */
typedef struct Depth3GroundState {
    DVec3 centre;    /* the chosen frame's origin (a planet's centre) in the scene's world, metres */
    DVec3 x, y, z;   /* its axes in the world (length 1, at right angles: a Planet3Turn's) */
    bool  placed;    /* false: patterns placed by the world point, up is +y */
    Depth3GroundFrame offer[DEPTH3_GROUND_OFFERS];   /* this frame's offers, cleared by depth3_ground_choose */
    int   offers;    /* how many of them */
    float rows[DEPTH3_GROUND_ROWS][4];   /* this frame's block 'Ground' (depth3_ground_rows) */
} Depth3GroundState;

/* The 'see_through' a ground vertex carries: minus ('kind' + 'blend'),
 * 'blend' 0..1 the share of the next kind in the order (clamped; none past
 * SNOW). DEPTH3_GROUND_NONE (or a kind out of range) gives 0: solid, no
 * detail. Pure. */
float depth3_ground_code(Depth3GroundKind kind, float blend);

/* The kind a vertex's 'see_through' holds and, into '*blend' (may be NULL),
 * the share of the next kind: depth3_ground_code undone (to the nearest
 * float). DEPTH3_GROUND_NONE for a see-through of 0 or more. Pure. */
Depth3GroundKind depth3_ground_kind(float see_through, float *blend);

/* How much of a pattern 'wavelength' metres long the shader draws where one
 * pixel covers 'footprint' metres of ground: 0 below 2 pixels a wavelength
 * (it would alias: shimmer as the eye moves), 1 from 6 pixels, a smooth step
 * between (the shader's ground_fade, the same arithmetic). Pure. */
float depth3_ground_fade(float wavelength, float footprint);

/* The pattern origin for an eye at 'p' (in the ground's frame): each axis
 * rounded down to a multiple of DEPTH3_GROUND_CELL. Pure. */
DVec3 depth3_ground_snap(DVec3 p);

/* Fills '*g' (out) with the engine's look: strength 1, bump 1, a reach of
 * 4 km, rock from 38 degrees, all rock from 52, a grey-brown rock. */
void depth3_ground_default(Depth3Ground *g);

/* The block 'Ground' for ground placed as 'st' says (its rows are not
 * read), looked like 'look', seen from 'eye' (the scene's), into 'out':
 * the frame's axes, the eye's place from the pattern origin and the
 * patterns' phases there, the look's numbers. Pure (the tests use it). */
void depth3_ground_rows(const Depth3GroundState *st, const Depth3Ground *look, Vec3 eye, float out[DEPTH3_GROUND_ROWS][4]);

/* Offers the pass 'd' a ground frame: its origin (a planet's centre) at
 * 'centre' in the scene's world, the planet's 'radius' (metres), its axes
 * 'x', 'y', 'z' (length 1, at right angles). The first offer of a frame is
 * placed at once; depth3_end then keeps the offer whose ground is nearest
 * the eye (depth3_ground_choose). Kept until placed again. planet3_draw
 * calls it; a game calls it only for ground of its own in a frame of its own. */
void depth3_ground_place(struct Depth3 *d, DVec3 centre, double radius, DVec3 x, DVec3 y, DVec3 z);

/* Of this frame's offers in 'st', places the one whose ground is nearest
 * 'eye' (the distance from the eye to the sphere of its radius), and clears
 * the offers. No offers: 'st' is left as it is (the last frame's choice).
 * Pure (depth3_ground_prepare calls it; the tests use it). */
void depth3_ground_choose(Depth3GroundState *st, DVec3 eye);
