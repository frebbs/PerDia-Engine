/* =============================================================================
 * render3d/depth3d_water_internal.h: what the water's two files share
 *
 * PRIVATE to render3d/depth3d_water.c (the CPU side),
 * depth3d_water_gpu.c (the GPU side) and depth3d_sea.c (a planet's sea, whose
 * pixel shading uses the same waves): the waves as one frame uses them
 * (each wave's phase worked out now, in double, and wrapped), the point
 * phases are measured from, and how a wave fades with distance. A game uses
 * render3d/depth3d_water.h only.
 *
 * Example (from depth3d_water_gpu.c, filling the shaders' numbers):
 *     Depth3WaterWaveNow now[DEPTH3_WATER_MAX_WAVES];
 *     const int n = depth3_water_waves_now(w, time, origin_x, origin_z, now);
 * ============================================================================= */
#pragma once

#include "render3d/depth3d_water.h"

/* A wave keeps its whole height while it is at least FADE_FULL cells of
 * the ring under it long, and is gone at FADE_GONE. The cell at a distance
 * d from the eye is taken as max(ring 0's cell, d / FADE_CELLS): ring k
 * begins about 32 of its own cells out (DEPTH3_TERRAIN_HALF / 2). The
 * shaders are given the same numbers (engine_water3d.glsl). */
enum { DEPTH3_WATER_FADE_CELLS = DEPTH3_TERRAIN_GRID / 4 };
#define DEPTH3_WATER_FADE_FULL 6.0f
#define DEPTH3_WATER_FADE_GONE 3.0f
/* Phases are measured from the eye rounded to this many metres. */
#define DEPTH3_WATER_ORIGIN_STEP 256.0f

/* One wave this frame: what the shaders are given for it. */
typedef struct Depth3WaterWaveNow {
    float dir_x, dir_z;   /* the way it travels (length 1) */
    float k;              /* 2 pi / length: radians a metre */
    float phase;          /* radians, -2 pi .. 2 pi: its phase at the origin now */
    float amplitude;      /* metres up */
    float horizontal;     /* metres along: steepness / (k x waves) */
    float length;         /* metres crest to crest (its fade) */
} Depth3WaterWaveNow;

/* The point phases are measured from, for an eye at 'eye' (x or z): the
 * eye rounded to DEPTH3_WATER_ORIGIN_STEP metres. */
float depth3_water_origin(float eye);

/* The world (x, z) the curve of 'w' drops from, for an eye at 'eye': the
 * eye's, or the water's fixed top (Depth3Water.curve_fixed). */
Vec2 depth3_water_curve_top(const Depth3Water *w, Vec3 eye);

/* The waves of 'w' at 'time', their phases measured from (ox, oz), into
 * 'out' (room for DEPTH3_WATER_MAX_WAVES); returns how many. Waves with no
 * length or amplitude are left out. */
int depth3_water_waves_now(const Depth3Water *w, double time, float ox, float oz, Depth3WaterWaveNow *out);

/* How much of a wave 'length' metres long is kept 'dist' metres (Chebyshev)
 * from the eye, with ring 0's cells 'cell' metres: 1 .. 0. */
float depth3_water_fade(float length, float cell, float dist);
