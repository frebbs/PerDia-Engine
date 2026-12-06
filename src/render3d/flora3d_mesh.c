/* =============================================================================
 * render3d/flora3d_mesh.c: the species' shapes, the far crowns and the far
 * pool's rooms (see render3d/flora3d.h)
 *
 * THE SPECIES. Each kind is drawn once per variant (three seeds, three
 * heights) into a COLLECTING pass and kept as a retained mesh
 * (render3d/depth3d_mesh.h): the broadleaf, the conifer and the birch by
 * flora3d_species.c, the palm, the bushes, the rocks and the grass by
 * render3d/props3d.h; NEAR with every branch and clump, MID with fewer. A copy of a plant is then one instance
 * of one of these meshes, so ten thousand trees cost the GPU ten thousand
 * 80-byte instances, not ten thousand trees' vertices.
 *
 * THE FAR CROWNS. Far off, a tree is five vertices: a tip, a ring of three
 * where its crown is widest and its foot (six triangles: a spindle standing
 * on the ground, never a crown floating), shaded light at the top and dark
 * down to the foot, with normals pointing out of the
 * crown so the sun rounds it. A cell's crowns are written by its job into
 * a buffer and copied into a ROOM of the far pool: a mesh made once,
 * drawn through a shared list of vertex numbers (Depth3Indices), refilled
 * whenever it is given to another cell. A room is always filled whole: the
 * crowns a cell does not use are flattened to a point, so they draw
 * nothing.
 *
 * Ownership: the meshes, rooms and numbers are the Flora3's (released by
 * flora3_release); the collecting pass and its buffers are allocated for
 * flora3i_make_meshes's call only.
 * ============================================================================= */

#include "render3d/flora3d_internal.h"

#include <SDL3/SDL.h>
#include "render3d/props3d.h"

enum { PROTO_VERTICES = 65536 };   /* room for one species' mesh while it is made */

/* Each kind's height at scale 1 (variant 0's), and the three variants' own. */
static const float HEIGHTS[FLORA3_KINDS][FLORA3_VARIANTS] = {
    { 11.0f, 12.5f, 9.5f },   /* broadleaf */
    { 16.0f, 18.5f, 14.0f },  /* conifer */
    { 13.0f, 14.5f, 11.5f },  /* birch */
    { 10.0f, 11.5f, 8.5f },   /* palm */
    { 1.4f, 1.6f, 1.2f },     /* bush: its size */
    { 1.4f, 1.6f, 1.2f },     /* rock: across */
    { 0.45f, 0.8f, 0.55f },   /* grass: plain, tall (crops), flowering */
};
static const Uint32 SEEDS[FLORA3_VARIANTS] = { 101u, 211u, 307u };

/* The far crown of each kind: where its lowest point (the foot), widest
 * ring and tip are (shares of its height), the ring's radius (a share of the
 * height), and its colour. */
typedef struct Crown {
    float bottom, ring, top, radius;
    Color color;
} Crown;
static const Crown CROWNS[FLORA3_TREE_KINDS + 1] = {
    { 0.00f, 0.55f, 1.00f, 0.36f, { 0.17f, 0.30f, 0.09f, 1.0f } },   /* broadleaf */
    { 0.00f, 0.17f, 1.00f, 0.26f, { 0.08f, 0.19f, 0.10f, 1.0f } },   /* conifer */
    { 0.00f, 0.62f, 1.00f, 0.20f, { 0.29f, 0.42f, 0.13f, 1.0f } },   /* birch */
    { 0.00f, 0.86f, 0.98f, 0.38f, { 0.22f, 0.36f, 0.12f, 1.0f } },   /* palm */
    { 0.00f, 0.45f, 1.00f, 0.55f, { 0.11f, 0.22f, 0.07f, 1.0f } },   /* a hedge's bush */
};

/* Colours: art direction, so they stay in code. */
static const Color GRASS_BLADE = { 0.17f, 0.34f, 0.10f, 1.0f };
static const Color GRASS_TIP   = { 0.40f, 0.52f, 0.18f, 1.0f };
static const Color GRASS_MID   = { 0.28f, 0.43f, 0.14f, 1.0f };   /* about the tuft's average: a crop's tint is the crop over this */
static const Color FLOWERS     = { 0.95f, 0.86f, 0.30f, 1.0f };

void flora3i_heights(float height[FLORA3_KINDS])
{
    for (int k = 0; k < FLORA3_KINDS; k++) height[k] = HEIGHTS[k][0];
}

Color flora3i_tint(const Flora3Item *it)
{
    if (it->flags & FLORA3_ITEM_CROP) {
        const Color c = flora3_crop_color(it->shade);
        return (Color){ c.r / GRASS_MID.r, c.g / GRASS_MID.g, c.b / GRASS_MID.b, 1.0f };
    }
    const float k = 0.82f + 0.36f * (float)it->shade / 255.0f;
    const float hue = (float)((it->shade * 37u) & 255u) / 255.0f - 0.5f;   /* a second number from the same byte */
    return (Color){ k * (1.0f + hue * 0.16f), k, k * (1.0f - hue * 0.12f), 1.0f };
}

/* ---- The species ------------------------------------------------------------------ */

/* Draws kind 'kind', variant 'v' at its level into the collecting pass. */
static void draw_kind(Depth3 *collect, Flora3Kind kind, int v, bool low)
{
    Props3View view = props3_view_default();
    view.wind = vec3(0.0f, 0.0f, 0.0f);   /* still: the mesh is made once */
    view.flutter = 0.0f;
    view.low = low;
    const Vec3 foot = vec3(0.0f, 0.0f, 0.0f);
    if (kind == FLORA3_PALM) {
        const Props3Tree t = props3_tree_default(PROPS3_TREE_PALM);
        Props3Tree palm = t;
        palm.height = HEIGHTS[kind][v];
        props3_tree(collect, &view, foot, &palm, SEEDS[v]);
    } else if ((int)kind < FLORA3_TREE_KINDS) {
        flora3i_species(collect, kind, HEIGHTS[kind][v], SEEDS[v], low);
    } else if (kind == FLORA3_BUSH) {
        Props3Bush b = props3_bush_default();
        b.size = HEIGHTS[kind][v];
        b.leaf = props3_paint((Color){ 0.10f, 0.22f, 0.07f, 1.0f }, 0.0f);
        b.leaf_tip = props3_paint((Color){ 0.22f, 0.36f, 0.11f, 1.0f }, 0.0f);
        if (v != 0) b.berry_share = 0.0f;
        props3_bush(collect, &view, foot, &b, SEEDS[v]);
    } else if (kind == FLORA3_ROCK) {
        Props3Rock r = props3_rock_default();
        r.size = HEIGHTS[kind][v];
        props3_rock(collect, &view, foot, &r, SEEDS[v]);
    } else {
        Props3Grass g = props3_grass_default();
        g.height = HEIGHTS[kind][v];
        g.blade = props3_paint(GRASS_BLADE, 0.0f);
        g.tip = props3_paint(v == 2 ? FLOWERS : GRASS_TIP, 0.0f);
        props3_grass(collect, &view, foot, &g, SEEDS[v]);
    }
}

/* What flora3i_make_meshes needs only during its call (allocated once, freed). */
typedef struct MeshInit {
    Depth3       collect;
    Depth3Vertex proto[PROTO_VERTICES];
    Uint16       numbers[FLORA3_ROOM_BIG * 18];   /* six triangles a crown */
} MeshInit;

/* The far crowns' triangles as vertex numbers, for 'crowns' of them. */
static void crown_numbers(Uint16 *out, int crowns)
{
    static const Uint8 TRI[18] = { 0, 1, 2, 0, 2, 3, 0, 3, 1, 4, 2, 1, 4, 3, 2, 4, 1, 3 };   /* tip fan, then the underside */
    for (int c = 0; c < crowns; c++) {
        for (int k = 0; k < 18; k++) out[c * 18 + k] = (Uint16)(c * FLORA3_PROXY_VERTICES + TRI[k]);
    }
}

bool flora3i_make_meshes(Flora3 *f, Depth3 *d)
{
    MeshInit *mi = SDL_calloc(1, sizeof *mi);   /* sizeof *mi: the whole struct the pointer points at */
    if (mi == NULL) return false;
    bool ok = true;
    for (int k = 0; ok && k < FLORA3_KINDS; k++) {
        for (int v = 0; ok && v < FLORA3_VARIANTS; v++) {
            for (int level = 0; ok && level < 2; level++) {
                if (k == FLORA3_GRASS && level == FLORA3_MID) continue;   /* grass is only ever near */
                depth3_begin_collect(&mi->collect, mi->proto, PROTO_VERTICES);
                (void)depth3_begin(&mi->collect, NULL);
                draw_kind(&mi->collect, (Flora3Kind)k, v, level == FLORA3_MID);
                depth3_end(&mi->collect, NULL, NULL);
                const Uint32 n = mi->collect.count - mi->collect.count % 3u;
                ok = n >= 3 && depth3_mesh_init(&f->mesh[k][v][level], d, mi->proto, n);
            }
        }
    }
    static const int CROWNS_IN[2] = { FLORA3_ROOM_BIG, FLORA3_ROOM_SMALL };
    for (int b = 0; ok && b < 2; b++) {
        crown_numbers(mi->numbers, CROWNS_IN[b]);
        ok = depth3_indices_init(&f->numbers[b], d, mi->numbers, (Uint32)CROWNS_IN[b] * 18u);
    }
    const int rooms = f->desc.far_big + f->desc.far_small;
    for (int r = 0; ok && r < rooms; r++) {
        const bool big = r < f->desc.far_big;
        f->rooms[r].big = big;
        f->rooms[r].cell = -1;
        ok = depth3_mesh_init_room_indexed(&f->rooms[r].mesh, d, (Uint32)((big ? FLORA3_ROOM_BIG : FLORA3_ROOM_SMALL) * FLORA3_PROXY_VERTICES),
                                           &f->numbers[big ? 0 : 1]);
    }
    SDL_free(mi);
    return ok;
}

/* ---- The far crowns ---------------------------------------------------------------- */

/* One crown vertex. */
static Depth3Vertex crown_vertex(Vec3 p, Vec3 n, Color c, float pattern)
{
    return (Depth3Vertex){ .x = p.x, .y = p.y, .z = p.z, .nx = n.x, .ny = n.y, .nz = n.z, .r = c.r, .g = c.g, .b = c.b, .pattern = pattern };
}

int flora3i_crowns(const Flora3Item *items, int count, Vec3 shift, float grow, const float height[FLORA3_KINDS],
                   Depth3Vertex *vertices, int written, int room)
{
    static const float RING[3][2] = { { 1.0f, 0.0f }, { -0.5f, 0.8660254f }, { -0.5f, -0.8660254f } };   /* thirds of a turn */
    const float pattern = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f);
    int crowns = written;
    for (int i = 0; i < count && crowns < room; i++) {
        const Flora3Item *it = &items[i];
        const bool hedge = (it->flags & FLORA3_ITEM_HEDGE) != 0;
        if (it->kind >= FLORA3_TREE_KINDS && !hedge) continue;   /* rocks, loose bushes and grass are not seen so far */
        const Crown *cr = &CROWNS[hedge ? FLORA3_TREE_KINDS : it->kind];
        const float base = height[hedge ? FLORA3_BUSH : it->kind] * it->scale;
        const float h = base * (1.0f + (grow - 1.0f) * 0.35f);   /* a grown far tree is wider far more than taller */
        const Color tint = flora3i_tint(it);
        const Color c = { cr->color.r * tint.r, cr->color.g * tint.g, cr->color.b * tint.b, 1.0f };
        const Vec3 up = it->up, side = it->side, fwd = vec3_cross(side, up);
        const Vec3 foot = vec3_add(shift, it->pos);
        const float r = base * cr->radius * grow;
        Depth3Vertex *v = &vertices[crowns * FLORA3_PROXY_VERTICES];
        v[0] = crown_vertex(vec3_add(foot, vec3_scale(up, h * cr->top)), up, color_scale(c, 1.25f), pattern);
        for (int k = 0; k < 3; k++) {
            const Vec3 out = vec3_add(vec3_scale(side, RING[k][0]), vec3_scale(fwd, RING[k][1]));
            const Vec3 p = vec3_add(vec3_add(foot, vec3_scale(up, h * cr->ring)), vec3_scale(out, r));
            v[1 + k] = crown_vertex(p, vec3_normalise(vec3_add(out, vec3_scale(up, 0.6f)), up), c, pattern);
        }
        v[4] = crown_vertex(vec3_add(foot, vec3_scale(up, h * cr->bottom)), vec3_scale(up, -1.0f), color_scale(c, 0.3f), pattern);   /* the trunk's dark foot */
        crowns++;
    }
    return crowns - written;
}
