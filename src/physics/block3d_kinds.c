/* =============================================================================
 * physics/block3d_kinds.c: reading and checking a game's table of block kinds
 *
 * The table is the game's (physics/block3d_kinds.h); this only reads it.
 * Ownership: nothing kept, nothing allocated.
 * ============================================================================= */

#include "physics/block3d_kinds.h"

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_stdinc.h>

/* What a kind past the table's end reads as: solid, opaque, loud. */
static const Block3Kind UNKNOWN = {
    .name = "unknown",
    .flags = BLOCK3_SOLID,
    .sight = BLOCK3_SIGHT_OPAQUE,
    .dims = 15,
    .look = { .colour = { 1.0f, 0.0f, 1.0f, 1.0f }, .second = { 0.0f, 0.0f, 0.0f, 1.0f } },
};

const Block3Kind *block3_kind(const Block3Kind *kinds, Uint32 count, Block3Cell cell)
{
    const Uint32 k = block3_kind_of(cell);
    return (kinds != NULL && k < count) ? &kinds[k] : &UNKNOWN;
}

bool block3_is_solid(const Block3Kind *kinds, Uint32 count, Block3Cell cell)
{
    return (block3_kind(kinds, count, cell)->flags & BLOCK3_SOLID) != 0;
}

Block3Sight block3_sight(const Block3Kind *kinds, Uint32 count, Block3Cell cell)
{
    return (Block3Sight)block3_kind(kinds, count, cell)->sight;
}

/* One kind's fault, or NULL. */
static const char *kind_fault(const Block3Kind *k, Uint32 index)
{
    if (SDL_strnlen(k->name, sizeof k->name) == sizeof k->name) return "its name is not ended";
    if (k->name[0] == '\0') return "it has no name";
    if (k->sight > BLOCK3_SIGHT_CUTOUT) return "its sight is not a Block3Sight";
    if (k->light > 15 || k->dims > 15) return "its light or dims is past 15";
    if (k->state_use > BLOCK3_STATE_GAME) return "its state_use is not a Block3StateUse";
    if (index == 0 && ((k->flags & BLOCK3_SOLID) != 0 || k->sight != BLOCK3_SIGHT_EMPTY || k->light != 0))
        return "kind 0 must be air: not solid, empty, no light";
    return NULL;
}

bool block3_kinds_check(const Block3Kind *kinds, Uint32 count)
{
    if (kinds == NULL || count < 1 || count > BLOCK3_MAX_KINDS) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "block3_kinds_check: a table of %u kinds (1 to %d)", (unsigned)count, BLOCK3_MAX_KINDS);
        return false;
    }
    for (Uint32 i = 0; i < count; i++) {
        const char *why = kind_fault(&kinds[i], i);
        if (why != NULL) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "block3_kinds_check: kind %u: %s", (unsigned)i, why);
            return false;
        }
    }
    return true;
}

/* ---- A look a face ----------------------------------------------------------------------------------- */

bool block3_face_look_given(const Block3FaceLook *f)
{
    /* Field by field, not memcmp of the bytes: a float's -0.0 is zero too, and padding never counts. */
    const float v[] = { f->colour.r, f->colour.g, f->colour.b, f->colour.a, f->second.r, f->second.g, f->second.b,
                        f->second.a, f->glow };   /* not the edge: it is resolved on its own (block3_face_look) */
    for (size_t i = 0; i < SDL_arraysize(v); i++) {
        if (v[i] != 0.0f) return true;
    }
    return f->pattern != 0;
}

Block3FaceGroup block3_face_group(const Block3Kind *kind, Uint32 face, Uint32 state)
{
    if (face >= 6) return BLOCK3_FACES_SIDE;   /* a plant's planes */
    /* The top: +y (3), or the way a FACING kind faces. Faces come in pairs, -a then +a, so the opposite of face
     * f is f ^ 1. */
    const Uint32 up = kind->state_use == BLOCK3_STATE_FACING ? SDL_min(state & 15u, 5u) : 3u;
    if (face == up) return BLOCK3_FACES_TOP;
    if (face == (up ^ 1u)) return BLOCK3_FACES_BOTTOM;
    return BLOCK3_FACES_SIDE;
}

/* The colours, pattern and glow of one group's look (its own when given, else the main look's); the edge is
 * left for block3_face_look. */
static Block3FaceLook face_colours(const Block3Kind *kind, const Block3FaceLook *own, bool plant, Block3FaceGroup group)
{
    const Block3Look *l = &kind->look;
    if (!plant && block3_face_look_given(own)) return *own;
    Block3FaceLook f = { .colour = l->colour, .second = l->second, .pattern = l->pattern, .glow = l->glow };
    /* A FACING kind's ends show its second colour, its first mottled across them (a log's rings): the colours'
     * rgb swapped, each alpha left where it was (the first's is the opacity). */
    const bool headed = SDL_max(l->second.r, SDL_max(l->second.g, l->second.b)) > 0.0f;
    if (!plant && group != BLOCK3_FACES_SIDE && kind->state_use == BLOCK3_STATE_FACING && headed) {
        f.colour.r = l->second.r, f.colour.g = l->second.g, f.colour.b = l->second.b;
        f.second.r = l->colour.r, f.second.g = l->colour.g, f.second.b = l->colour.b;
    }
    return f;
}

Block3FaceLook block3_face_look(const Block3Kind *kind, Block3FaceGroup group)
{
    const Block3Look *l = &kind->look;
    const bool plant = kind->sight == BLOCK3_SIGHT_CUTOUT && (kind->flags & BLOCK3_SOLID) == 0;
    const Block3FaceLook *own = group == BLOCK3_FACES_TOP ? &l->top : group == BLOCK3_FACES_BOTTOM ? &l->bottom : &l->side;
    Block3FaceLook f = face_colours(kind, own, plant, group);
    /* The edge apart from the colours: the face's own when its width is not zero, else the main look's. So a
     * face given only an edge keeps the main look's colours, and one given only colours keeps the main edge. */
    const bool own_edge = !plant && own->edge_width != 0.0f;
    f.edge_width = own_edge ? own->edge_width : l->edge_width;
    f.edge_light = own_edge ? own->edge_light : l->edge_light;
    return f;
}

/* ---- A shaded edge ----------------------------------------------------------------------------------- */

float block3_edge_shade(const Block3FaceLook *look, Uint32 face, float u, float v)
{
    /* The same clamps as the upload (render3d/depth3d_blocks_draw.c): a width past half the cell would have
     * the bands of two opposite edges cross. */
    const float width = SDL_clamp(look->edge_width, 0.0f, 0.5f), light = SDL_clamp(look->edge_light, 0.0f, 1.0f);
    if (!(width > 0.0f) || face >= 6) return 1.0f;   /* off (a NaN too), or a plant's plane */
    /* The distance to each of the cell's four edges; the nearest decides (a mitred chamfer). */
    const float to_side = SDL_min(u, 1.0f - u), to_low = v, to_high = 1.0f - v;
    const float nearest = SDL_min(to_side, SDL_min(to_low, to_high));
    if (nearest >= width) return 1.0f;
    /* Up or down: a face looking up (+y, face 3) is all upper edges, one looking down (2) all lower ones; on a
     * side face only the top edge (v near 1) is an upper one. */
    const bool upper = face == 3 || (face != 2 && to_high <= SDL_min(to_side, to_low));
    return upper ? 1.0f + light : 1.0f - light;
}
