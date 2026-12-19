/* =============================================================================
 * systems/nav3d_internal.h: what the walking map's files share and no game
 * sees (systems/nav3d.h is the public side)
 *
 * The method's own numbers, the grid's column arithmetic, the build's three
 * questions to the world (can a body stand here, can it be swept from here to
 * there, does it land there), which the level tool's questions ask again, and
 * the hook a relink uses to keep the flow fields true. Included by nav3d.c
 * (building, relinking, finding), nav3d_flow.c (the flow fields) and
 * nav3d_why.c (why not). Nothing here allocates; the prefix nv_ keeps these
 * names apart from the public nav3d_ ones.
 * ============================================================================= */
#pragma once

#include <SDL3/SDL.h>
#include "systems/nav3d.h"

/* The method's own numbers (not design), metres. Macros, not 'static const'
 * variables, so a file that uses only some of them is not warned about the
 * others. */
#define NV_LIFT 0.02f           /* the box is swept this far above the floor */
#define NV_THIN 0.01f           /* half the height of the slab a level tool's questions probe with */
#define NV_SAME_FLOOR 0.1f      /* two floors in a column nearer than this are one */
#define NV_LANDS_WITHIN 0.08f   /* a box set down this near a node's height has reached it */

/* |x|, inline (SDL_fabsf is a call into the SDL library: the build makes
 * millions of these). */
static inline float nv_absf(float x)
{
    return x < 0.0f ? -x : x;
}

/* The column (along x) whose middle is nearest x; it may be off the grid. */
static inline int nv_column_x(const Nav3d *n, float x)
{
    return (int)SDL_floorf((x - n->x0) / n->cell + 0.5f);
}

/* The row (along z) whose middle is nearest z; it may be off the grid. */
static inline int nv_column_z(const Nav3d *n, float z)
{
    return (int)SDL_floorf((z - n->z0) / n->cell + 0.5f);
}

static inline bool nv_column_inside(const Nav3d *n, int cx, int cz)
{
    return cx >= 0 && cz >= 0 && cx < n->side_x && cz < n->side_z;
}

/* Sets the body's box down at (x, z) onto the floor at 'top'. True, with the
 * feet's height, if it stands there; false with the reason in '*why' (may be
 * NULL). systems/nav3d.c. */
bool nv_stand(const Nav3d *n, const Nav3dWorld *w, float x, float z, float top, float *feet, Nav3dWhy *why);

/* Sweeps the box from above a to above b. True, with the feet's height it
 * went at, if nothing was in the way. systems/nav3d.c. */
bool nv_sweep(const Nav3d *n, const Nav3dWorld *w, Vec3 a, Vec3 b, float *height);

/* The box set down at 'at' from 'height' lands on the node there. systems/nav3d.c. */
bool nv_lands(const Nav3d *n, const Nav3dWorld *w, Vec3 at, float height);

/* After a relink (nav3d_relink_box) changed links in the columns x0..x1 by
 * z0..z1 (on the grid, x0 <= x1, z0 <= z1): every flow field whose search
 * has met a node there is made new, the rest are kept. systems/nav3d_flow.c. */
void nv_fields_relinked(Nav3d *n, int x0, int z0, int x1, int z1);
