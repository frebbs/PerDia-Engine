/* =============================================================================
 * render3d/depth3d_blend.h: the lit pass's BLENDED sub-pass (smoke, fire, beams, glass)
 *
 * OPTIONAL: a game that adds no blended quad pays nothing (no GPU object,
 * no memory, no pass; the first quad makes them).
 *
 * WHY. The lit pass (render3d/depth3d.h) is opaque: its only see-through is
 * the screen-door dither (depth3_set_see_through, shape_veil), which leaves
 * out a share of the pixels. That is right for small things and for what
 * must cast a shadow, but anything large and soft (a column of smoke, a
 * fire, a beam of light in fog, a muzzle flash, a pane of glass) shows the
 * dither as a halftone. Such things are BLENDED here instead: each pixel's
 * colour is mixed with what is already drawn behind it.
 *
 * WHAT IS DRAWN. QUADS: a centre and two half extents, u and v. A quad is
 * ALPHA blended (it covers what is behind by its opacity: smoke, dust,
 * glass; lit by the sun, its shadow, the ambient light and, if asked, the
 * lamps; fogged as everything else) or ADDED (light on top of what is
 * there: fire, sparks, beams, flashes; unlit, dimmed by the fog, bright
 * enough to feed the bloom). What a quad looks like inside its four
 * corners is a PROFILE worked out per pixel by the shader
 * (engine_depth3d_blend.frag), so no picture file is needed: an even pane,
 * a round glow, a ragged puff, a flickering flame, a beam, a spiked flash,
 * a ring. A quad keeps its corners as given, or is turned to FACE THE EYE
 * when the frame ends (a billboard), or turned ROUND ITS OWN U AXIS to show
 * its face as well as it can (a beam, a flame).
 *
 * ORDER AND DEPTH, what is guaranteed:
 *   - blended quads are drawn AFTER everything opaque and after the water,
 *     in a second render pass on the same targets;
 *   - they are depth-TESTED (a wall in front hides them, per pixel, per
 *     sample of the multisampling) and never depth-WRITTEN (one never hides
 *     another);
 *   - they are sorted each frame by the distance from the eye to each
 *     quad's CENTRE and drawn far to near; two at the same distance in the
 *     order they were added. One quad is never split: two that cross each
 *     other, or a large pane with a puff half through it, are drawn whole,
 *     the nearer centre last. Added quads need no order among themselves
 *     (a sum is the same either way); the order matters where alpha ones
 *     overlap;
 *   - they cast no shadow, and water does not show them under its surface
 *     (the water wrote its depth first);
 *   - SOFT EDGES: where a quad comes within its 'soft' metres in front of a
 *     solid, it fades out, so a puff standing on the floor shows no line
 *     where it cuts it ("soft particles"). The distance of the solid is read
 *     from the finished opaque picture, whose alpha holds each pixel's depth
 *     in a frame with blended quads; at the outline of a near solid against
 *     a far one that depth is the multisampling's average, so a quad behind
 *     the outline may thin over one pixel there.
 *
 * COST. With no quad: none. With any: the opaque picture is resolved once
 * more (the copy the fade reads), the multisampled colour and depth are kept
 * for the second pass, and one triangle over the screen puts the picture's
 * alpha back to 1; then every quad's pixels are shaded once each (overdraw:
 * forty puffs on top of each other shade a pixel forty times). At most
 * DEPTH3_BLEND_MAX_QUADS a frame; more are counted in Depth3.blend_dropped.
 *
 * OWNERSHIP: the Depth3 owns everything made here (released by
 * depth3_shutdown). A quad is COPIED when added: the caller's may go. No
 * allocation per frame: the list is allocated once, with the first quad.
 *
 * Example (from labs/game/lab_blend.c):
 *     depth3_blend_set_soft(d, 0.5f);                                   // fade within half a metre of a solid
 *     depth3_blend_puff(d, at, 0.6f, (Color){ 0.35f, 0.35f, 0.38f, 0.5f }, (float)i);
 *     depth3_blend_flame(d, base, 0.25f, 0.9f, (Color){ 3.0f, 1.2f, 0.3f, 1.0f }, 0.0f);
 *     depth3_blend_beam(d, lamp, floor_point, 0.05f, 0.7f, (Color){ 1.0f, 0.9f, 0.6f, 0.25f }, 0.6f);
 *     depth3_blend_flash(d, muzzle, 0.3f, (Color){ 6.0f, 4.0f, 1.5f, 1.0f }, shot);
 *     depth3_end(d, r, &scene);                                         // sorts them and draws them last
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/depth3d.h"

/* Blended quads a frame at most (the list: about 0.9 MB, allocated with the first quad). */
enum { DEPTH3_BLEND_MAX_QUADS = 8192 };

/* How a quad is put over what is behind it. */
typedef enum Depth3BlendMode {
    DEPTH3_BLEND_NONE,    /* depth3_set_blend only: shapes are dithered, as before (the default each frame) */
    DEPTH3_BLEND_ALPHA,   /* covers what is behind by its opacity; lit and fogged (smoke, dust, glass) */
    DEPTH3_BLEND_ADD,     /* its light is added to what is behind; unlit, dimmed by fog (fire, beams, flashes) */
} Depth3BlendMode;

/* What a quad looks like inside its corners (engine_depth3d_blend.frag's
 * PROFILE_ constants). u and v run from -1 to 1 across it; r is the
 * distance from its middle. 'param' is each profile's own number. */
typedef enum Depth3BlendProfile {
    DEPTH3_BLEND_FLAT,    /* the whole quad, even: a pane of glass (it mirrors the sky and the sun at a grazing angle) */
    DEPTH3_BLEND_GLOW,    /* round and smooth, brightest in the middle, gone at r = 1: a spark, a tracer's glow, a halo */
    DEPTH3_BLEND_PUFF,    /* round, broken up by drifting noise, shaded as a ball: smoke, dust. param: how ragged, 0..1 */
    DEPTH3_BLEND_FLAME,   /* a tongue from u = -1 (its foot) to u = 1 (its tip), swaying and flickering with the scene's time */
    DEPTH3_BLEND_BEAM,    /* bright along the u axis, soft across v. param: 0 even .. 1 fading to nothing at u = 1 */
    DEPTH3_BLEND_FLASH,   /* a hot core with spikes: a muzzle flash, an impact. param: how many spikes (0 counts as 5) */
    DEPTH3_BLEND_RING,    /* a soft ring just inside r = 1: a shock wave. param: its width as a share of the radius (0 counts as 0.2) */
} Depth3BlendProfile;

/* How a quad's u and v are turned when the frame ends (depth3_end knows the eye). */
typedef enum Depth3BlendFacing {
    DEPTH3_BLEND_FIXED,     /* u and v as given, at right angles (a profile is placed by them): a pane, a ring on the floor */
    DEPTH3_BLEND_FACE_EYE,  /* a billboard: square to the line from the eye to its centre, u level and v up (then
                             * turned by 'turn'); only the LENGTHS of u and v are read: its half sizes */
    DEPTH3_BLEND_ROUND_U,   /* u as given (a beam's line, a flame's way up); v is made square to u and to the line
                             * to the eye, at the length of the v given: the strip shows its face */
} Depth3BlendFacing;

/* One blended quad, as a game gives it (depth3_blend_quad copies it). A
 * zeroed one draws nothing (no size, no opacity): fill it by name. */
typedef struct Depth3BlendQuad {
    Vec3  centre;    /* its middle, in the world: what it is sorted by */
    Vec3  u, v;      /* half extents: the corners are centre -/+ u -/+ v (see Depth3BlendFacing) */
    Color color;     /* ALPHA: rgb its own colour (0..1), a its opacity (0 gone .. 1 solid in its middle);
                      * ADD: rgb x a is the light added (HDR: above 1 blooms) */
    float glow;      /* ALPHA only: its own light, colour x this added unlit (smoke lit from inside by a fire) */
    int   mode;      /* a Depth3BlendMode (NONE: nothing is drawn) */
    int   profile;   /* a Depth3BlendProfile */
    int   facing;    /* a Depth3BlendFacing */
    float taper;     /* v's length at the u = 1 end over its length at u = -1 (a cone of light: 0.05 m to 0.7 m is 14);
                      * 0 counts as 1: the same width all along */
    float turn;      /* FACE_EYE: radians it is turned round the line of sight */
    float seed;      /* any number: which noise, flicker or spikes this one gets (two puffs with two seeds differ) */
    float param;     /* the profile's own number (Depth3BlendProfile) */
    float soft;      /* metres in front of a solid over which it fades out (0: a hard cut) */
    bool  lamps;     /* ALPHA: lit by the lamps too (render3d/depth3d_lights.h), each pixel reading its box's list */
} Depth3BlendQuad;

/* One quad as the GPU is given it (engine_depth3d_blend.vert's five inputs,
 * a vec4 each): its corners resolved for this frame's eye. */
typedef struct Depth3BlendInstance {
    float centre[3], soft;
    float u[3], taper;
    float v[3], seed;
    float color[4];
    float profile;   /* a Depth3BlendProfile */
    float flags;     /* 1: ADD (else ALPHA), + 2: lit by lamps, + 4: fades near the eye (every facing but FIXED) */
    float param, glow;
} Depth3BlendInstance;

/* A quad's place in the frame's order (depth3_blend_order). */
typedef struct Depth3BlendKey {
    float  distance2;   /* the square of the distance from the eye to its centre */
    Uint32 index;       /* which quad of the list */
} Depth3BlendKey;

/* ---- State, as depth3_set_see_through ---------------------------------------- */

/* shape_veil and shape_streak (render3d/shape3d.h) added from now on are
 * BLENDED quads of this mode in place of dithered polygons (a veil: a PUFF
 * of its radius, its see-through taken as 1 - opacity; a streak: a BEAM;
 * ADD takes the paint's colour times its glow, or times 1 if it has none).
 * DEPTH3_BLEND_NONE: dithered, as before; depth3_begin sets it. */
void depth3_set_blend(Depth3 *d, Depth3BlendMode mode);
/* The 'soft' the helpers below and the shapes give their quads from now on,
 * metres (0: hard cuts). depth3_begin sets 0.4. */
void depth3_blend_set_soft(Depth3 *d, float metres);
/* Whether the ALPHA quads the helpers and shapes add from now on are lit by
 * the lamps too. depth3_begin sets false: the sun, its shadow and the ambient light only. */
void depth3_blend_set_lamps(Depth3 *d, bool lamps);

/* ---- Adding quads (between depth3_begin and depth3_end) ---------------------- */

/* Adds one quad (copied). False, and counted in d->blend_dropped: outside a
 * frame, the list full or not to be had. A quad of mode NONE, or with no
 * opacity or size, is left out (true). */
bool depth3_blend_quad(Depth3 *d, const Depth3BlendQuad *q);

/* A PUFF of smoke or dust facing the eye: ALPHA, 'color.a' its opacity in the middle. */
void depth3_blend_puff(Depth3 *d, Vec3 centre, float radius, Color color, float seed);
/* A round GLOW facing the eye: ADD (a spark, a tracer's glow, a lamp's halo). */
void depth3_blend_glow(Depth3 *d, Vec3 centre, float radius, Color color);
/* A FLAME standing on 'base', 'half_width' wide either side and 'height'
 * high, turned round the vertical to face the eye: ADD. */
void depth3_blend_flame(Depth3 *d, Vec3 base, float half_width, float height, Color color, float seed);
/* A BEAM from 'a' to 'b', 'half_a' wide either side at a and 'half_b' at b,
 * turned round its line to face the eye: ADD. 'fade' 0: even along it .. 1:
 * fading to nothing at b (a lamp's shaft in fog, a tracer's tail at b). */
void depth3_blend_beam(Depth3 *d, Vec3 a, Vec3 b, float half_a, float half_b, Color color, float fade);
/* A FLASH facing the eye: ADD (a muzzle flash; give each shot its own seed). */
void depth3_blend_flash(Depth3 *d, Vec3 centre, float radius, Color color, float seed);
/* A RING lying square to 'axis' (length 1), 'radius' to its outer edge,
 * 'width' its band's width as a share of the radius: ADD (a shock wave). */
void depth3_blend_ring(Depth3 *d, Vec3 centre, Vec3 axis, float radius, float width, Color color);
/* A flat PANE, corners centre -/+ half_u -/+ half_v, as given: ALPHA
 * ('color.a' its opacity seen head on; it rises towards a grazing angle,
 * where it mirrors the sky and the sun). Glass, a force field. */
void depth3_blend_pane(Depth3 *d, Vec3 centre, Vec3 half_u, Vec3 half_v, Color color);

/* This frame's quads as they were added (d->blend_count of them): the
 * pass's own list, valid until the next depth3_begin. NULL with none. */
const Depth3BlendQuad *depth3_blend_quads(const Depth3 *d);

/* ---- Pure helpers (no GPU; the tests use them) -------------------------------- */

/* The order 'count' quads are drawn in for an eye at 'eye', into 'keys'
 * (room for 'count'; written): far to near by the centre's distance, two
 * at the same distance in the list's order. */
void depth3_blend_order(const Depth3BlendQuad *quads, Uint32 count, Vec3 eye, Depth3BlendKey *keys);

/* Quad 'q' as the GPU takes it for a camera at 'eye' looking by 'view'
 * (read: whether it is mirrored, orient3d.h, and its axes where the eye is
 * on the quad's centre or along its u, with no line of sight to square to), into '*out' (every byte written):
 * u and v turned as its facing says, the rest packed. */
void depth3_blend_instance(const Depth3BlendQuad *q, Vec3 eye, const Basis3 *view, Depth3BlendInstance *out);

/* How much of a blended pixel is left 'soft' metres in front of a solid: 0
 * touching it (or behind it), rising smoothly to 1 at 'soft' metres or
 * more. Both depths are the pass's reversed ones (near / distance ahead:
 * depth3_project's), 'scene_depth' the solid's (0: nothing there) and
 * 'depth' the pixel's own; 'near' the scene's near plane. soft <= 0: 1.
 * The shader's own arithmetic, line for line. */
float depth3_blend_fade(float scene_depth, float depth, float near, float soft);
