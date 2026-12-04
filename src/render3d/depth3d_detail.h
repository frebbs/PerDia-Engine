/* =============================================================================
 * render3d/depth3d_detail.h: the surface detail pictures, inside depth3d
 *
 * PRIVATE to the 3D pass: depth3d.c calls these; a game uses depth3d.h
 * only (depth3_load_details, depth3_set_detail and the Depth3Scene's
 * detail_ fields).
 *
 * The detail map is a TextureArray inside the Depth3 (d->detail_map, OWNED
 * by it): made flat by depth3_detail_init in depth3_init, replaced by
 * depth3_load_details, released by depth3_shutdown. No game calls these.
 *
 * Example (from depth3d.c, a sketch of its calls):
 *     const bool detail_ok = depth3_detail_init(d);   // in depth3_init: flat until loaded
 *     // ... depth3_load_details runs depth3_detail_prepare on each picture ...
 *     depth3_detail_release(d);                       // in depth3_shutdown
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"

/* Makes the sampler and a 1 x 1 FLAT detail texture in 'd' (d->gpu must be set) (one layer, the middle
 * grey: no shading, no relief), so the pass can always bind one. False if
 * the GPU refused (logged). */
bool depth3_detail_init(Depth3 *d);

/* Releases the detail texture and sampler 'd' owns (safe if there are none). */
void depth3_detail_release(Depth3 *d);

/* Steps 1 to 4 of depth3d_detail.c for one decoded picture: level 0 of a
 * layer 'size' texels square into 'out' (RGBA: the evened grey, its slope
 * across and down), using 'grey' (size x size floats) as scratch. Pure (no
 * GPU): the tests check it. False if 'px' holds no picture. 'px' is read
 * (borrowed); 'out' (size x size x 4 bytes) and 'grey' are the caller's
 * buffers, written, never kept. */
bool depth3_detail_prepare(const TexturePixels *px, Uint8 *out, Uint32 size, float *grey);
