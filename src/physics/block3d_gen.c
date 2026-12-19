/* =============================================================================
 * physics/block3d_gen.c: the plain layered land (block3_generate_layers)
 *
 * For each of the column's 256 cell columns: the land's top from the
 * engine's 3D noise (core/noise3d.h, doubles: the same bits on every machine
 * whose doubles follow IEEE 754, with -ffp-contract=off as CMake builds the
 * engine), then from the bottom up: 'deep' with a 'speck' where a hash of the
 * cell says so (core/hash.h: no state, any order), 'under', 'top', and water
 * in the air up to water_y. The cells are written straight into the draft's
 * arrays, a whole cell column at a time.
 *
 * Ownership: none; reads its parameters, writes the draft.
 * ============================================================================= */

#include "physics/block3d_gen.h"

#include <SDL3/SDL_stdinc.h>
#include "core/hash.h"
#include "core/noise3d.h"

Sint32 block3_layers_top(const Block3Layers *p, Uint64 seed, Sint32 x, Sint32 z)
{
    if (p->hill_size <= 0.0f || p->hills == 0.0f) return p->ground_y;
    const double s = 1.0 / (double)p->hill_size;
    const double n = noise3d_fbm(seed, (double)x * s, 0.0, (double)z * s, 4, 2.0, 0.5);   /* -1..1, crowded round 0 */
    return p->ground_y + (Sint32)SDL_floor(n * 1.6 * (double)p->hills);
}

/* What the cell at height y is, the land's top being 'top'. */
static Block3Cell layer_at(const Block3Layers *p, Uint64 seed, Sint32 x, Sint32 y, Sint32 z, Sint32 top)
{
    if (y > top) return y <= p->water_y ? p->water : 0;
    if (y == top) return p->top;
    if ((Sint64)y > (Sint64)top - 1 - p->under_depth) return p->under;
    if (p->speck != 0 && hash_lattice01(seed, y, x, z) < p->speck_chance) return p->speck;
    return p->deep;
}

void block3_generate_layers(const void *params, Uint64 seed, Block3Draft *d)
{
    const Block3Layers *p = params;
    const Sint32 height = (Sint32)(d->sections * BLOCK3_EDGE);
    for (Uint32 lz = 0; lz < 16; lz++) {
        for (Uint32 lx = 0; lx < 16; lx++) {
            const Sint32 x = d->cx * 16 + (Sint32)lx, z = d->cz * 16 + (Sint32)lz;
            const Sint32 top = block3_layers_top(p, seed, x, z);
            for (Sint32 ry = 0; ry < height; ry++) {
                const Sint32 y = d->y_min + ry;
                if (y > top && y > p->water_y) break;   /* air from here up: the draft is air already */
                d->cell[ry >> 4][block3_index(lx, (Uint32)ry & 15u, lz)] = layer_at(p, seed, x, y, z, top);
            }
        }
    }
}
