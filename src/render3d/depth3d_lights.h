/* =============================================================================
 * render3d/depth3d_lights.h: many point and spot lights in the lit pass
 *
 * WHY. A scene by night is lit by hundreds of small lights: street lamps,
 * car headlights, lit windows, fires, muzzle flashes, lightning. Looping
 * over every light for every pixel costs (pixels x lights): at 4K and 1000
 * lights that is eight billion light tests a frame. Most lights reach a few
 * metres, so most of those tests answer "too far". CLUSTERED SHADING asks
 * the question once per small box of the view instead of once per pixel:
 *   - the view is cut into DEPTH3_CLUSTER_X x DEPTH3_CLUSTER_Y screen tiles
 *     and DEPTH3_CLUSTER_SLICES slices of distance (thin near the eye,
 *     thicker far away: their ends grow by a constant ratio), 3456 boxes
 *     ("froxels": frustum voxels);
 *   - each frame the CPU finds, for every light that can be seen, which
 *     boxes its sphere of reach touches, and writes a list per box;
 *   - each pixel works out its own box (from its place on the screen and
 *     its depth) and loops over that box's list only.
 * The CPU's part is small and bounded (a light touches a handful of boxes);
 * the GPU's part follows how many lights really reach a pixel.
 *
 * HOW A GAME ADDS ONE: between depth3_begin and depth3_end,
 * depth3_add_light(d, &lamp) with a Depth3Lamp (a copied value): a point
 * light, or a SPOT with a cone (a torch, a headlight). The scene's own
 * lights (Depth3Scene.lights, up to DEPTH3_MAX_LIGHTS) go the same way:
 * old code is lit as before, with no limit of 16 left in the shader.
 *
 * BUDGET: up to DEPTH3_MAX_FRAME_LIGHTS lights may be added a frame (more
 * are counted in 'lights_dropped'); lights outside the view, or faded out
 * by distance, cost nothing more; of those left, at most
 * DEPTH3_MAX_SHADED_LIGHTS are shaded, the MOST IMPORTANT ones (the
 * brightest and nearest: depth3_lamp_importance), the rest counted in
 * 'lights_dropped' (and in the benchmark's report). Memory is allocated
 * once by depth3_init: no allocation per frame.
 *
 * FADING: a light's strength falls smoothly to 0 at its radius (as the
 * scene's lights always did: (1 - distance / radius) squared), and it fades
 * out with its distance from the EYE: over the last fifth of its
 * fade_distance (or the scene's light_fade_distance), so a far light goes
 * out without popping, and faded lights are not shaded at all.
 *
 * SHADOWS only where asked: a lamp casts when its 'shadow' is set (or the
 * scene's Depth3LampShadows.scene_lights for the scene's own), within the
 * frame's budget (render3d/depth3d_lamp_shadow.h). Any other lamp behind a
 * wall lights the wall's far side too, where its sphere reaches; keep radii
 * to the room they light.
 *
 * OWNERSHIP: everything here is a value or the pass's own; the pure helpers
 * at the end (the grid, the boxes a light touches, the pick) take the
 * caller's arrays and keep nothing, so the tests run them headless.
 *
 * Example (as a city street might use it):
 *     for (int i = 0; i < lamp_count; i++) {          // street lamps: points
 *         depth3_add_light(d, &(Depth3Lamp){ .light = { lamps[i].pos, 9.0f, warm } });
 *     }
 *     const Depth3Lamp beam = depth3_spot(car.light_pos, car.ahead, 25.0f, white, 0.25f, 0.45f);
 *     depth3_add_light(d, &beam);                      // a headlight: a cone
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"

enum {
    DEPTH3_MAX_FRAME_LIGHTS = 4096,    /* lights depth3_add_light takes a frame (beyond the scene's own) */
    DEPTH3_MAX_SHADED_LIGHTS = 1024,   /* lights shaded a frame, after culling: the most important ones */
    DEPTH3_CLUSTER_X = 16,             /* screen tiles across ... */
    DEPTH3_CLUSTER_Y = 9,              /* ... and down (240 x 240 pixels at 4K, 120 at 1080p) */
    DEPTH3_CLUSTER_SLICES = 24,        /* slices of distance from the eye */
    DEPTH3_CLUSTER_CELLS = DEPTH3_CLUSTER_X * DEPTH3_CLUSTER_Y * DEPTH3_CLUSTER_SLICES,   /* 3456 boxes */
    DEPTH3_MAX_LIGHT_REFS = 131072,    /* (box, light) pairs a frame; more are left out (light_refs_dropped) */
};
/* Metres: the first slice holds everything nearer than this; the others
 * grow by one ratio from here to the far end, which is the scene's
 * light_fade_distance, or DEPTH3_CLUSTER_FAR without one (the last slice
 * reaches on without end). */
#define DEPTH3_CLUSTER_NEAR 2.0f
#define DEPTH3_CLUSTER_FAR 500.0f
/* A light fades out over this share of its fade distance, at the far end. */
#define DEPTH3_LIGHT_FADE_BAND 0.2f

/* ONE LIGHT added to this frame (depth3_add_light; a copied value). Zero
 * in every field past 'light' is a point light that never fades with
 * distance: exactly a scene light (Depth3Scene.lights). */
typedef struct Depth3Lamp {
    Depth3Light light;      /* where, how far it reaches (radius), its HDR colour */
    Vec3  dir;              /* a SPOT's axis, the way it shines (made length 1; zero: straight down) */
    float cone_inner;       /* a SPOT: the half-angle (radians) inside which it is at full strength */
    float cone_outer;       /* ... and the one where it has fallen to 0. 0 (or pi and more): a POINT light */
    float fade_distance;    /* metres from the eye at which it is gone (0: the scene's light_fade_distance) */
    bool  shadow;           /* it CASTS shadows, within the frame's budget (render3d/depth3d_lamp_shadow.h); false: none */
} Depth3Lamp;

/* A spot light at 'pos' shining along 'dir', reaching 'radius' metres, full
 * inside the half-angle 'inner' and gone at 'outer' (radians). */
Depth3Lamp depth3_spot(Vec3 pos, Vec3 dir, float radius, Color color, float inner, float outer);

/* Adds a light to this frame (between depth3_begin and depth3_end; 'lamp'
 * is copied). Outside a frame, on a pass with no GPU (a collecting one),
 * or past DEPTH3_MAX_FRAME_LIGHTS: not added, counted in d->lights_dropped. */
void depth3_add_light(Depth3 *d, const Depth3Lamp *lamp);

/* ---- Pure helpers (no GPU; depth3_end and the tests use them) ---------------- */

/* The view cut into boxes, for one frame: worked out from the scene and
 * the picture's shape (width / height) by depth3_light_grid. Plain numbers. */
typedef struct Depth3LightGrid {
    Vec3  eye, right, up, forward;   /* the camera (Depth3Scene.view) */
    float tan_x, tan_y;              /* half the view's width and height at 1 m ahead */
    float side_x, side_y;            /* the lengths of the side planes' normals (1, 0, tan): sqrt(1 + tan^2) */
    float near;                      /* the scene's near plane */
    float slice_scale;               /* slices per natural log of distance, beyond the first */
    float fade_distance;             /* the scene's light_fade_distance (0: none) */
    float slice_z[DEPTH3_CLUSTER_SLICES + 1];   /* each slice's near end, metres ahead; the last's far end is huge */
    float tile_x[DEPTH3_CLUSTER_X + 1];         /* each tile column's left edge, as x / ahead (the last: the right edge) */
    float tile_y[DEPTH3_CLUSTER_Y + 1];         /* each tile row's TOP edge, as y / ahead, top row first */
    float slice_box[DEPTH3_CLUSTER_SLICES];     /* the half-diagonal of each slice's largest box (a spot's test) */
} Depth3LightGrid;

/* One light's place in the pick (depth3_lamp_pick's work array). */
typedef struct Depth3LampRank {
    float  importance;   /* depth3_lamp_importance */
    Uint32 index;        /* into the caller's lamps */
} Depth3LampRank;

/* Fills '*g' (out) for 'scene' seen on a picture 'aspect' (width / height) wide. */
void depth3_light_grid(Depth3LightGrid *g, const Depth3Scene *scene, float aspect);

/* The slice a point 'ahead' metres in front of the eye falls in, 0..
 * DEPTH3_CLUSTER_SLICES - 1: the same arithmetic as engine_depth3d.frag. */
int depth3_light_slice(const Depth3LightGrid *g, float ahead);

/* 0..1: how much of 'l' is left at its distance from 'eye' (1 near, falling
 * smoothly to 0 at its fade distance; 'pass_fade' stands in for a lamp's
 * own 0; both 0: always 1). */
float depth3_lamp_fade(const Depth3Lamp *l, Vec3 eye, float pass_fade);

/* The sphere round everything 'l' lights (out: 'centre', 'radius'): its own
 * sphere for a point light; a smaller one round the cone for a narrow spot. */
void depth3_lamp_sphere(const Depth3Lamp *l, Vec3 *centre, float *radius);

/* How much 'l' matters to a picture seen from 'eye': its brightest channel,
 * times its fade, times radius^2 / (radius^2 + d^2) with d the distance from
 * the eye to its sphere (0 inside it). The pick keeps the largest. */
float depth3_lamp_importance(const Depth3Lamp *l, Vec3 eye, float pass_fade);

/* The boxes (cell numbers: (slice * DEPTH3_CLUSTER_Y + row) * DEPTH3_CLUSTER_X
 * + column, row 0 at the top) 'l' can light, seen through 'g': up to 'max'
 * written into 'out'. Returns how many it touches (0: out of view); more
 * than 'max' means 'out' holds the first 'max'. Conservative: a box listed
 * may be missed by the light, a box it lights is never left out. */
int depth3_lamp_cells(const Depth3LightGrid *g, const Depth3Lamp *l, Uint16 *out, int max);

/* Which of 'count' lamps to shade: those in view, not faded out, with a
 * radius and a colour; if more than 'max', the most important. 'work' (the
 * caller's, 'count' entries) receives them: work[0 .. returned) are the
 * kept, in the order given when all fit, most important first (equal ones
 * by index) when not. '*visible' (may be NULL): how many were in view. */
int depth3_lamp_pick(const Depth3LightGrid *g, const Depth3Lamp *lamps, int count, Depth3LampRank *work, int max,
                     int *visible);
