/* =============================================================================
 * render3d/depth3d_glow_internal.h: the lens's own glow, the lit pass's side
 * (render3d/depth3d_glow.c; what a scene sets: render3d/depth3d_lens.h)
 *
 * Inside the engine only: depth3d_lens.c runs the glow on the lit picture
 * before it hands the picture to the 2D batch, and releases it with the
 * lens. The pure parts (the chain's sizes) are here for the tests.
 *
 * OWNERSHIP: a Depth3GlowPass belongs to the lens's pass (Depth3LensPass in
 * depth3d_lens.c), which holds a pointer to it: NULL until a scene first
 * asks for the lens's glow, made (heap and GPU objects) then, released by
 * depth3_glow_release.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>

struct Depth3;
struct Depth3GlowPass;

/* The glow chain's sizes for a picture of 'width' x 'height' pixels: each
 * level half the one before (rounded down; the first half the picture),
 * while both sides stay at least 8 pixels, at most DEPTH3_GLOW_LEVELS.
 * Writes each level's size into 'w' and 'h' (DEPTH3_GLOW_LEVELS each) and
 * returns how many there are (0 for a picture under 16 pixels a side). Pure. */
int depth3_glow_sizes(Uint32 width, Uint32 height, Uint32 *w, Uint32 *h);

/* The bytes the chain's pictures take for a picture of 'width' x
 * 'height' (8 a pixel: RGBA16F). Pure. */
Uint64 depth3_glow_bytes(Uint32 width, Uint32 height);

/* Lays the glow on the lit picture (d->color) on 'cmd': the chain down from
 * it and up again, then the picture times (1 - share) plus the glow times
 * 'share'. 'share' 0 .. 1 and 'spread' 0 .. 0.95 (held there); 'seen' is the
 * exposure the picture is still to be shown with (the hand-over's tint; 1
 * when it is already exposed), which the firefly weighting judges brightness
 * by. Makes '*glow' and its objects on the first call and its pictures again
 * when the picture's size changes. False (logged once; the picture left as
 * it was) if they cannot be made or a pass cannot begin. */
bool depth3_glow_run(struct Depth3 *d, struct Depth3GlowPass **glow, SDL_GPUCommandBuffer *cmd, float share,
                     float spread, float seen);

/* Releases '*glow' and its GPU objects, and sets it to NULL. Safe with NULL. */
void depth3_glow_release(struct Depth3 *d, struct Depth3GlowPass **glow);
