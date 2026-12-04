/* =============================================================================
 * render3d/landdraw.c: the land, tile by tile (see landdraw.h)
 *
 * Each tile is projected corner by corner and drawn as two filled (or
 * textured) triangles with an outline. The ORDER makes it look solid: the
 * painter's list draws the farthest tiles first, so a near hill is drawn
 * over the tiles it hides.
 * ============================================================================= */

#include "render3d/landdraw.h"

#include <SDL3/SDL.h>
#include "render/neon.h"

float landdraw_reach(int tiles_ahead, float tile)
{
    return (float)tiles_ahead * tile;
}

/* The casts through Uint16 / Sint16 keep negative numbers right: -1 is
 * stored as 0xFFFF and read back as -1. */
Uint32 landdraw_pack(int i, int j)
{
    return ((Uint32)(Uint16)i << 16) | (Uint32)(Uint16)j;
}

void landdraw_unpack(Uint32 index, int *i, int *j)
{
    *i = (Sint16)(Uint16)(index >> 16);
    *j = (Sint16)(Uint16)(index & 0xFFFFu);
}

int landdraw_queue(Painter3 *p, const HeightMap *m, const View3 *v, int tiles_ahead, Uint16 kind)
{
    const float tile = m->tile, reach = landdraw_reach(tiles_ahead, tile);
    const int ci = (int)SDL_floorf(v->eye.x / tile), cj = (int)SDL_floorf(v->eye.z / tile);
    const int n = tiles_ahead;
    int added = 0;
    for (int j = cj - n; j <= cj + n; j++) {
        for (int i = ci - n; i <= ci + n; i++) {
            const float h00 = heightmap_corner(m, i, j), h10 = heightmap_corner(m, i + 1, j);
            const float h01 = heightmap_corner(m, i, j + 1), h11 = heightmap_corner(m, i + 1, j + 1);
            const float lo = SDL_min(SDL_min(h00, h10), SDL_min(h01, h11)), hi = SDL_max(SDL_max(h00, h10), SDL_max(h01, h11));
            /* A ball round the tile: its middle, and wide enough for its corners and its slope. */
            const Vec3 mid = vec3(((float)i + 0.5f) * tile, (lo + hi) * 0.5f, ((float)j + 0.5f) * tile);
            const float radius = tile * 0.71f + (hi - lo) * 0.5f;
            if (!view3_sphere_visible(v, mid, radius, reach)) continue;
            added += painter3_add(p, view3_depth(v, mid), kind, landdraw_pack(i, j)) ? 1 : 0;
        }
    }
    return added;
}

bool landdraw_project(const HeightMap *m, const View3 *v, Uint32 index, LandTile *t)
{
    int i = 0, j = 0;
    landdraw_unpack(index, &i, &j);
    const float tile = m->tile;
    const float x0 = (float)i * tile, x1 = x0 + tile, z0 = (float)j * tile, z1 = z0 + tile;
    t->i = i;
    t->j = j;
    t->h00 = heightmap_corner(m, i, j);
    t->h10 = heightmap_corner(m, i + 1, j);
    t->h01 = heightmap_corner(m, i, j + 1);
    t->h11 = heightmap_corner(m, i + 1, j + 1);
    t->depth = 0.0f;
    const bool seen = view3_project(v, vec3(x0, t->h00, z0), &t->a, &t->depth) &&   /* false: too near or behind */
                      view3_project(v, vec3(x1, t->h10, z0), &t->b, NULL) &&
                      view3_project(v, vec3(x0, t->h01, z1), &t->c, NULL) &&
                      view3_project(v, vec3(x1, t->h11, z1), &t->d, NULL);
    if (!seen) {   /* a known state, not half a projection: the corners and depth back to 0 */
        t->a = t->b = t->c = t->d = vec2(0.0f, 0.0f);
        t->depth = 0.0f;
    }
    return seen;
}

float landdraw_slope_light(const LandTile *t, float tile, Vec3 light)
{
    const float sx = ((t->h10 - t->h00) + (t->h11 - t->h01)) * 0.5f / tile;   /* rise per unit, eastwards */
    const float sz = ((t->h01 - t->h00) + (t->h11 - t->h10)) * 0.5f / tile;   /* rise per unit, northwards */
    /* The normal of a slope (sx, sz) is (-sx, 1, -sz), then normalised. */
    const float len = SDL_sqrtf(sx * sx + 1.0f + sz * sz);
    const float d = (-sx * light.x + light.y - sz * light.z) / len;
    return clampf(d, 0.0f, 1.0f);
}

void landdraw_tile_look(Renderer *r, const LandTile *t, const LandTileLook *look)
{
    if (look->texture != NULL) {
        renderer_textured_triangle(r, look->texture, t->a, t->b, t->d, look->uv[0], look->uv[1], look->uv[3], look->tint);
        renderer_textured_triangle(r, look->texture, t->a, t->d, t->c, look->uv[0], look->uv[3], look->uv[2], look->tint);
    } else {
        renderer_triangle(r, t->a, t->b, t->d, look->fill);
        renderer_triangle(r, t->a, t->d, t->c, look->fill);
    }
    if (!look->outline) return;
    renderer_line(r, t->a, t->b, look->line_width, look->line);
    renderer_line(r, t->b, t->d, look->line_width, look->line);
    renderer_line(r, t->d, t->c, look->line_width, look->line);
    renderer_line(r, t->c, t->a, look->line_width, look->line);
}

void landdraw_tile(Renderer *r, const HeightMap *m, const View3 *v, Uint32 index, LandTileStyle style, const void *ctx)
{
    LandTile t;
    if (!landdraw_project(m, v, index, &t)) return;
    LandTileLook look = { .fill = { 0.0f, 0.0f, 0.0f, 1.0f } };   /* the rest zeroed: no texture, no outline */
    if (style(ctx, &t, &look)) landdraw_tile_look(r, &t, &look);
}

bool landdraw_ground_point(const HeightMap *m, const View3 *v, float x, float z, float lift, Vec2 *screen)
{
    return view3_project(v, vec3(x, heightmap_height_at(m, x, z) + lift, z), screen, NULL);
}

void landdraw_ground_quad(Renderer *r, const HeightMap *m, const View3 *v, const Vec2 xz[4], float lift, Color fill, float rim_width, Color rim)
{
    Vec2 q[4];
    for (int n = 0; n < 4; n++) {
        if (!landdraw_ground_point(m, v, xz[n].x, xz[n].y, lift, &q[n])) return;
    }
    renderer_triangle(r, q[0], q[1], q[2], fill);
    renderer_triangle(r, q[0], q[2], q[3], fill);
    neon_poly(r, q, 4, vec2(0.0f, 0.0f), rim_width, rim);
}

void landdraw_ground_marker(Renderer *r, const HeightMap *m, const View3 *v, Vec3 at, float half, float arm, float lift, float width, Color c)
{
    const float dx[5] = { -half, half, half, -half, -half }, dz[5] = { -half, -half, half, half, -half };
    Vec2 q[5];
    for (int k = 0; k < 5; k++) {
        if (!landdraw_ground_point(m, v, at.x + dx[k], at.z + dz[k], lift, &q[k])) return;
    }
    for (int k = 0; k < 4; k++) neon_line(r, q[k], q[k + 1], width, c);
    /* The cross: two arms, each from one side of the middle to the other. */
    const float ax[2][2] = { { -arm, arm }, { 0.0f, 0.0f } }, az[2][2] = { { 0.0f, 0.0f }, { -arm, arm } };
    for (int k = 0; k < 2; k++) {
        Vec2 a, b;
        if (landdraw_ground_point(m, v, at.x + ax[k][0], at.z + az[k][0], lift, &a) && landdraw_ground_point(m, v, at.x + ax[k][1], at.z + az[k][1], lift, &b)) {
            neon_line(r, a, b, width, c);
        }
    }
}

LandTileLook landdraw_tile_look_default(void)
{
    return (LandTileLook){
        .fill = { 0.03f, 0.10f, 0.05f, 1.0f }, .texture = NULL,
        .uv = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f }, { 1.0f, 1.0f } },   /* a, b, c, d */
        .tint = { 1.0f, 1.0f, 1.0f, 1.0f },
        .outline = true, .line = { 0.3f, 0.9f, 0.5f, 1.0f }, .line_width = 2.5f,
    };
}
