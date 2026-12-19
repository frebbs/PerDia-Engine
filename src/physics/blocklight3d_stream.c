/* =============================================================================
 * physics/blocklight3d_stream.c: the light's hooks on a ring of columns, and
 * the spawner's light callback (physics/blocklight3d_stream.h)
 * ============================================================================= */

#include "physics/blocklight3d_stream.h"

/* 'whole': the column's eight neighbours are loaded; light it. Telling the
 * light of a column it already knows is a no-op, so a column made whole
 * again by a neighbour coming back costs nothing. */
static void ring_whole(void *user, Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 slot)
{
    (void)slot;
    BlockLight3Ring *r = user;
    blocklight3_column_loaded(r->light, r->work, g, cx, cz);
}

/* 'unloading': the light finishes or cancels the jobs reading the column and
 * unpins it, takes back what it gave its neighbours and frees its pages. */
static void ring_unloading(void *user, Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 slot)
{
    (void)slot;
    BlockLight3Ring *r = user;
    blocklight3_column_unloading(r->light, r->work, g, cx, cz);
}

bool blocklight3_stream_attach(Block3Stream *s, BlockLight3Ring *ring, BlockLight3 *light, BlockLight3Work *work)
{
    if (s == NULL || ring == NULL || light == NULL || work == NULL) return false;
    ring->light = light;
    ring->work = work;
    return block3_stream_hook(s, &(Block3StreamHooks){ .user = ring, .unloading = ring_unloading, .whole = ring_whole });
}

Spawn3Light blocklight3_spawn_light(void *user, Vec3 at)
{
    const BlockLight3SpawnSource *src = user;
    const BlockLight3Level lv = blocklight3_level_at(src->light, src->grid, at);
    return (Spawn3Light){ .sky = lv.sky, .block = lv.block };
}
